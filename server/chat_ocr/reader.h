// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.
#ifndef CXXIME_CHAT_OCR_READER_H_
#define CXXIME_CHAT_OCR_READER_H_

#include <cstddef>
#include <cstdint>

namespace cxxime::chat {

// The optional DLL uses the same dynamic CRT as OpenVINO. Only borrowed buffers cross the boundary.
struct Pixels {
    const std::uint8_t* bgra;
    int width, height, stride;
};

class Reader {
public:
    // A single cropped picture, top row first. No image, text or callback is retained between
    // calls.
    virtual bool recognize(Pixels image, char* text, std::size_t bytes, bool (*cancelled)(void*),
                           void* job) noexcept = 0;
    virtual void release() noexcept = 0;

protected:
    ~Reader() = default;
};

using OpenReader = Reader* (*)(const wchar_t* directory) noexcept;
inline constexpr char kOpenReader[] = "zhiyi_open_chat_ocr";
inline constexpr std::size_t kTextBytes = 512;

} // namespace cxxime::chat
#endif
