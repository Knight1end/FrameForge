#include "PresentHook.h"

#include <d3d11.h>
#include <cstdio>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

namespace {
LRESULT CALLBACK TestWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
}

int main() {
    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = TestWindowProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = L"FrameForgePresentHookTestWindow";
    if (!RegisterClassExW(&windowClass)) {
        std::printf("FAIL: RegisterClassExW (%lu)\n", GetLastError());
        return 1;
    }

    HWND window = CreateWindowExW(0, windowClass.lpszClassName,
        L"FrameForge DXGI Present Hook Test", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 640, 400, nullptr, nullptr, instance, nullptr);
    if (!window) {
        std::printf("FAIL: CreateWindowExW (%lu)\n", GetLastError());
        UnregisterClassW(windowClass.lpszClassName, instance);
        return 1;
    }
    ShowWindow(window, SW_SHOW);

    DXGI_SWAP_CHAIN_DESC swapDesc{};
    swapDesc.BufferDesc.Width = 640;
    swapDesc.BufferDesc.Height = 400;
    swapDesc.BufferDesc.RefreshRate.Numerator = 60;
    swapDesc.BufferDesc.RefreshRate.Denominator = 1;
    swapDesc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swapDesc.SampleDesc.Count = 1;
    swapDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapDesc.BufferCount = 2;
    swapDesc.OutputWindow = window;
    swapDesc.Windowed = TRUE;
    swapDesc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0
    };
    D3D_FEATURE_LEVEL selectedLevel{};
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swapChain = nullptr;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE,
        nullptr, 0, levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, &swapDesc,
        &swapChain, &device, &selectedLevel, &context);
    if (FAILED(hr)) {
        // CI runners may not expose a physical GPU; retry with Microsoft's WARP
        // software rasterizer so the COM/Present interception test stays portable.
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP,
            nullptr, 0, levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, &swapDesc,
            &swapChain, &device, &selectedLevel, &context);
    }
    if (FAILED(hr)) {
        std::printf("FAIL: D3D11CreateDeviceAndSwapChain (0x%08lX)\n",
            static_cast<unsigned long>(hr));
        DestroyWindow(window);
        UnregisterClassW(windowClass.lpszClassName, instance);
        return 1;
    }

    ID3D11Texture2D* backBuffer = nullptr;
    ID3D11RenderTargetView* targetView = nullptr;
    hr = swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D),
        reinterpret_cast<void**>(&backBuffer));
    if (SUCCEEDED(hr))
        hr = device->CreateRenderTargetView(backBuffer, nullptr, &targetView);
    if (backBuffer) backBuffer->Release();
    if (FAILED(hr)) {
        std::printf("FAIL: creating back-buffer render target (0x%08lX)\n",
            static_cast<unsigned long>(hr));
        swapChain->Release(); context->Release(); device->Release();
        DestroyWindow(window);
        UnregisterClassW(windowClass.lpszClassName, instance);
        return 1;
    }

    if (!FrameForgeInstallPresentHook(swapChain)) {
        std::printf("FAIL: installing the in-process Present observer\n");
        targetView->Release(); swapChain->Release();
        context->Release(); device->Release();
        DestroyWindow(window);
        UnregisterClassW(windowClass.lpszClassName, instance);
        return 1;
    }

    constexpr unsigned long long kExpectedPresents = 120;
    for (unsigned long long frame = 0; frame < kExpectedPresents; ++frame) {
        const float shade = static_cast<float>(frame % 120) / 120.0f;
        const float color[] = { shade, 0.15f, 1.0f - shade, 1.0f };
        context->OMSetRenderTargets(1, &targetView, nullptr);
        context->ClearRenderTargetView(targetView, color);
        hr = swapChain->Present(0, 0);
        if (FAILED(hr)) {
            std::printf("FAIL: Present returned 0x%08lX\n",
                static_cast<unsigned long>(hr));
            break;
        }
        Sleep(8);
    }

    const unsigned long long observed = FrameForgeGetPresentCount();
    const BOOL uninstalled = FrameForgeUninstallPresentHook();
    std::printf("Present calls observed: %llu (expected %llu)\n",
        observed, kExpectedPresents);
    std::printf("Hook uninstall: %s\n", uninstalled ? "OK" : "FAILED");

    targetView->Release();
    swapChain->Release();
    context->Release();
    device->Release();
    DestroyWindow(window);
    UnregisterClassW(windowClass.lpszClassName, instance);

    if (!uninstalled || observed != kExpectedPresents) {
        std::printf("RESULT: FAIL\n");
        return 1;
    }
    std::printf("RESULT: PASS - in-process DXGI Present interception verified.\n");
    std::printf("Note: this test observes Present; it does not inject generated frames.\n");
    return 0;
}
