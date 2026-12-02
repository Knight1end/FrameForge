#include <windows.h>
#include <Xinput.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>
#include "GameWindow.h"
#include "CrashLog.h"
#include "Capture.h"
#include "FrameInterpolation.h"
#include "PerformanceOverlay.h"

namespace {
constexpr int ID_REFRESH = 1001;
constexpr int ID_WINDOWS = 1002;
constexpr int ID_START = 1003;
constexpr int ID_STOP = 1004;
constexpr int ID_STATUS = 1005;
constexpr int ID_OVERLAY_HOTKEY = 1006;
constexpr int ID_QUALITY = 1007;
constexpr int ID_CAPTURE_RATE = 1008;
constexpr int ID_ATTACH_HOOK = 1009;
constexpr UINT_PTR TIMER_CAPTURE = 1;

HWND g_list{}, g_status{}, g_start{}, g_stop{}, g_main{}, g_quality{}, g_captureRate{}, g_attachHook{};
std::vector<GameWindow> g_windows;
CaptureSession g_capture;
FrameInterpolationEngine g_interpolator;
CaptureFrame g_frame;
CaptureFrame g_generatedFrame;
bool g_running = false;
PerformanceOverlay g_overlay;
std::uint64_t g_lastFrameSequence = 0;
std::uint64_t g_framesInWindow = 0;
std::uint64_t g_generatedFramesInWindow = 0;
std::uint64_t g_lastGeneratedSequence = 0;
std::chrono::steady_clock::time_point g_fpsWindowStart{};
std::chrono::steady_clock::time_point g_controllerChordStart{};
bool g_controllerChordLatched = false;
float g_captureFps = 0.0f;
float g_captureAgeMs = 0.0f;
float g_generatedFps = 0.0f;
float g_inferenceMs = 0.0f;
FrameInterpolationMetrics g_rifeMetrics{};
bool g_aiReady = false;
bool g_cpuFallback = false;

UINT SelectedCaptureInterval() {
    const LRESULT selection = g_captureRate ? SendMessageW(g_captureRate, CB_GETCURSEL, 0, 0) : 1;
    return selection == 0 ? 8U : (selection == 2 ? 33U : 16U);
}

int SelectedRifeScale() {
    const LRESULT selection = g_quality ? SendMessageW(g_quality, CB_GETCURSEL, 0, 0) : 0;
    return selection == 3 ? 0 : (selection == 2 ? 2 : (selection == 1 ? 3 : 4));
}

void ApplyRifeScaleSetting() {
    const std::wstring value = std::to_wstring(SelectedRifeScale());
    SetEnvironmentVariableW(L"FRAMEFORGE_RIFE_SCALE", value.c_str());
}

void DrawPanel(HDC dc, RECT rect, COLORREF fill, COLORREF border) {
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, 12, 12);
    SelectObject(dc, oldBrush); SelectObject(dc, oldPen);
    DeleteObject(brush); DeleteObject(pen);
}
void DrawUiText(HDC dc, const wchar_t* value, int x, int y, int height,
                COLORREF color, int weight = FW_NORMAL, int size = 10) {
    HFONT font = CreateFontW(-MulDiv(size, GetDeviceCaps(dc, LOGPIXELSY), 72),
        0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, color);
    RECT r{ x, y, x + 560, y + height };
    DrawTextW(dc, value, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, old); DeleteObject(font);
}
void DrawMetric(HDC dc, int x, const wchar_t* label, const std::wstring& value,
                const wchar_t* suffix, COLORREF accent) {
    RECT card{ x, 616, x + 137, 674 };
    DrawPanel(dc, card, RGB(28, 32, 41), RGB(49, 56, 68));
    DrawUiText(dc, label, x + 12, 621, 16, RGB(147, 158, 176), FW_SEMIBOLD, 8);
    DrawUiText(dc, value.c_str(), x + 12, 638, 27, accent, FW_BOLD, 16);
    DrawUiText(dc, suffix, x + 80, 643, 18, RGB(147, 158, 176), FW_NORMAL, 8);
}

void SetStatus(const std::wstring& text) {
    SetWindowTextW(g_status, text.c_str());
}

void RefreshWindows() {
    SendMessageW(g_list, LB_RESETCONTENT, 0, 0);
    g_windows = FindGameWindows();

    for (const auto& item : g_windows) {
        std::wstring row = item.title + L"   [" + item.process + L"]   {" + item.graphicsRuntime + L"}";
        SendMessageW(g_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row.c_str()));
    }

    if (g_windows.empty())
        SetStatus(L"No suitable windows found. Open a game and press Refresh.");
    else
        SetStatus(std::to_wstring(g_windows.size()) + L" windows detected. Select a game.");
}

void StopCapture() {
    KillTimer(g_main, TIMER_CAPTURE);
    g_capture.Stop();
    g_interpolator.Stop();
    g_aiReady = false;
    g_cpuFallback = false;
    g_running = false;
    g_frame = {};
    g_generatedFrame = {};
    g_overlay.SetTarget(nullptr);
    g_lastFrameSequence = 0;
    g_framesInWindow = 0;
    g_generatedFramesInWindow = 0;
    g_lastGeneratedSequence = 0;
    g_captureFps = 0.0f;
    g_generatedFps = 0.0f;
    g_inferenceMs = 0.0f;
    g_captureAgeMs = 0.0f;
    g_overlay.Update(0.0f, 0.0f, 0.0f, false);
    EnableWindow(g_start, TRUE);
    EnableWindow(g_stop, FALSE);
    InvalidateRect(g_main, nullptr, FALSE);
}

void StartCapture() {
    const LRESULT selected = SendMessageW(g_list, LB_GETCURSEL, 0, 0);
    if (selected == LB_ERR || static_cast<size_t>(selected) >= g_windows.size()) {
        SetStatus(L"Select a game window first.");
        return;
    }

    const HWND target = g_windows[static_cast<size_t>(selected)].handle;
    if (!g_capture.Start(target)) {
        SetStatus(g_capture.GetError());
        return;
    }

    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring modelPath(exePath);
    const auto slash = modelPath.find_last_of(L"\\/");
    modelPath = (slash == std::wstring::npos ? L"" : modelPath.substr(0, slash + 1)) +
        L"models\\rife49.onnx";
    ApplyRifeScaleSetting();
    std::wstring aiError;
    g_cpuFallback = false;
    g_aiReady = g_interpolator.Start(modelPath, true, aiError);
    if (!g_aiReady) {
        // Keep RIFE usable when CUDA/cuDNN is missing or incompatible. Clearly
        // report the fallback because CPU inference may be substantially slower.
        const std::wstring cudaError = aiError;
        std::wstring cpuError;
        g_aiReady = g_interpolator.Start(modelPath, false, cpuError);
        if (g_aiReady) {
            g_cpuFallback = true;
            aiError = L"CUDA unavailable (" + cudaError + L"). Running RIFE on CPU; fix CUDA 13 + cuDNN 9 for GPU inference.";
        } else {
            aiError = L"CUDA unavailable: " + cudaError + L" | CPU fallback unavailable: " + cpuError;
        }
    }

    g_running = true;
    g_overlay.SetTarget(target);
    g_lastFrameSequence = 0;
    g_framesInWindow = 0;
    g_generatedFramesInWindow = 0;
    g_lastGeneratedSequence = 0;
    g_captureFps = 0.0f;
    g_generatedFps = 0.0f;
    g_inferenceMs = 0.0f;
    g_captureAgeMs = 0.0f;
    g_fpsWindowStart = std::chrono::steady_clock::now();
    EnableWindow(g_start, FALSE);
    EnableWindow(g_stop, TRUE);
    if (g_aiReady) {
        SetStatus(g_cpuFallback
            ? L"RIFE CPU fallback active. Preview only; slower than CUDA. " + aiError
            : L"RIFE CUDA interpolation active. Preview only; game presentation is not implemented.");
    } else {
        SetStatus(L"Capture active; AI interpolation unavailable: " + aiError);
    }
    // Poll capture at approximately 60 Hz so the UI does not throttle RIFE input to 30 Hz.
    SetTimer(g_main, TIMER_CAPTURE, SelectedCaptureInterval(), nullptr);
}

// XInput shortcut: hold LB + RB + View/Back + Menu/Start for 650 ms.
// A latch prevents repeated toggles while the chord remains held.
void PollControllerHotkey() {
    constexpr WORD chord = XINPUT_GAMEPAD_LEFT_SHOULDER |
        XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START;
    bool held = false;
    for (DWORD index = 0; index < XUSER_MAX_COUNT; ++index) {
        XINPUT_STATE state{};
        if (XInputGetState(index, &state) == ERROR_SUCCESS &&
            (state.Gamepad.wButtons & chord) == chord) {
            held = true;
            break;
        }
    }
    if (!held) {
        g_controllerChordStart = {};
        g_controllerChordLatched = false;
        return;
    }
    if (g_controllerChordLatched) return;
    const auto now = std::chrono::steady_clock::now();
    if (g_controllerChordStart.time_since_epoch().count() == 0) {
        g_controllerChordStart = now;
        return;
    }
    if (now - g_controllerChordStart >= std::chrono::milliseconds(650)) {
        g_overlay.Toggle();
        g_controllerChordLatched = true;
    }
}

void PaintPreview(HDC dc) {
    RECT area{ 492, 112, 1060, 580 };
    HBRUSH background = CreateSolidBrush(RGB(22, 25, 31));
    FillRect(dc, &area, background);
    DeleteObject(background);
    FrameRect(dc, &area, static_cast<HBRUSH>(GetStockObject(GRAY_BRUSH)));

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(225, 230, 238));

    const CaptureFrame& previewFrame = g_generatedFrame.bgra.empty() ? g_frame : g_generatedFrame;
    if (previewFrame.bgra.empty()) {
        const wchar_t* message = L"Live capture preview";
        DrawUiText(dc, message, 512, 132, 28, RGB(224, 231, 242), FW_SEMIBOLD, 14);
        const wchar_t* detail = L"Select a game window and press Start.";
        DrawUiText(dc, detail, 512, 166, 24, RGB(139, 151, 170), FW_NORMAL, 10);
        return;
    }

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = previewFrame.width;
    info.bmiHeader.biHeight = -previewFrame.height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    const int destWidth = area.right - area.left - 20;
    const int destHeight = area.bottom - area.top - 20;
    const double scale = (std::min)(
        static_cast<double>(destWidth) / previewFrame.width,
        static_cast<double>(destHeight) / previewFrame.height);
    const int width = static_cast<int>(previewFrame.width * scale);
    const int height = static_cast<int>(previewFrame.height * scale);
    const int x = area.left + (area.right - area.left - width) / 2;
    const int y = area.top + (area.bottom - area.top - height) / 2;

    // Keep the full-resolution frame in memory and use GDI's highest-quality
    // stretch mode only for the on-screen preview. HALFTONE is substantially
    // better than the default COLORONCOLOR mode when reducing game frames.
    const int saved = SaveDC(dc);
    if (width == previewFrame.width && height == previewFrame.height) {
        // Avoid resampling entirely when the preview happens to be 1:1.
        SetDIBitsToDevice(dc, x, y, previewFrame.width, previewFrame.height,
            0, 0, 0, previewFrame.height, previewFrame.bgra.data(),
            &info, DIB_RGB_COLORS);
    } else {
        SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc, 0, 0, nullptr);
        StretchDIBits(dc, x, y, width, height, 0, 0,
            previewFrame.width, previewFrame.height, previewFrame.bgra.data(),
            &info, DIB_RGB_COLORS, SRCCOPY);
    }
    if (saved != 0)
        RestoreDC(dc, saved);

    const std::wstring previewMode = g_generatedFrame.bgra.empty()
        ? std::wstring(L"  |  Capture preview")
        : std::wstring(L"  |  RIFE midpoint  |  ") + std::to_wstring(g_inferenceMs) + L" ms inference";
    const std::wstring size = std::to_wstring(previewFrame.width) + L" x " +
        std::to_wstring(previewFrame.height) + previewMode;
    DrawUiText(dc, size.c_str(), 500, 582, 17, RGB(151, 163, 181), FW_NORMAL, 8);
    if (g_aiReady) {
        const std::wstring stages =
            L"PREP " + std::to_wstring(static_cast<int>(g_rifeMetrics.preprocessMs + 0.5f)) +
            L" ms  |  ORT RUN " + std::to_wstring(static_cast<int>(g_rifeMetrics.ortRunMs + 0.5f)) +
            L" ms  |  REBUILD " + std::to_wstring(static_cast<int>(g_rifeMetrics.reconstructMs + 0.5f)) +
            L" ms  |  QUEUE DROPS " + std::to_wstring(g_rifeMetrics.droppedPendingFrames);
        DrawUiText(dc, stages.c_str(), 500, 599, 15, RGB(115, 190, 205), FW_NORMAL, 7);
    }
}

void AttachSelectedGame() {
    const LRESULT selected = SendMessageW(g_list, LB_GETCURSEL, 0, 0);
    if (selected == LB_ERR || static_cast<size_t>(selected) >= g_windows.size()) {
        SetStatus(L"Select a detected game window first.");
        return;
    }

    const GameWindow& selectedGame = g_windows[static_cast<size_t>(selected)];
    if (selectedGame.graphicsRuntime.find(L"Vulkan") != std::wstring::npos) {
        SetStatus(L"Vulkan runtime detected. DXGI/D3D11 hook is not compatible; Vulkan frame insertion is not enabled yet.");
        return;
    }
    if (selectedGame.graphicsRuntime.find(L"D3D12") != std::wstring::npos) {
        SetStatus(L"D3D12 runtime detected. The current DXGI/D3D11 RIFE hook cannot insert frames into this renderer.");
        return;
    }
    const HWND target = selectedGame.handle;
    if (!IsWindow(target)) {
        SetStatus(L"Selected window is no longer valid. Press Refresh and select it again.");
        return;
    }

    wchar_t exePath[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, exePath, ARRAYSIZE(exePath))) {
        SetStatus(L"Could not locate FrameForge.exe.");
        return;
    }
    std::wstring appDir(exePath);
    const auto slash = appDir.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        SetStatus(L"Could not resolve the FrameForge application folder.");
        return;
    }
    appDir.resize(slash);
    const auto parentSlash = appDir.find_last_of(L"\\/");
    if (parentSlash == std::wstring::npos) {
        SetStatus(L"Could not resolve the complete package folder.");
        return;
    }
    const std::wstring hookDir = appDir.substr(0, parentSlash) + L"\\DXGI-Hook-Experimental";
    const std::wstring loader = hookDir + L"\\FrameForgeHookLoader.exe";
    const std::wstring dll = hookDir + L"\\FrameForgePresentHook.dll";
    if (GetFileAttributesW(loader.c_str()) == INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES) {
        SetStatus(L"Experimental hook package not found beside the FrameForge folder.");
        return;
    }

    std::wstring command = L"\"" + loader + L"\" install --window " +
        std::to_wstring(reinterpret_cast<std::uintptr_t>(target)) + L" \"" + dll + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(loader.c_str(), command.data(), nullptr, nullptr, FALSE,
        CREATE_NEW_CONSOLE, nullptr, hookDir.c_str(), &startup, &process)) {
        SetStatus(L"Could not start the in-game hook loader. Check Windows permissions.");
        return;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    SetStatus(L"Hook loader opened for the selected window. Confirm OFFLINE in its console.");
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE: {
        g_main = hwnd;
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
        make(L"STATIC", L"Window capture + RIFE AI interpolation  |  D3D11 hook + runtime detection", SS_LEFT,
             24, 52, 420, 22, 0);
        make(L"STATIC", L"GAME SOURCE  /  DETECTED WINDOWS", SS_LEFT, 24, 92, 420, 22, 0);
        g_list = make(L"LISTBOX", L"", LBS_NOTIFY | WS_VSCROLL | WS_BORDER,
                      24, 118, 432, 316, ID_WINDOWS);
        make(L"STATIC", L"RIFE QUALITY / PERFORMANCE", SS_LEFT, 24, 452, 420, 20, 0);
        g_quality = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL,
                         24, 478, 432, 120, ID_QUALITY);
        SendMessageW(g_quality, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Ultra Performance  |  1/4 linear resolution"));
        SendMessageW(g_quality, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Balanced  |  1/3 linear resolution"));
        SendMessageW(g_quality, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Quality  |  1/2 linear resolution"));
        SendMessageW(g_quality, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Auto  |  adapt quality to measured processing time"));
        SendMessageW(g_quality, CB_SETCURSEL, 0, 0);
        make(L"STATIC", L"Auto adjusts RIFE resolution using measured end-to-end processing time.", SS_LEFT,
             24, 516, 432, 28, 0);
        make(L"STATIC", L"CAPTURE POLLING", SS_LEFT, 24, 548, 420, 18, 0);
        g_captureRate = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL,
                             24, 568, 432, 100, ID_CAPTURE_RATE);
        SendMessageW(g_captureRate, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Low latency  |  8 ms polling"));
        SendMessageW(g_captureRate, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Balanced  |  16 ms polling"));
        SendMessageW(g_captureRate, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Low overhead  |  33 ms polling"));
        SendMessageW(g_captureRate, CB_SETCURSEL, 1, 0);
        make(L"BUTTON", L"Refresh", BS_PUSHBUTTON, 24, 610, 112, 34, ID_REFRESH);
        g_start = make(L"BUTTON", L"Start capture", BS_PUSHBUTTON, 148, 610, 132, 34, ID_START);
        g_stop = make(L"BUTTON", L"Stop", BS_PUSHBUTTON, 292, 610, 112, 34, ID_STOP);
        g_attachHook = make(L"BUTTON", L"Attach in-game RIFE", BS_PUSHBUTTON, 416, 610, 164, 34, ID_ATTACH_HOOK);
        g_status = make(L"STATIC", L"Starting...", SS_LEFT, 24, 690, 1036, 24, ID_STATUS);
        EnableWindow(g_stop, FALSE);
        RefreshWindows();
        if (!g_overlay.Initialize())
            SetStatus(L"Overlay initialization failed. Capture can still be used.");
        if (!RegisterHotKey(hwnd, ID_OVERLAY_HOTKEY, MOD_NOREPEAT, VK_F2))
            SetStatus(L"F2 hotkey could not be registered. Another application may be using it.");
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case ID_REFRESH:
            RefreshWindows();
            return 0;
        case ID_START:
            StartCapture();
            return 0;
        case ID_STOP:
            StopCapture();
            SetStatus(L"Capture stopped.");
            return 0;
        case ID_ATTACH_HOOK:
            AttachSelectedGame();
            return 0;
        case ID_QUALITY:
            if (HIWORD(wParam) == CBN_SELCHANGE) {
                ApplyRifeScaleSetting();
                if (g_running)
                    SetStatus(L"RIFE scale updated. The next inference uses the new resolution.");
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case ID_CAPTURE_RATE:
            if (HIWORD(wParam) == CBN_SELCHANGE && g_running) {
                SetTimer(g_main, TIMER_CAPTURE, SelectedCaptureInterval(), nullptr);
                SetStatus(L"Capture polling updated. This changes preview/AI submission cadence, not game FPS.");
            }
            return 0;
        }
        break;
    case WM_TIMER:
        if (wParam == TIMER_CAPTURE && g_running) {
            PollControllerHotkey();
            CaptureFrame next;
            if (g_capture.GetLatestFrame(next) && next.sequence != g_lastFrameSequence) {
                if (g_lastFrameSequence != 0 && next.sequence > g_lastFrameSequence)
                    g_framesInWindow += next.sequence - g_lastFrameSequence;
                else
                    ++g_framesInWindow;
                g_lastFrameSequence = next.sequence;
                g_frame = std::move(next);
                if (g_aiReady) g_interpolator.Submit(g_frame);
                InvalidateRect(hwnd, nullptr, FALSE);
            }

            CaptureFrame generated;
            float inferenceMs = 0.0f;
            if (g_aiReady && g_interpolator.GetLatestFrame(generated, inferenceMs)) {
                if (generated.sequence > g_lastGeneratedSequence) {
                    // FrameInterpolationEngine assigns a monotonically increasing
                    // sequence to every completed RIFE output. GetLatestFrame may
                    // skip several queued outputs between UI polls, so count the
                    // sequence delta rather than counting only the newest frame.
                    g_generatedFramesInWindow += generated.sequence - g_lastGeneratedSequence;
                    g_lastGeneratedSequence = generated.sequence;
                }
                g_generatedFrame = std::move(generated);
                g_inferenceMs = inferenceMs;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (g_aiReady)
                g_rifeMetrics = g_interpolator.GetMetrics();
            const auto now = std::chrono::steady_clock::now();
            const auto elapsed = std::chrono::duration<float>(now - g_fpsWindowStart).count();
            if (elapsed >= 1.0f) {
                g_captureFps = static_cast<float>(g_framesInWindow) / elapsed;
                g_generatedFps = static_cast<float>(g_generatedFramesInWindow) / elapsed;
                g_framesInWindow = 0;
                g_generatedFramesInWindow = 0;
                g_fpsWindowStart = now;
            }
            // Age is measured from completion of the CPU preview copy to this UI
            // tick. It is capture-to-UI latency, not game-to-display latency.
            if (g_frame.captureTimestampNs != 0) {
                const auto nowNs = static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now().time_since_epoch()).count());
                g_captureAgeMs = nowNs >= g_frame.captureTimestampNs
                    ? static_cast<float>(nowNs - g_frame.captureTimestampNs) / 1000000.0f
                    : 0.0f;
            }
            // Surface asynchronous model/runtime errors instead of leaving a silent 0 generated FPS.
            if (g_aiReady) {
                const std::wstring aiStatus = g_interpolator.GetStatus();
                if (aiStatus.rfind(L"Inference failed:", 0) == 0)
                    SetStatus(aiStatus);
            }
            // Generated FPS counts only newly completed RIFE outputs, never copied frames.
            g_overlay.Update(g_captureFps, g_generatedFps, g_captureAgeMs, g_aiReady);
            const std::wstring error = g_capture.GetError();
            if (!error.empty()) {
                StopCapture();
                SetStatus(error);
            }
            return 0;
        }
        break;
    case WM_HOTKEY:
        if (wParam == ID_OVERLAY_HOTKEY) {
            g_overlay.Toggle();
            return 0;
        }
        break;
    case WM_CTLCOLORSTATIC: {
        HDC controlDc = reinterpret_cast<HDC>(wParam);
        SetTextColor(controlDc, RGB(190, 201, 218));
        SetBkColor(controlDc, RGB(23, 27, 35));
        static HBRUSH staticBrush = CreateSolidBrush(RGB(23, 27, 35));
        return reinterpret_cast<LRESULT>(staticBrush);
    }
    case WM_CTLCOLORLISTBOX: {
        HDC controlDc = reinterpret_cast<HDC>(wParam);
        SetTextColor(controlDc, RGB(222, 230, 241));
        SetBkColor(controlDc, RGB(29, 34, 44));
        static HBRUSH listBrush = CreateSolidBrush(RGB(29, 34, 44));
        return reinterpret_cast<LRESULT>(listBrush);
    }
    case WM_CTLCOLORBTN: {
        HDC controlDc = reinterpret_cast<HDC>(wParam);
        SetTextColor(controlDc, RGB(225, 233, 244));
        SetBkColor(controlDc, RGB(40, 48, 61));
        static HBRUSH buttonBrush = CreateSolidBrush(RGB(40, 48, 61));
        return reinterpret_cast<LRESULT>(buttonBrush);
    }
    case WM_ERASEBKGND:
        // The entire client area is painted from an off-screen buffer in WM_PAINT.
        // Suppressing the separate erase prevents visible flashes between frames.
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT client{};
        GetClientRect(hwnd, &client);

        // Render the parent window into a memory bitmap, then present it in one
        // BitBlt. This avoids exposing partially redrawn preview frames.
        HDC backBuffer = CreateCompatibleDC(dc);
        HBITMAP backBitmap = CreateCompatibleBitmap(
            dc, client.right - client.left, client.bottom - client.top);
        HGDIOBJ oldBitmap = SelectObject(backBuffer, backBitmap);

        HBRUSH background = CreateSolidBrush(RGB(17, 20, 27));
        FillRect(backBuffer, &client, background);
        DeleteObject(background);
        DrawUiText(backBuffer, L"FRAMEFORGE", 24, 12, 30, RGB(239, 243, 250), FW_BOLD, 18);
        DrawUiText(backBuffer, L"GPU FRAME INTERPOLATION WORKSPACE", 190, 18, 22, RGB(119, 137, 160), FW_SEMIBOLD, 8);
        RECT line{ 24, 76, 1076, 77 };
        HBRUSH lineBrush = CreateSolidBrush(RGB(45, 53, 66));
        FillRect(backBuffer, &line, lineBrush); DeleteObject(lineBrush);
        RECT sourcePanel{ 14, 84, 470, 680 };
        RECT previewPanel{ 480, 84, 1076, 608 };
        DrawPanel(backBuffer, sourcePanel, RGB(23, 27, 35), RGB(43, 51, 64));
        DrawPanel(backBuffer, previewPanel, RGB(23, 27, 35), RGB(43, 51, 64));
        DrawUiText(backBuffer, L"GAME SOURCE", 28, 91, 20, RGB(174, 188, 208), FW_SEMIBOLD, 9);
        DrawUiText(backBuffer, L"PROCESSING PROFILE", 28, 450, 20, RGB(174, 188, 208), FW_SEMIBOLD, 9);
        DrawUiText(backBuffer, L"LIVE PREVIEW", 500, 91, 20, RGB(174, 188, 208), FW_SEMIBOLD, 9);
        PaintPreview(backBuffer);
        const std::wstring captureValue = g_running ? std::to_wstring(static_cast<int>(g_captureFps + 0.5f)) : L"--";
        const std::wstring generatedValue = (g_running && g_aiReady) ? std::to_wstring(static_cast<int>(g_generatedFps + 0.5f)) : L"--";
        const std::wstring ageValue = g_running ? std::to_wstring(static_cast<int>(g_captureAgeMs + 0.5f)) : L"--";
        const std::wstring inferenceValue = (g_running && g_aiReady) ? std::to_wstring(static_cast<int>(g_inferenceMs + 0.5f)) : L"--";
        DrawMetric(backBuffer, 492, L"DESKTOP FPS*", captureValue, L"FPS", RGB(103, 190, 255));
        DrawMetric(backBuffer, 636, L"RIFE OUTPUT", generatedValue, L"FPS", RGB(104, 220, 166));
        DrawMetric(backBuffer, 780, L"CAPTURE AGE", ageValue, L"ms", RGB(237, 190, 105));
        DrawMetric(backBuffer, 924, L"INFERENCE", inferenceValue, L"ms", RGB(192, 160, 255));
        DrawUiText(backBuffer, g_running ? L"CAPTURE ACTIVE  |  *Desktop updates, not game FPS" : L"CAPTURE STOPPED",
            28, 650, 18, g_running ? RGB(104, 220, 166) : RGB(145, 157, 176), FW_SEMIBOLD, 8);

        BitBlt(dc, client.left, client.top,
            client.right - client.left, client.bottom - client.top,
            backBuffer, 0, 0, SRCCOPY);

        SelectObject(backBuffer, oldBitmap);
        DeleteObject(backBitmap);
        DeleteDC(backBuffer);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        UnregisterHotKey(hwnd, ID_OVERLAY_HOTKEY);
        StopCapture();
        g_overlay.Shutdown();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}
HICON CreateFrameForgeIcon() {
    constexpr int size = 64;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP color = CreateCompatibleBitmap(screen, size, size);
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    HGDIOBJ old = SelectObject(memory, color);
    RECT bounds{0, 0, size, size};
    HBRUSH bg = CreateSolidBrush(RGB(15, 22, 35));
    FillRect(memory, &bounds, bg);
    DeleteObject(bg);
    HPEN border = CreatePen(PS_SOLID, 2, RGB(58, 191, 255));
    HGDIOBJ oldPen = SelectObject(memory, border);
    HBRUSH dark = CreateSolidBrush(RGB(20, 38, 57));
    HGDIOBJ oldBrush = SelectObject(memory, dark);
    RoundRect(memory, 5, 5, 59, 59, 13, 13);
    SelectObject(memory, oldBrush); DeleteObject(dark);
    HPEN pulse = CreatePen(PS_SOLID, 5, RGB(70, 220, 190));
    SelectObject(memory, pulse);
    MoveToEx(memory, 13, 36, nullptr);
    LineTo(memory, 23, 36); LineTo(memory, 30, 20);
    LineTo(memory, 39, 45); LineTo(memory, 46, 29);
    LineTo(memory, 53, 29);
    SelectObject(memory, oldPen); DeleteObject(border); DeleteObject(pulse);
    SelectObject(memory, old);
    HDC maskDc = CreateCompatibleDC(screen);
    HGDIOBJ oldMask = SelectObject(maskDc, mask);
    PatBlt(maskDc, 0, 0, size, size, BLACKNESS);
    SelectObject(maskDc, oldMask);
    DeleteDC(maskDc);
    ICONINFO info{};
    info.fIcon = TRUE; info.hbmColor = color; info.hbmMask = mask;
    HICON icon = CreateIconIndirect(&info);
    DeleteObject(color); DeleteObject(mask);
    DeleteDC(memory); ReleaseDC(nullptr, screen);
    return icon;
}

}
 
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    // Keep window/client coordinates and DXGI desktop coordinates in the same
    // physical-pixel space on mixed-DPI multi-monitor desktops.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    InstallCrashLogging();
    const wchar_t CLASS_NAME[] = L"FrameForgeMainWindow";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = CreateFrameForgeIcon();
    wc.hIconSm = wc.hIcon;
    wc.hbrBackground = CreateSolidBrush(RGB(17, 20, 27));
    wc.lpszClassName = CLASS_NAME;

    if (!RegisterClassExW(&wc)) return 1;

    HWND hwnd = CreateWindowExW(0, CLASS_NAME, L"FrameForge | GPU Frame Interpolation",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 1100, 790, nullptr, nullptr, instance, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, showCommand);
    UpdateWindow(hwnd);

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    WriteLog("FrameForge exited normally.");
    if (wc.hIcon) DestroyIcon(wc.hIcon);
    if (wc.hbrBackground) DeleteObject(wc.hbrBackground);
    return static_cast<int>(message.wParam);
}
