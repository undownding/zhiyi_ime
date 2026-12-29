// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.

#include "window.h"

#include <dwmapi.h>

#include <cxxime/utf8_path.h>

namespace cxxime::chat {

bool window_bounds(HWND window, RECT& bounds) {
    DWORD cloaked = 0;
    if (!window || !IsWindowVisible(window) || IsIconic(window) ||
        FAILED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) ||
        cloaked ||
        FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))))
        return false;
    return bounds.right > bounds.left && bounds.bottom > bounds.top;
}

bool identify_window(HWND window, Config::ChatArea& area) {
    DWORD pid = 0;
    wchar_t name[256]{};
    if (!window || !GetWindowThreadProcessId(window, &pid) || !GetClassNameW(window, name, 256))
        return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    wchar_t path[2048]{};
    DWORD length = 2048;
    const BOOL ok = QueryFullProcessImageNameW(process, 0, path, &length);
    CloseHandle(process);
    if (!ok) return false;
    area.path = wide_to_utf8_path({path, length});
    area.window_class = wide_to_utf8_path(name);
    return !area.path.empty() && area.path.size() <= 2048 && !area.window_class.empty();
}

bool same_app(const Config::ChatArea& a, const Config::ChatArea& b) {
    if (a.window_class.empty() || a.window_class != b.window_class) return false;
    auto left = utf8_fs_path(a.path), right = utf8_fs_path(b.path);
    if (!left.is_absolute() || !right.is_absolute()) return false;
    return CompareStringOrdinal(left.make_preferred().c_str(), -1, right.make_preferred().c_str(),
                                -1, TRUE) == CSTR_EQUAL;
}

Target Target::foreground(DWORD peer_pid) {
    const HWND window = GetForegroundWindow();
    DWORD pid = 0;
    if (!window || !peer_pid || !GetWindowThreadProcessId(window, &pid) || pid != peer_pid ||
        IsIconic(window))
        return {};
    GUITHREADINFO info{sizeof(info)};
    if (!GetGUIThreadInfo(0, &info) || info.hwndActive != window || !info.hwndFocus ||
        GetAncestor(info.hwndFocus, GA_ROOT) != window ||
        (info.flags & (GUI_INMENUMODE | GUI_INMOVESIZE)))
        return {};
    DWORD focus_pid = 0;
    if (!GetWindowThreadProcessId(info.hwndFocus, &focus_pid) || focus_pid != pid) return {};
    // Native edit controls can also advertise ES_PASSWORD without a TSF input scope.
    wchar_t type[256]{};
    if (!GetClassNameW(info.hwndFocus, type, 256)) return {};
    if ((_wcsicmp(type, L"Edit") == 0 || _wcsnicmp(type, L"RichEdit", 8) == 0) &&
        (GetWindowLongPtrW(info.hwndFocus, GWL_STYLE) & ES_PASSWORD))
        return {};
    return {window, info.hwndFocus, pid};
}

bool Target::current() const {
    const Target now = foreground(pid);
    return window && now.window == window && now.focus == focus;
}

} // namespace cxxime::chat
