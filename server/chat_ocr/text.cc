// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.

#include "text.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace cxxime::chat {
namespace {

bool overlaps_row(const Box& a, const Box& b) {
    const int overlap = (std::min)(a.bottom, b.bottom) - (std::max)(a.top, b.top);
    return overlap * 2 >= (std::min)(a.height(), b.height());
}

// PP-OCR's DB output is a shrunken probability map. A desktop chat has upright, horizontal lines.
// Keep connected high-confidence cores and join nearby fragments on a common baseline.
std::vector<Box> regions(const float* mask, int stride, int width, int height) {
    std::vector<std::uint8_t> ink(width * height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x)
            ink[y * width + x] = mask[y * stride + x] >= 0.3f;
    }
    std::vector<int> pending;
    std::vector<Box> boxes;
    for (int i = 0; i < width * height; ++i) {
        if (!ink[i]) continue;
        pending.clear();
        pending.push_back(i);
        ink[i] = 0;
        Box box{width, height, 0, 0};
        double score = 0;
        for (std::size_t j = 0; j < pending.size(); ++j) {
            const int x = pending[j] % width, y = pending[j] / width;
            box.left = (std::min)(box.left, x);
            box.top = (std::min)(box.top, y);
            box.right = (std::max)(box.right, x + 1);
            box.bottom = (std::max)(box.bottom, y + 1);
            score += mask[y * stride + x];
            for (int row = (std::max)(0, y - 1); row <= (std::min)(height - 1, y + 1); ++row) {
                for (int col = (std::max)(0, x - 1); col <= (std::min)(width - 1, x + 1); ++col) {
                    const int k = row * width + col;
                    if (!ink[k]) continue;
                    ink[k] = 0;
                    pending.push_back(k);
                }
            }
        }
        if (pending.size() < 12 || score < 0.58 * pending.size() || box.height() < 4 ||
            box.height() > 80 || box.width() < 4 || box.top < 2 || box.bottom > height - 2)
            continue;
        boxes.push_back(box);
        if (boxes.size() > 256) return {}; // not a chat
    }
    std::sort(boxes.begin(), boxes.end(),
              [](const Box& a, const Box& b) { return a.left < b.left; });
    return boxes;
}

// Some chat clients put the clock next to each bubble. Preserve ordinary replies like
// "今天", "1-2" and "周三 10:30 开会", even when they contain a date or time.
bool timestamp(std::string time) {
    if (time.find_first_of("0123456789") == std::string::npos) return false;
    for (const char* week : {"星期", "周"}) {
        const auto pos = time.find(week);
        if (pos == std::string::npos) continue;
        const auto day = pos + std::char_traits<char>::length(week);
        for (const char* name : {"一", "二", "三", "四", "五", "六", "日", "天"}) {
            if (time.compare(day, std::char_traits<char>::length(name), name) == 0) {
                time.erase(pos, day - pos + std::char_traits<char>::length(name));
                break;
            }
        }
    }
    for (const char* part : {"昨天", "今天", "前天", "上午", "下午", "晚上", "凌晨", "中午", "年",
                             "月", "日", "AM", "PM", "am", "pm", "："}) {
        for (auto pos = time.find(part); pos != std::string::npos; pos = time.find(part, pos + 1))
            time.replace(pos, std::char_traits<char>::length(part), ":");
    }
    if (time.find_first_not_of("0123456789:/-. ") != std::string::npos) return false;
    if (time.find(':') != std::string::npos) return true;
    // An ISO-style date with or without zero padding.
    return time.find_first_not_of("0123456789") == 4 && time.find_first_of("/-.", 4) == 4 &&
           std::count(time.begin(), time.end(), time[4]) == 2;
}

bool decoration(const Line& line, int width) {
    const std::string& s = line.text;
    if (s.empty() || s == "已读" || s == "未读" || s == "发送" || s == "撤回" || s == "已送达" ||
        s == "以下为新消息" || s == "查看更多消息" || timestamp(s))
        return true;
    const Box& b = line.box;
    // A short centred notice, or writing inside an avatar at the outer edge.
    if (b.width() < width / 3 && std::abs(b.left + b.right - width) < width / 8) return true;
    return b.width() <= b.height() * 2 && (b.right < width / 12 || b.left > width * 11 / 12);
}

} // namespace

std::vector<Box> text_boxes(const float* mask, int stride, int width, int height) {
    if (!mask || stride < width || width <= 0 || height <= 0 || width > 4096 || height > 4096)
        return {};
    std::vector<Box> lines;
    for (const Box& box : regions(mask, stride, width, height)) {
        auto it = std::find_if(lines.rbegin(), lines.rend(), [&](const Box& line) {
            return overlaps_row(line, box) &&
                   box.left - line.right <= (std::max)(box.height(), line.height()) * 2;
        });
        if (it == lines.rend()) {
            lines.push_back(box);
        } else {
            it->right = (std::max)(it->right, box.right);
            it->top = (std::min)(it->top, box.top);
            it->bottom = (std::max)(it->bottom, box.bottom);
        }
    }
    std::sort(lines.begin(), lines.end(), [](const Box& a, const Box& b) {
        return a.top != b.top ? a.top < b.top : a.left < b.left;
    });
    // Reading time is bounded even in a maximised window.
    if (lines.size() > 10) lines.erase(lines.begin(), lines.end() - 10);
    return lines;
}

std::string decode_line(const float* probabilities, int steps,
                        const std::vector<std::string>& alphabet) {
    if (!probabilities || alphabet.empty()) return {};
    std::string s;
    std::size_t last = 0;
    int count = 0;
    float sum = 0;
    for (int t = 0; t < steps; ++t) {
        const float* row = probabilities + t * alphabet.size();
        const auto best = std::max_element(row, row + alphabet.size());
        const std::size_t index = best - row;
        if (index && index != last) { // CTC: 0 is blank; blank separates identical characters
            if (!std::isfinite(*best)) return {};
            sum += *best;
            ++count;
            s += alphabet[index];
        }
        last = index;
    }
    if (!count || sum < count * 0.75f) return {};
    const auto start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return {};
    return s.substr(start, s.find_last_not_of(" \t\r\n") - start + 1);
}

std::string conversation(const std::vector<Line>& lines, int width) {
    struct Message {
        bool mine;
        std::string text;
    };
    std::vector<Message> messages;
    const Box* previous = nullptr;
    bool left = false, right = false;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Line& line = lines[i];
        const Box& b = line.box;
        if (decoration(line, width)) {
            previous = nullptr;
            continue;
        }
        const bool mine = b.left > width - b.right;
        if (i + 1 < lines.size()) {
            // A smaller sender name just above a left-hand bubble in a group conversation.
            const Box& next = lines[i + 1].box;
            const bool label = b.height() * 5 <= next.height() * 4 ||
                               line.contrast * 4 < lines[i + 1].contrast * 3;
            if (!mine && label && b.width() < width / 3 &&
                next.top - b.bottom < 5 * next.height() &&
                std::abs(next.left - b.left) < 3 * next.height())
                continue;
        }
        const bool wrapped = previous && b.top - previous->bottom < 2 * b.height() &&
                             std::abs(previous->left - b.left) < 2 * b.height();
        if (wrapped) {
            messages.back().text += line.text;
        } else {
            messages.push_back({mine, line.text});
            (mine ? right : left) = true;
        }
        previous = &b;
    }
    // Only infer roles when both edges are used. Keep the recent turns and leave the end of
    // the model window for the actual draft. Don't begin the context in the middle of a UTF-8 code
    // point.
    std::string text;
    for (std::size_t i = messages.size(); i > 0 && messages.size() - i < 5; --i) {
        const Message& msg = messages[i - 1];
        std::string turn = (left && right ? (msg.mine ? "我：" : "对方：") : "") + msg.text + "\n";
        if (turn.size() + text.size() > 300) {
            if (text.empty()) {
                std::size_t start = turn.size() - 300;
                while ((static_cast<unsigned char>(turn[start]) & 0xc0) == 0x80)
                    ++start;
                text = turn.substr(start);
            }
            break;
        }
        text.insert(0, turn);
    }
    if (!text.empty() && left && right) text += "我：";
    return text;
}

} // namespace cxxime::chat
