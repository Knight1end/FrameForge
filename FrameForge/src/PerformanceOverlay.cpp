#include "PerformanceOverlay.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace {
constexpr int OVERLAY_WIDTH = 300;
constexpr int OVERLAY_HEIGHT = 174;
constexpr COLORREF BG = RGB(18, 22, 30);
constexpr COLORREF FG = RGB(235, 240, 248);
constexpr COLORREF MUTED = RGB(145, 157, 174);
constexpr COLORREF CAPTURE = RGB(65, 190, 255);
constexpr COLORREF GENERATED = RGB(110, 230, 145);
}

bool PerformanceOverlay::Initialize() {
    if (hwnd_) return true;
    static const wchar_t* className = L"FrameForgePerformanceOverlay";
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WindowProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = className;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return false;
        registered = true;
    }

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT |
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        className, L"FrameForge Performance",
        WS_POPUP, 0, 0, OVERLAY_WIDTH, OVERLAY_HEIGHT,
        nullptr, nullptr, GetModuleHandleW(nullptr), this);
    if (!hwnd_) return false;
    SetLayeredWindowAttributes(hwnd_, 0, 232, LWA_ALPHA);
    return true;
}

void PerformanceOverlay::SetTarget(HWND target) {
    target_ = target;
    RefreshVisibility();
}

void PerformanceOverlay::Toggle() {
    enabled_ = !enabled_;
    RefreshVisibility();
}

void PerformanceOverlay::Update(float captureFps, float generatedFps, float captureAgeMs, bool aiReady) {
    captureFps_ = std::max(0.0f, captureFps);
    generatedFps_ = std::max(0.0f, generatedFps);
    captureAgeMs_ = std::max(0.0f, captureAgeMs);
    aiReady_ = aiReady;
    // The UI refreshes around 30 times per second. The graph is a 60-second
    // history, so record one sample per second rather than duplicating values.
    const auto now = std::chrono::steady_clock::now();
    if (lastHistorySample_.time_since_epoch().count() == 0 ||
        now - lastHistorySample_ >= std::chrono::seconds(1)) {
        captureHistory_[historyIndex_] = captureFps_;
        generatedHistory_[historyIndex_] = generatedFps_;
        historyIndex_ = (historyIndex_ + 1) % captureHistory_.size();
        lastHistorySample_ = now;
    }
    RefreshVisibility();
    if (hwnd_ && IsWindowVisible(hwnd_)) InvalidateRect(hwnd_, nullptr, FALSE);
}

void PerformanceOverlay::RefreshVisibility() {
    if (!hwnd_) return;
    if (!enabled_ || !target_ || !IsWindow(target_) || IsIconic(target_)) {
        ShowWindow(hwnd_, SW_HIDE);
        return;
    }

    HWND foreground = GetForegroundWindow();
    HWND foregroundRoot = foreground ? GetAncestor(foreground, GA_ROOT) : nullptr;
    HWND targetRoot = GetAncestor(target_, GA_ROOT);
    if (foregroundRoot != targetRoot) {
        ShowWindow(hwnd_, SW_HIDE);
        return;
    }

    // Anchor to the client area so the HUD follows the actual game viewport,
    // not the title bar/window frame. This also handles borderless and resized windows.
    RECT client{};
    if (!GetClientRect(target_, &client)) {
        ShowWindow(hwnd_, SW_HIDE);
        return;
    }
    POINT origin{ client.left, client.top };
    if (!ClientToScreen(target_, &origin)) {
        ShowWindow(hwnd_, SW_HIDE);
        return;
    }
    const int x = origin.x + 12;
    const int y = origin.y + 12;
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, OVERLAY_WIDTH, OVERLAY_HEIGHT,
        SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void PerformanceOverlay::Paint(HDC dc) {
    RECT client{ 0, 0, OVERLAY_WIDTH, OVERLAY_HEIGHT };
    HBRUSH bg = CreateSolidBrush(BG);
    FillRect(dc, &client, bg);
    DeleteObject(bg);

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, FG);
    HFONT font = CreateFontW(16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    HFONT small = CreateFontW(12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    HGDIOBJ oldFont = SelectObject(dc, font);
    const std::wstring title = L"FRAMEFORGE  |  F2: show/hide";
    TextOutW(dc, 12, 9, title.c_str(), static_cast<int>(title.size()));
    SelectObject(dc, small);

    SetTextColor(dc, CAPTURE);
    std::wstring capture = L"DESKTOP UPDATES  " + std::to_wstring(static_cast<int>(captureFps_ + 0.5f)) + L" FPS";
    TextOutW(dc, 12, 34, capture.c_str(), static_cast<int>(capture.size()));

    SetTextColor(dc, GENERATED);
    std::wstring generated = aiReady_
        ? L"PREVIEW RIFE  " + std::to_wstring(static_cast<int>(generatedFps_ + 0.5f)) + L" FPS"
        : L"PREVIEW RIFE  --  AI ENGINE UNAVAILABLE";
    TextOutW(dc, 12, 52, generated.c_str(), static_cast<int>(generated.size()));

    SetTextColor(dc, MUTED);
    SetTextColor(dc, MUTED);
    std::wstring age = L"CAPTURE AGE  " + std::to_wstring(captureAgeMs_) + L" ms";
    TextOutW(dc, 12, 72, age.c_str(), static_cast<int>(age.size()));
    const wchar_t* note = L"Preview outputs are not in-game inserted FPS";
    TextOutW(dc, 12, 91, note, lstrlenW(note));
    const wchar_t* hotkey = L"Controller: hold LB+RB+View+Menu";
    TextOutW(dc, 12, 101, hotkey, lstrlenW(hotkey));

    RECT graph{ 12, 120, 288, 163 };
    HPEN gridPen = CreatePen(PS_SOLID, 1, RGB(48, 57, 70));
    HGDIOBJ oldPen = SelectObject(dc, gridPen);
    for (int i = 0; i <= 2; ++i) {
        int y = graph.top + i * (graph.bottom - graph.top) / 2;
        MoveToEx(dc, graph.left, y, nullptr);
        LineTo(dc, graph.right, y);
    }

    float graphMax = 60.0f;
    for (float value : captureHistory_) graphMax = (std::max)(graphMax, value);
    for (float value : generatedHistory_) graphMax = (std::max)(graphMax, value);
    graphMax = std::ceil(graphMax / 30.0f) * 30.0f;

    auto drawSeries = [&](const std::array<float, 60>& values, COLORREF color) {
        HPEN pen = CreatePen(PS_SOLID, 2, color);
        SelectObject(dc, pen);
        POINT points[60]{};
        for (size_t i = 0; i < values.size(); ++i) {
            const size_t index = (historyIndex_ + i) % values.size();
            const float value = std::clamp(values[index], 0.0f, graphMax);
            points[i].x = graph.left + static_cast<LONG>(i) * (graph.right - graph.left - 1) / 59;
            points[i].y = graph.bottom - 1 - static_cast<LONG>(value / graphMax * (graph.bottom - graph.top - 2));
        }
        Polyline(dc, points, 60);
        SelectObject(dc, oldPen);
        DeleteObject(pen);
    };
    drawSeries(captureHistory_, CAPTURE);
    drawSeries(generatedHistory_, GENERATED);
    SelectObject(dc, oldPen);
    DeleteObject(gridPen);
    SelectObject(dc, oldFont);
    DeleteObject(font);
    DeleteObject(small);
}

LRESULT CALLBACK PerformanceOverlay::WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<PerformanceOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<PerformanceOverlay*>(create->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->HandleMessage(hwnd, message, wParam, lParam)
                : DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT PerformanceOverlay::HandleMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        Paint(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void PerformanceOverlay::Shutdown() {
    if (hwnd_) DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    target_ = nullptr;
}
