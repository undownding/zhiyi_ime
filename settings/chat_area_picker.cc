// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.

#include "chat_area_picker.h"

#include <windows.h>
#include <windowsx.h>

#include <algorithm>

#include "chat_ocr/window.h"

namespace cxxime::settings {
namespace {

constexpr wchar_t kClass[] = L"ZhiyiChatRegionPicker";
constexpr COLORREF kClear = RGB(255, 0, 255);

struct Selection {
    POINT start{};
    RECT box{};
    bool dragging = false;
    bool done = false;
    bool picked = false;
};

LRESULT CALLBACK overlay_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* s = reinterpret_cast<Selection*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!s) return DefWindowProcW(hwnd, message, wparam, lparam);
    switch (message) {
    case WM_LBUTTONDOWN:
        s->start = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        s->dragging = true;
        SetCapture(hwnd);
        return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP:
        if (s->dragging) {
            const LONG x = GET_X_LPARAM(lparam), y = GET_Y_LPARAM(lparam);
            s->box = {(std::min)(x, s->start.x), (std::min)(y, s->start.y),
                      (std::max)(x, s->start.x), (std::max)(y, s->start.y)};
            InvalidateRect(hwnd, nullptr, FALSE);
            if (message == WM_LBUTTONUP) {
                s->picked = s->done = true;
                s->dragging = false;
                ReleaseCapture();
            }
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd, &paint);
        FillRect(dc, &paint.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        if (s->dragging) {
            const auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
            SetDCBrushColor(dc, kClear);
            FillRect(dc, &s->box, brush);
            RECT outline = s->box;
            SetDCBrushColor(dc, RGB(80, 196, 255));
            for (int i = 0; i < 3; ++i) {
                InflateRect(&outline, 1, 1);
                FrameRect(dc, &outline, brush);
            }
        }
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE) s->done = true;
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wparam) == WA_INACTIVE) s->done = true;
        return DefWindowProcW(hwnd, message, wparam, lparam);
    case WM_CAPTURECHANGED:
        if (s->dragging) s->done = true;
        return 0;
    case WM_RBUTTONDOWN:
    case WM_DISPLAYCHANGE:
    case WM_CANCELMODE:
    case WM_CLOSE:
    case WM_DESTROY:
        s->done = true;
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

HWND root_at(LONG x, LONG y) { return GetAncestor(WindowFromPoint({x, y}), GA_ROOT); }

bool selected_app(const RECT& r, Config::ChatArea& area) {
    if (r.right - r.left < 96 || r.bottom - r.top < 48) return false;
    const HWND window = root_at((r.left + r.right) / 2, (r.top + r.bottom) / 2);
    DWORD pid = 0;
    RECT bounds{};
    if (!window || window == GetShellWindow() || window == GetDesktopWindow() ||
        !GetWindowThreadProcessId(window, &pid) || pid == GetCurrentProcessId() ||
        !chat::window_bounds(window, bounds) || r.left < bounds.left || r.right > bounds.right ||
        r.top < bounds.top || r.bottom > bounds.bottom)
        return false;
    for (LONG x : {r.left, r.right - 1}) {
        for (LONG y : {r.top, r.bottom - 1}) {
            if (root_at(x, y) != window) return false;
        }
    }
    if (!chat::identify_window(window, area) || area.window_class == "Progman" ||
        area.window_class == "WorkerW" || area.window_class == "Shell_TrayWnd" ||
        area.window_class == "Shell_SecondaryTrayWnd")
        return false;
    const int w = bounds.right - bounds.left, h = bounds.bottom - bounds.top;
    area.rect = {MulDiv(r.left - bounds.left, 10000, w), MulDiv(r.top - bounds.top, 10000, h),
                 MulDiv(r.right - bounds.left, 10000, w), MulDiv(r.bottom - bounds.top, 10000, h)};
    return true;
}

} // namespace

BasicServices::ChatPick pick_chat_area(void* parent, Config::ChatArea& area) {
    using Result = BasicServices::ChatPick;
    const HWND owner = static_cast<HWND>(parent);
    if (!IsWindow(owner)) return Result::kInvalid;
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = overlay_proc;
    wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    wc.lpszClassName = kClass;
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return Result::kInvalid;
    const int left = GetSystemMetrics(SM_XVIRTUALSCREEN), top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    Selection selection;
    HWND overlay = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW, kClass, L"",
                                   WS_POPUP, left, top, GetSystemMetrics(SM_CXVIRTUALSCREEN),
                                   GetSystemMetrics(SM_CYVIRTUALSCREEN), nullptr, nullptr,
                                   wc.hInstance, &selection);
    if (!overlay) return Result::kInvalid;
    if (!SetLayeredWindowAttributes(overlay, kClear, 104, LWA_ALPHA | LWA_COLORKEY)) {
        DestroyWindow(overlay);
        return Result::kInvalid;
    }
    // Activate the overlay while Settings is still foreground, then uncover the chat.
    ShowWindow(overlay, SW_SHOW);
    SetForegroundWindow(overlay);
    SetFocus(overlay);
    ShowWindow(owner, SW_HIDE);
    UpdateWindow(overlay);
    MSG msg{};
    while (!selection.done && GetForegroundWindow() == overlay && IsWindow(owner)) {
        const int got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0) PostQuitMessage(static_cast<int>(msg.wParam));
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (GetCapture() == overlay) ReleaseCapture();
    DestroyWindow(overlay);

    Result result = Result::kCancelled;
    if (selection.picked) {
        OffsetRect(&selection.box, left, top);
        result = selected_app(selection.box, area) ? Result::kPicked : Result::kInvalid;
    }
    if (IsWindow(owner)) {
        ShowWindow(owner, SW_SHOW);
        SetForegroundWindow(owner);
    }
    return result;
}

} // namespace cxxime::settings
