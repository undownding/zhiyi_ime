// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.
//
// Manual, interactive. Run with tests/session.py, which starts an isolated development server.
// Only this synthetic window is on the allowlist. No test interacts with an installed IME.
#include "drawing.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>

#include <cxxime/ipc_client.h>
#include <cxxime/ui_channel.h>

#include "chat_ocr/window.h"

namespace {
using namespace cxxime;
using namespace cxxime::chat;
using namespace std::chrono;

constexpr UINT kTestPasswordFocus = WM_APP + 1;

LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_CREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        CreateWindowW(L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_PASSWORD, 410, 370, 80, 20, hwnd,
                      reinterpret_cast<HMENU>(1), create->hInstance, nullptr);
    } else if (msg == kTestPasswordFocus) {
        HWND field = wparam ? GetDlgItem(hwnd, 1) : hwnd;
        SetFocus(field);
        return field && GetFocus() == field;
    } else if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        FillRect(dc, &ps.rcPaint, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        auto* fixture = reinterpret_cast<test::Drawing*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        fixture->paint(dc, 100, 40);
        constexpr auto banner = L"Zhiyi OCR test — click here if this window isn't active";
        TextOutW(dc, 30, 10, banner, lstrlenW(banner));
        TextOutW(dc, 5, 130, L"联系人列表", 5);
        TextOutW(dc, 30, 370, L"区域外文字", 5);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

struct Observation {
    std::string before, after;
    int notifications = 0;
};

bool run(HWND window, IpcClient& client, uint32_t id) {
    const auto pid = GetCurrentProcessId();
    const auto until = steady_clock::now() + seconds(25);
    while (Target::foreground(pid).window != window) {
        if (steady_clock::now() >= until || !IsWindow(window)) {
            std::cerr << "The synthetic window must stay in the foreground\n";
            return false;
        }
        std::this_thread::sleep_for(milliseconds(20));
    }
    if (Target::foreground(pid + 1).window || !client.focus_in(id)) {
        std::cerr << "Focus check failed\n";
        return false;
    }
    std::atomic<int> count{0};
    UiChannelClient ui;
    if (!ui.start(
            [&](const UiCommand& cmd) {
                if (cmd.type == UiCommandType::kRefreshCandidates && cmd.session_id == id) ++count;
            },
            std::wstring(UI_PIPE_BASE_NAME) + L"-Test")) {
        std::cerr << "UI channel did not start\n";
        return false;
    }
    UiPresentationSnapshot snapshot{};
    snapshot.session_id = id;
    snapshot.target_window = reinterpret_cast<uint64_t>(window);
    snapshot.session_generation = snapshot.target_generation = 1;
    snapshot.composition_generation = snapshot.presentation_generation = 1;
    if (!ui.publish_latest(snapshot)) {
        std::cerr << "Initial snapshot failed\n";
        return false;
    }
    std::this_thread::sleep_for(milliseconds(350));

    bool ok = true;
    auto type = [&](bool checked, bool priv, bool cancel, int pause_ms) {
        Observation result;
        if (GetForegroundWindow() != window) {
            std::cerr << "Synthetic window lost focus\n";
            ok = false;
            return result;
        }
        if (!client.clear_composition(id) ||
            !client.set_context(
                id, "", kContextTextRead | kContextNewInputBox | (priv ? kContextPrivate : 0))) {
            std::cerr << "Cannot reset composition\n";
            ok = false;
            return result;
        }
        ++snapshot.composition_generation;
        ++snapshot.presentation_generation;
        if (!ui.publish_latest(snapshot)) ok = false;
        const auto start = steady_clock::now();
        const int initial = count;
        IPCResponse response{};
        long long first_ms = -1;
        for (char c : std::string(cancel ? "Y" : "YOUJIAN")) {
            if (!client.process_key(id, c, 0, response, false, {}, {}, false,
                                    checked && first_ms < 0) ||
                response.status != IPCStatus::OK) {
                std::cerr << "Key failed with status " << int(response.status) << "\n";
                ok = false;
                return result;
            }
            if (first_ms < 0) {
                first_ms = duration_cast<milliseconds>(steady_clock::now() - start).count();
                if (pause_ms) std::this_thread::sleep_for(milliseconds(pause_ms));
            }
        }
        result.before = response.candidates[0];
        if (cancel) client.clear_composition(id);
        while (count == initial && steady_clock::now() - start < milliseconds(950))
            std::this_thread::sleep_for(milliseconds(5));
        if (!cancel &&
            (!client.refresh_candidates(id, response) || response.status != IPCStatus::OK))
            ok = false;
        result.after = response.candidates[0];
        result.notifications = count - initial;
        // Actually commit the word after OCR so the isolated tier-2 log has an input event.
        if (pause_ms == 500 &&
            (!client.process_key(id, VK_SPACE, 0, response) || response.status != IPCStatus::OK ||
             response.commit_text != result.after))
            ok = false;
        std::cout << "checked=" << checked << " private=" << priv << " cancel=" << cancel
                  << " pause=" << pause_ms << " first-key=" << first_ms << "ms elapsed="
                  << duration_cast<milliseconds>(steady_clock::now() - start).count()
                  << "ms refresh=" << result.notifications << " " << result.before << " -> "
                  << result.after << std::endl;
        return result;
    };
    const auto blind = type(false, false, false, 0);
    const auto hidden = type(true, true, false, 0);
    if (!SendMessageW(window, kTestPasswordFocus, 1, 0) || Target::foreground(pid).window)
        ok = false;
    const auto password = type(true, false, false, 0); // ES_PASSWORD even if a client misreports it
    if (!SendMessageW(window, kTestPasswordFocus, 0, 0)) ok = false;
    const auto quick = type(true, false, false, 0);
    const auto slow = type(true, false, false, 500);
    const auto cancelled = type(true, false, true, 0);
    const auto next = type(false, false, false, 0);
    const auto idle = type(true, false, false, 10200);
    client.clear_composition(id);
    ui.stop();
    return ok && blind.notifications == 0 && hidden.notifications == 0 &&
           cancelled.notifications == 0 && password.notifications == 0 && idle.notifications == 1 &&
           idle.after == blind.after && next.notifications == 0 && !blind.after.empty() &&
           next.after == blind.after && quick.notifications == 1 && quick.after == "右键" &&
           quick.after != blind.after && slow.before == quick.after;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    // Only talk to the development server the test script started.
    const auto pipe = std::wstring(IPC_PIPE_BASE_NAME) + L"-Test";
    const auto name = make_user_pipe_name(pipe);
    const auto deadline = steady_clock::now() + seconds(12);
    while (!WaitNamedPipeW(name.c_str(), 200) && steady_clock::now() < deadline)
        std::this_thread::sleep_for(milliseconds(50));
    HANDLE peer = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                              0, nullptr);
    if (peer == INVALID_HANDLE_VALUE) {
        std::cerr << "No test pipe (" << GetLastError() << ")\n";
        return 2;
    }
    ULONG pid = 0;
    const bool verified =
        GetNamedPipeServerProcessId(peer, &pid) && pid == std::strtoul(argv[1], nullptr, 10);
    IpcClient client;
    const bool connected = verified && client.connect(pipe);
    CloseHandle(peer);
    if (!verified) {
        std::cerr << "Test pipe owner mismatch " << pid << " vs " << argv[1] << "\n";
        return 2;
    }
    uint32_t id = 0;
    if (!connected || !client.start_session(id, kClientCapabilityCandidateRefresh |
                                                    kClientCapabilityLongContext)) {
        std::cerr << "Cannot create a session on the test server\n";
        return 2;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    test::Drawing drawing;
    drawing.draw("这个菜单怎么打开？", "用鼠标点右键试试。");
    WNDCLASSW wc{};
    wc.lpfnWndProc = window_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ZhiyiSyntheticChatOCR";
    if (!RegisterClassW(&wc)) {
        std::cerr << "Cannot register the fixture class\n";
        return 2;
    }
    HWND window =
        CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"Zhiyi Synthetic OCR Test", WS_POPUP,
                        60, 60, 800, 400, nullptr, nullptr, wc.hInstance, &drawing);
    if (!window) {
        std::cerr << "Cannot create the fixture window\n";
        return 2;
    }
    ShowWindow(window, SW_SHOWNORMAL);
    UpdateWindow(window);
    SetForegroundWindow(window);
    SetFocus(window);
    std::atomic<bool> done{false};
    bool passed = false;
    auto thread_id = GetCurrentThreadId();
    std::thread worker([&] {
        passed = run(window, client, id);
        done = true;
        PostThreadMessageW(thread_id, WM_NULL, 0, 0);
    });
    MSG msg{};
    while (!done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    worker.join();
    DestroyWindow(window);
    client.exit_server(id);
    return passed ? 0 : 1;
}
