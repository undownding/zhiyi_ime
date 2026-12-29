// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.
#ifndef CXXIME_CHAT_OCR_MODULE_H_
#define CXXIME_CHAT_OCR_MODULE_H_

#include <windows.h>

#include "reader.h"

namespace cxxime::chat {

// A single owner on a background thread. Only loads the build's own DLL beside the exe.
class Module {
public:
    Module() = default;
    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;
    ~Module();

    enum class Status { kMissing, kUnavailable, kReady };
    Status open();
    Reader* reader() const { return reader_; }

private:
    HMODULE library_ = nullptr;
    Reader* reader_ = nullptr;
};

} // namespace cxxime::chat
#endif
