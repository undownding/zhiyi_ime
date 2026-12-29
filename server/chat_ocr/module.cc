// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.

#include "module.h"

#include <filesystem>

namespace cxxime::chat {

Module::~Module() {
    if (reader_) reader_->release();
    if (library_) FreeLibrary(library_);
}

Module::Status Module::open() {
    if (reader_) return Status::kReady;
    if (library_) return Status::kUnavailable;
    wchar_t path[4096]{};
    const DWORD length = GetModuleFileNameW(nullptr, path, 4096);
    if (!length || length >= 4096) return Status::kMissing;
    const auto dir = std::filesystem::path(path).parent_path() / L"chat-ocr";
    library_ =
        LoadLibraryExW((dir / L"zhiyi-chat-ocr.dll").c_str(), nullptr,
                       LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_APPLICATION_DIR |
                           LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library_) return Status::kMissing;
    const auto create = reinterpret_cast<OpenReader>(GetProcAddress(library_, kOpenReader));
    if (create) reader_ = create(dir.c_str());
    return reader_ ? Status::kReady : Status::kUnavailable;
}

} // namespace cxxime::chat
