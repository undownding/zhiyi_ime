// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.
#ifndef CXXIME_CHAT_OCR_WINDOW_H_
#define CXXIME_CHAT_OCR_WINDOW_H_

#include <windows.h>

#include <memory>

#include <cxxime/config.h>

#include "reader.h"

namespace cxxime::chat {

// Settings selects the visible frame (DWM, not the invisible resize border).
bool window_bounds(HWND window, RECT& bounds);
bool identify_window(HWND window, Config::ChatArea& area);
bool same_app(const Config::ChatArea& a, const Config::ChatArea& b);

struct Target {
    HWND window = nullptr;
    HWND focus = nullptr;
    DWORD pid = 0;

    // On the input thread: no image, disk access, text reads or calls into the host.
    static Target foreground(DWORD peer_pid);
    bool current() const;
};

// A single graphics-capture frame, cropped on the GPU. Only the selected rectangle is
// mapped for CPU access. Called on the OCR worker, never an input or window thread.
class Capture {
public:
    Capture();
    ~Capture();
    std::string read(Reader& reader, const Target& target, const Config::ChatArea& area,
                     bool (*cancelled)(void*), void* job);

private:
    struct Device;
    std::unique_ptr<Device> device_; // reuse the D3D device only, never frames or sessions
};

} // namespace cxxime::chat
#endif
