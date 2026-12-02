#pragma once
#include <windows.h>
#include <array>
#include <cstddef>
#include <chrono>

class PerformanceOverlay {
public:
    bool Initialize();
    void SetTarget(HWND target);
    void Toggle();
    void Update(float captureFps, float generatedFps, float captureAgeMs, bool aiReady);
    void Shutdown();
    bool IsEnabled() const { return enabled_; }

private:
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    void Paint(HDC dc);
    void RefreshVisibility();

    HWND hwnd_ = nullptr;
    HWND target_ = nullptr;
    bool enabled_ = true;
    float captureFps_ = 0.0f;
    float generatedFps_ = 0.0f;
    float captureAgeMs_ = 0.0f;
    bool aiReady_ = false;
    std::array<float, 60> captureHistory_{};
    std::array<float, 60> generatedHistory_{};
    std::size_t historyIndex_ = 0;
    std::chrono::steady_clock::time_point lastHistorySample_{};
};
