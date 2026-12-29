// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.
#ifndef CXXIME_CHAT_OCR_TEXT_H_
#define CXXIME_CHAT_OCR_TEXT_H_

#include <string>
#include <vector>

namespace cxxime::chat {

// In detector coordinates. right/bottom are exclusive. The box contains the ink, before adding
// margins for recognition. Grouping and choosing speakers must use the ink, not those margins.
struct Box {
    int left, top, right, bottom;
    int width() const { return right - left; }
    int height() const { return bottom - top; }
};

struct Line {
    Box box;
    std::string text;
    int contrast = 255;
};

std::vector<Box> text_boxes(const float* mask, int stride, int width, int height);
std::string decode_line(const float* probabilities, int steps,
                        const std::vector<std::string>& alphabet);
std::string conversation(const std::vector<Line>& lines, int width);

} // namespace cxxime::chat
#endif
