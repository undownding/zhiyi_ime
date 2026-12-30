// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.
#ifndef CXXIME_CHAT_OCR_TESTS_DRAWING_H_
#define CXXIME_CHAT_OCR_TESTS_DRAWING_H_

#include <windows.h>

#include <cxxime/utf8_path.h>

#include "chat_ocr/reader.h"

namespace cxxime::chat::test {

// Synthetic fixtures only. Neither the benchmark nor the interactive test needs a messenger.
class Drawing {
public:
    static constexpr int width = 700, height = 320;

    explicit Drawing(bool dark = false)
        : dark_(dark) {
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
        bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &pixels_, nullptr, 0);
        previous_ = SelectObject(dc_, bitmap_);
        SetBkMode(dc_, TRANSPARENT);
    }
    ~Drawing() {
        SelectObject(dc_, previous_);
        DeleteObject(bitmap_);
        DeleteDC(dc_);
    }
    Drawing(const Drawing&) = delete;
    Drawing& operator=(const Drawing&) = delete;

    Pixels draw(const char* mine, const char* reply, int size = 18) {
        fill(0, 0, width, height, dark_ ? RGB(24, 24, 25) : RGB(242, 242, 242));
        text(L"昨天 18:46", 0, 24, 14, false);
        text(utf8_to_wide_path(mine), 1, 78, size, true);
        text(L"小林同学", -1, 157, 13, false);
        text(utf8_to_wide_path(reply), -1, 188, size, true);
        text(L"19:02", 0, 270, 14, false);
        GdiFlush();
        return {static_cast<const uint8_t*>(pixels_), width, height, width * 4};
    }

    void paint(HDC target, int x, int y) {
        BitBlt(target, x, y, width, height, dc_, 0, 0, SRCCOPY);
    }

private:
    void fill(int x, int y, int right, int bottom, COLORREF color) {
        HBRUSH brush = CreateSolidBrush(color);
        RECT rect{x, y, right, bottom};
        FillRect(dc_, &rect, brush);
        DeleteObject(brush);
    }

    void text(const std::wstring& s, int side, int y, int size, bool bubble) {
        HFONT font = CreateFontW(-size, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                 ANTIALIASED_QUALITY, 0, L"Microsoft YaHei UI");
        auto old = SelectObject(dc_, font);
        SIZE bounds{};
        const int n = static_cast<int>(s.size());
        GetTextExtentPoint32W(dc_, s.c_str(), n, &bounds);
        const int x = side == 0 ? (width - bounds.cx) / 2 : side < 0 ? 67 : width - 67 - bounds.cx;
        if (bubble) {
            fill(x - 12, y - 10, x + bounds.cx + 12, y + bounds.cy + 10,
                 side > 0 ? (dark_ ? RGB(13, 79, 40) : RGB(149, 236, 104))
                          : (dark_ ? RGB(45, 46, 46) : RGB(255, 255, 255)));
            const int avatar = side < 0 ? 8 : width - 46;
            fill(avatar, y - 10, avatar + 36, y + 26, RGB(157, 157, 178));
        }
        SetTextColor(dc_,
                     bubble ? (dark_ ? RGB(235, 235, 235) : RGB(23, 25, 22)) : RGB(145, 145, 145));
        TextOutW(dc_, x, y, s.c_str(), n);
        SelectObject(dc_, old);
        DeleteObject(font);
    }

    bool dark_;
    void* pixels_ = nullptr;
    HDC dc_ = CreateCompatibleDC(nullptr);
    HBITMAP bitmap_{};
    HGDIOBJ previous_{};
};

} // namespace cxxime::chat::test
#endif
