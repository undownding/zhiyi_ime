// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.
//
// Manual NPU benchmark (#130). Uses generated pixels, an isolated config and the installed
// word ranking code. No desktop capture. The score is descriptive, never a CI threshold.

#include "drawing.h"
#include "chat_ocr/module.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

#include <cxxime/data_path.h>
#include <cxxime/engine.h>
#include <cxxime/laya_rerank.h>

namespace {
using namespace cxxime;
using namespace cxxime::chat;
using namespace std::chrono;
namespace fs = std::filesystem;

struct Example {
    const char* mine;
    const char* theirs;
    const char* pinyin;
    const char* wanted;
};

const Example examples[] = {
    {"我这边随时可以。", "那你定个具体的时间吧。", "shijian", "时间"},
    {"发布会怎么取消了？", "发生了突发事件，等通报。", "shijian", "事件"},
    {"明天几点上班？", "上午九点有部门会议。", "huiyi", "会议"},
    {"我找到了以前的照片。", "都是满满的童年回忆啊。", "huiyi", "回忆"},
    {"我不会弹这个曲子。", "每天多练一会儿就熟了。", "lianxi", "练习"},
    {"你有小王的电话吗？", "有，你想怎么联系他？", "lianxi", "联系"},
    {"电脑收不到东西。", "我给你发了封邮件。", "youjian", "邮件"},
    {"这个菜单怎么打开？", "用鼠标点右键试试。", "youjian", "右键"},
    {"小孩还不能吃辣。", "我带点清淡的食物。", "shiwu", "食物"},
    {"这局球赢了吗？", "最后一次传球失误了。", "shiwu", "失误"},
    {"这个方案我看完了。", "欢迎大家提意见。", "yijian", "意见"},
    {"你买了几件外套？", "你也只买一件吗？", "yijian", "一件"},
    {"我们什么时候出发？", "我把旅行的行程发给你。", "xingcheng", "行程"},
    {"课上说的是自然现象。", "你知道彩虹怎么形成的吗？", "xingcheng", "形成"},
    {"大约还要多久？", "坐火车要三个小时。", "xiaoshi", "小时"},
    {"这个图标怎么没了？", "我这里也突然消失了。", "xiaoshi", "消失"},
    {"去哪儿打印文件？", "到公司再打印吧。", "gongsi", "公司"},
    {"他把私人的事带到单位了。", "还是要做到公私分明。", "gongsi", "公私"},
    {"我想学会修电器。", "先了解一下工作原理。", "yuanli", "原理"},
    {"那边太危险了。", "请远离施工现场。", "yuanli", "远离"},
    {"明天还去打球吗？", "下周要期中考试了。", "qizhong", "期中"},
    {"你要哪几个？", "挑其中两个就行。", "qizhong", "其中"},
    {"我想找个人带新人。", "可以让师傅来指导。", "zhidao", "指导"},
    {"谁拿了我的书？", "我也不知道。", "zhidao", "知道"},
    {"我这边有两种规格。", "这两个杯子大小一样吗？", "daxiao", "大小"},
    {"刚才看了个笑话。", "大家都哈哈大笑。", "daxiao", "大笑"},
    {"今天的会还开吗？", "等群里的通知吧。", "tongzhi", "通知"},
    {"老张在哪里？", "你是找张明同志吗？", "tongzhi", "同志"},
    {"车站旁边有卖的吗？", "那边有家水果店。", "shuiguo", "水果"},
    {"你昨晚来我家了吗？", "我之前在你家睡过。", "shuiguo", "睡过"},
    // No verbatim target in either turn below.
    {"明天能碰面吗？", "可以，几点钟比较方便？", "shijian", "时间"},
    {"昨晚的新闻看了吗？", "警方已经介入调查了。", "shijian", "事件"},
    {"我在一号楼等你。", "先去三楼开个早会吧。", "huiyi", "会议"},
    {"翻到了小学毕业照。", "真怀念那段日子啊。", "huiyi", "回忆"},
    {"吉他还是弹不利索。", "每天坚持半个钟头吧。", "lianxi", "练习"},
    {"你有他的手机号吗？", "稍等，我把号码发你。", "lianxi", "联系"},
    {"合同发给我了吗？", "看看收件箱和垃圾箱。", "youjian", "邮件"},
    {"怎么复制这个文件？", "鼠标点一下弹出菜单。", "youjian", "右键"},
    {"准备去野餐吗？", "带点面包和水果吧。", "shiwu", "食物"},
    {"守门员怎么了？", "刚才扑球的时候脱手了。", "shiwu", "失误"},
    {"方案已经发到群里。", "大家有什么想法吗？", "yijian", "意见"},
    {"这件外套合身吗？", "你打算再买几件？", "yijian", "一件"},
    {"假期打算去哪儿？", "路线和机票都安排好了。", "xingcheng", "行程"},
    {"地理作业写完了吗？", "老师问山脉是怎么来的。", "xingcheng", "形成"},
    {"还得在这里等多久？", "差不多六十分钟吧。", "xiaoshi", "小时"},
    {"桌面图标刚才还在。", "怎么突然找不到了？", "xiaoshi", "消失"},
    {"你现在在哪儿？", "在办公室加班呢。", "gongsi", "公司"},
    {"可以用单位的车吗？", "还是分清工作和生活吧。", "gongsi", "公私"},
    {"电动机为什么会转？", "书上有详细的解释。", "yuanli", "原理"},
    {"这里在施工吗？", "小心，离围栏远一点。", "yuanli", "远离"},
};

std::string top(const Engine& e) {
    const auto& entries = e.context().translation().entries;
    return entries.empty() ? "" : entries.front().candidate.text;
}

std::string rank(Engine& e, const Example& example, const std::string& prefix, bool& isolated) {
    e.clear_composition();
    e.set_text_before_caret({});
    bool first = true;
    for (const char* key = example.pinyin; *key; ++key) {
        e.process_key({static_cast<uint32_t>(*key - 'a' + 'A')});
        if (first && !prefix.empty()) {
            isolated &= e.accepts_chat_context();
            e.set_chat_context([&prefix] { return prefix; });
        }
        first = false;
    }
    isolated &= e.laya_context(1024).empty() && e.context_read().empty() &&
                e.continuation_key().find("对方：") == std::string::npos;
    auto result = top(e);
    e.clear_composition();
    return result;
}

struct Counts {
    int n = 0, read = 0, clean = 0;
    std::array<int, 5> correct{};
    void print(const char* group) const {
        std::cout << group << " n=" << n << " no-context=" << correct[0] << " own=" << correct[1]
                  << " both=" << correct[2] << " OCR-light=" << correct[3]
                  << " OCR-dark=" << correct[4] << " recognized=" << read << "/" << 2 * n
                  << " exact=" << clean << "/" << 2 * n << "\n";
    }
};

int run(const fs::path& dictionary, const fs::path& scratch) {
    set_user_data_dir(scratch.u8string());
    Config c;
    c.laya.cache = false;
    c.candidate_learning = false;
    c.profile.enabled = false;
    c.chat_ocr = true;
    c.chat_areas.push_back(
        {(scratch / "synthetic.exe").u8string(), "SyntheticWindow", {0, 0, 10000, 10000}});
    const auto cfg = scratch / "eval.json";
    std::ofstream(cfg) << c.to_user_json();
    Engine e;
    if (!e.initialize(dictionary.u8string(), cfg.u8string())) {
        std::cerr << "Cannot open the pinyin dictionary\n";
        return 2;
    }
    auto& model = LayaRerank::instance();
    model.set_continuation_in_background(true);
    for (int i = 0; i < 1000 && !model.stats().model_ready && !model.stats().model_failed; ++i)
        std::this_thread::sleep_for(milliseconds(10));
    if (!model.stats().model_ready || !model.stats().ngram_ready) {
        std::cerr << "Expected the bundled Laya model and zh.ngram alongside this executable\n";
        return 2;
    }
    Module module;
    auto start = steady_clock::now();
    if (module.open() != Module::Status::kReady) {
        std::cerr << "OCR module or Intel NPU unavailable\n";
        return 2;
    }
    std::cout << model.stats().model_name
              << " NPU init=" << duration_cast<milliseconds>(steady_clock::now() - start).count()
              << "ms\n";
    bool isolated = true;
    int calls = 0;
    model.set_capture([&](const auto& context, const auto&, const auto&) {
        ++calls;
        isolated &= context.empty();
        return true;
    });
    Counts all, unseen;
    bool ocr_changed_pick = false;
    test::Drawing light, dark(true);
    std::vector<long long> times;
    for (const auto& example : examples) {
        const std::string own = example.mine, reply = example.theirs;
        const bool novel = (own + reply).find(example.wanted) == std::string::npos;
        std::array<std::string, 5> input{{"", own, "我：" + own + "\n对方：" + reply + "\n我："}};
        for (int mode = 3; mode < 5; ++mode) {
            const auto image =
                (mode == 3 ? light : dark).draw(example.mine, example.theirs, 16 + 2 * (all.n % 3));
            char text[kTextBytes]{};
            start = steady_clock::now();
            const bool ok = module.reader()->recognize(image, text, sizeof(text), nullptr, nullptr);
            times.push_back(duration_cast<milliseconds>(steady_clock::now() - start).count());
            if (ok) input[mode] = text;
            all.read += ok;
            all.clean += input[mode] == input[2];
            if (novel) {
                unseen.read += ok;
                unseen.clean += input[mode] == input[2];
            }
        }
        ++all.n;
        unseen.n += novel;
        std::string baseline;
        for (int i = 0; i < 5; ++i) {
            const auto pick = rank(e, example, input[i], isolated);
            if (i == 0) baseline = pick;
            if (i >= 3 && !input[i].empty() && !pick.empty() && !baseline.empty() && pick != baseline)
                ocr_changed_pick = true;
            const bool correct = pick == example.wanted;
            all.correct[i] += correct;
            if (novel) unseen.correct[i] += correct;
        }
    }
    model.set_capture({});
    e.set_text_before_caret(std::string(128, 'x'));
    e.process_key({'A'});
    isolated &= !e.accepts_chat_context();
    e.clear_composition();
    e.set_private_input(true);
    e.process_key({'A'});
    isolated &= !e.accepts_chat_context();
    e.clear_composition();
    all.print("All");
    unseen.print("Target not mentioned");
    std::sort(times.begin(), times.end());
    std::cout << "OCR p50=" << times[times.size() / 2]
              << "ms p95=" << times[times.size() * 95 / 100] << "ms  model comparisons=" << calls
              << "  isolated=" << isolated << "\n";
    // Recognition can succeed even if the candidate search ignores every OCR result.
    if (!ocr_changed_pick) std::cerr << "OCR did not change any first candidate\n";
    return isolated && calls && all.read && ocr_changed_pick ? 0 : 1;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) {
        std::cerr << "Usage: cxxime-chat-eval <path to pinyin.dict.bin>\n";
        return 2;
    }
    auto scratch =
        fs::temp_directory_path() / ("zhiyi-chat-test-" + std::to_string(GetCurrentProcessId()));
    if (!fs::create_directory(scratch)) return 2;
    const int status = run(argv[1], scratch);
    fs::remove(scratch / "eval.json");
    fs::remove(scratch);
    return status;
}
