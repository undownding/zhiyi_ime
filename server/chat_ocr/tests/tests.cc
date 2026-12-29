// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.

#include "chat_ocr/text.h"
#include "chat_ocr/window.h"
#include "chat_ocr/worker.h"

#include <algorithm>
#include <iostream>
#include <memory>

#include <json.hpp>

#include <cxxime/engine.h>
#include <cxxime/model_provider.h>

#include "laya/input_cache.h"

namespace {
using namespace cxxime;
using namespace cxxime::chat;
using nlohmann::json;

int errors = 0;
#define CHECK(what)                                                                                \
    do {                                                                                           \
        if (!(what)) {                                                                             \
            std::cerr << __LINE__ << ": " #what "\n";                                              \
            ++errors;                                                                              \
        }                                                                                          \
    } while (false)

void permissions() {
    Config c;
    CHECK(!c.chat_ocr && c.chat_areas.empty() && !chat_ocr_enabled(c));
    c.chat_ocr = true;
    CHECK(!chat_ocr_enabled(c));
    Config::ChatArea area{"C:/Program Files/Chat/Chat.exe", "ChatWindow", {600, 800, 9900, 7200}};
    c.chat_areas.push_back(area);
    CHECK(chat_ocr_enabled(c));
    Config saved;
    CHECK(saved.load_user_json(c.to_user_json()));
    CHECK(saved.chat_areas == c.chat_areas && chat_ocr_enabled(saved));
    // The injected client only needs to know whether to report the box check.
    c.preset_color_schemes[c.theme] = {};
    const std::string runtime = c.to_runtime_json();
    CHECK(runtime.find("ChatWindow") == std::string::npos &&
          runtime.find("Chat.exe") == std::string::npos);
    Config client;
    CHECK(client.load_runtime_json(runtime));
    CHECK(client.chat_ocr && client.chat_areas.empty() && !chat_ocr_enabled(client));

    auto bad = json::parse(c.to_user_json());
    auto& areas = bad["privacy"]["chat_areas"];
    const auto good = areas[0];
    for (auto rect : {json({-1, 0, 100, 100}), json({0, 0, 0, 30}), json({0, 1, 2, 10001}),
                      json({1, 0, 20}), json({1.5, 2, 3, 4}), json({3, 4, 1, 2}), json(nullptr)}) {
        areas[0]["rect"] = rect;
        CHECK(saved.load_user_json(bad.dump()) && !chat_ocr_enabled(saved));
    }
    areas[0] = good;
    areas[0]["path"] = "Chat.exe";
    CHECK(saved.load_user_json(bad.dump()) && saved.chat_areas.empty());
    areas[0] = good;
    areas[0]["class"] = "";
    CHECK(saved.load_user_json(bad.dump()) && saved.chat_areas.empty());
    areas = std::vector<json>(Config::kMaxChatAreas + 1, good);
    CHECK(saved.load_user_json(bad.dump()) && saved.chat_areas.empty());

    auto different = area;
    different.path = "C:/program files/chat/chat.exe";
    CHECK(same_app(area, different));
    different.path = R"(C:\Program Files\Chat\Chat.exe)";
    CHECK(same_app(area, different));
    different.window_class = "Settings";
    CHECK(!same_app(area, different));
    different = area;
    different.path = "D:/Other/Chat.exe";
    CHECK(!same_app(area, different));
    c.plugins.enable = true;
    c.plugins.rank = "alternate";
    CHECK(!chat_ocr_enabled(c));
    c.plugins.rank.clear();
    c.laya.rank = false;
    CHECK(!chat_ocr_enabled(c));
    c.laya.rank = true;
    c.laya.model_dir = "other";
    CHECK(!chat_ocr_enabled(c));
    c.laya = Config::LayaConfig{};
    c.laya.ngram = "external";
    CHECK(!chat_ocr_enabled(c));
    c.laya = Config::LayaConfig{};
    c.laya.context_chars = 0;
    CHECK(!chat_ocr_enabled(c));
    CHECK(!Target::foreground(0).window);
    Worker worker({});
    worker.configure(c);
    CHECK(!worker.begin(1, GetCurrentProcessId()));
    worker.stop();
}

void filtering() {
    const std::vector<std::string> alphabet{"", "你", "好"};
    const float p[] = {0, .99f, 0, 0, .9f, 0, .98f, 0, 0, 0, .95f, 0, 0, 0, .93f};
    CHECK(decode_line(p, 5, alphabet) == "你你好");
    const float uncertain[] = {.2f, .5f, .3f};
    CHECK(decode_line(uncertain, 1, alphabet).empty());
    CHECK(decode_line(p, 1, {}).empty());

    constexpr int stride = 128;
    std::vector<float> mask(stride * 300, 0);
    for (int i = 0; i < 12; ++i) {
        for (int y = 4 + i * 24; y < 13 + i * 24; ++y) {
            std::fill_n(&mask[y * stride + 12], 10, .96f);
            std::fill_n(&mask[y * stride + 27], 18, .9f);
            std::fill_n(&mask[y * stride + 85], 10, .4f);
        }
    }
    auto boxes = text_boxes(mask.data(), stride, 100, 300);
    CHECK(boxes.size() == 10);
    CHECK(!boxes.empty() && boxes.front().top == 52 && boxes.front().left == 12 &&
          boxes.front().right == 45);
    CHECK(text_boxes(mask.data(), 10, 100, 300).empty());

    const std::vector<Line> lines{
        {{256, 12, 345, 25}, "昨天 18:46"},    {{335, 48, 550, 66}, "这个菜单怎么打开？"},
        {{52, 94, 126, 109}, "小林同学", 75},  {{52, 120, 240, 138}, "用鼠标"},
        {{52, 145, 205, 163}, "点右键试试。"}, {{292, 200, 363, 214}, "以下为新消息"},
        {{51, 240, 139, 255}, "下午3：50"},    {{540, 266, 576, 280}, "已读"},
    };
    CHECK(conversation(lines, 600) == "我：这个菜单怎么打开？\n对方：用鼠标点右键试试。\n我：");
    CHECK(conversation({{{40, 10, 140, 30}, "今天"}}, 600) == "今天\n");
    CHECK(conversation({{{40, 10, 140, 30}, "1-2"}}, 600) == "1-2\n");
    for (auto label : {"12:45", "星期一 18：46：12", "周日 6:12 pm", "2026/12/29", "2026-9-8",
                       "12月29日 星期二"})
        CHECK(conversation({{{40, 10, 180, 30}, label}}, 600).empty());
    CHECK(conversation({{{40, 10, 180, 30}, "周三 10:30 开会"}}, 600) == "周三 10:30 开会\n");
    CHECK(conversation({}, 600).empty());
    std::string long_line;
    for (int i = 0; i < 120; ++i)
        long_line += "词";
    const auto clipped = conversation({{{40, 10, 490, 30}, long_line}}, 600);
    CHECK(clipped.size() <= 300 && clipped.size() > 294 && clipped.find("词") == 0);
}

void lifetime() {
    Engine e;
    auto attach = [&] {
        auto word = std::make_shared<int>(1);
        e.set_chat_context([word] { return "对方：这条信息不能被记住"; });
        return std::weak_ptr<int>(word);
    };
    auto word = attach();
    CHECK(!word.expired() && e.laya_context(128).empty() && e.context_read().empty());
    e.set_text_before_caret("草稿");
    CHECK(word.expired() && e.laya_context(128) == "草稿");
    word = attach();
    e.set_private_input(true);
    CHECK(word.expired() && e.laya_context(128).empty());
    e.set_private_input(false);
    word = attach();
    e.clear_composition();
    CHECK(word.expired());
    CHECK(laya::InputCacheScope::allowed());
    {
        const laya::InputCacheScope private_text(true);
        const laya::InputCacheScope nested(false);
        CHECK(!laya::InputCacheScope::allowed());
    }
    CHECK(laya::InputCacheScope::allowed());
}

} // namespace

int main() {
    permissions();
    filtering();
    lifetime();
    return errors ? 1 : 0;
}
