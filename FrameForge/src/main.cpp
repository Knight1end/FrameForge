#include <windows.h>
#include <string>
#include <vector>
#include <memory>
#include "GameWindow.h"
#include "CrashLog.h"

namespace {
constexpr int ID_REFRESH = 1001;
constexpr int ID_WINDOWS = 1002;
constexpr int ID_START = 1003;
constexpr int ID_STOP = 1004;
constexpr int ID_STATUS = 1005;

HWND g_list{}, g_status{}, g_start{}, g_stop{};
std::vector<GameWindow> g_windows;
bool g_running = false;

void SetStatus(const std::wstring& text) {
    SetWindowTextW(g_status, text.c_str());
}

void RefreshWindows() {
    SendMessageW(g_list, LB_RESETCONTENT, 0, 0);
    g_windows = FindGameWindows();

    for (const auto& item : g_windows) {
        std::wstring row = item.title + L"   [" + item.process + L"]";
        SendMessageW(g_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row.c_str()));
    }

    if (g_windows.empty())
        SetStatus(L"No suitable windows found. Open a game and press Refresh.");
    else
        SetStatus(std::to_wstring(g_windows.size()) + L" windows detected. Select a game.");
}

void SetRunning(bool running) {
    g_running = running;
    EnableWindow(g_start, !running);
    EnableWindow(g_stop, running);
    SetStatus(running
        ? L"Prototype only: capture/interpolation engine is not implemented yet."
        : L"Stopped. Select a window to prepare the next stage.");
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE: {
        HFONT font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD style,
                        int x, int y, int w, int h, int id) {
            HWND control = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                GetModuleHandleW(nullptr), nullptr);
            SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            return control;
        };

        make(L"STATIC", L"FRAMEFORGE", SS_LEFT, 24, 18, 360, 34, 0);
        make(L"STATIC", L"Game window selection  |  Windows prototype", SS_LEFT,
             24, 52, 520, 22, 0);
        make(L"STATIC", L"Detected windows", SS_LEFT, 24, 92, 250, 22, 0);
        g_list = make(L"LISTBOX", L"", LBS_NOTIFY | WS_VSCROLL | WS_BORDER,
                      24, 118, 552, 230, ID_WINDOWS);
        make(L"BUTTON", L"Refresh", BS_PUSHBUTTON, 24, 364, 112, 34, ID_REFRESH);
        g_start = make(L"BUTTON", L"Start", BS_PUSHBUTTON, 148, 364, 112, 34, ID_START);
        g_stop = make(L"BUTTON", L"Stop", BS_PUSHBUTTON, 272, 364, 112, 34, ID_STOP);
        g_status = make(L"STATIC", L"Starting...", SS_LEFT, 24, 416, 552, 42, ID_STATUS);
        EnableWindow(g_stop, FALSE);
        RefreshWindows();
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case ID_REFRESH:
            RefreshWindows();
            return 0;
        case ID_START: {
            const LRESULT selected = SendMessageW(g_list, LB_GETCURSEL, 0, 0);
            if (selected == LB_ERR || static_cast<size_t>(selected) >= g_windows.size()) {
                SetStatus(L"Select a game window first.");
                return 0;
            }
            const auto& game = g_windows[static_cast<size_t>(selected)];
            SetStatus(L"Selected: " + game.title +
                L". Capture and frame interpolation are the next development milestone.");
            return 0;
        }
        case ID_STOP:
            SetRunning(false);
            return 0;
        }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    InstallCrashLogging();
    const wchar_t CLASS_NAME[] = L"FrameForgeMainWindow";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = CLASS_NAME;

    if (!RegisterClassExW(&wc)) return 1;

    HWND hwnd = CreateWindowExW(0, CLASS_NAME, L"FrameForge - Frame Generation",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 620, 520, nullptr, nullptr, instance, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, showCommand);
    UpdateWindow(hwnd);

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    WriteLog("FrameForge exited normally.");
    return static_cast<int>(message.wParam);
}
