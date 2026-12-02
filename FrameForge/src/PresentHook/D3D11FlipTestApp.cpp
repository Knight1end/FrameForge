#include <windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>

#include <cstdint>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

namespace {
constexpr UINT kWidth = 1280;
constexpr UINT kHeight = 720;
constexpr wchar_t kWindowClass[] = L"FrameForgeD3D11FlipTestWindow";

LRESULT CALLBACK TestWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void FillMovingPattern(std::vector<std::uint8_t>& pixels, std::uint64_t frame) {
    const int phase = static_cast<int>((frame * 5) % kWidth);
    for (UINT y = 0; y < kHeight; ++y) {
        for (UINT x = 0; x < kWidth; ++x) {
            const bool stripe = (((x + phase) / 80) & 1) != 0;
            const int dx = static_cast<int>(x) - phase;
            const int dy = static_cast<int>(y) - static_cast<int>(kHeight / 2);
            const bool marker = dx * dx + dy * dy < 58 * 58;
            const std::size_t offset = (static_cast<std::size_t>(y) * kWidth + x) * 4;
            pixels[offset + 0] = marker ? 32 : static_cast<std::uint8_t>(stripe ? 220 : 35);
            pixels[offset + 1] = marker ? 235 : static_cast<std::uint8_t>((y / 3) & 0xff);
            pixels[offset + 2] = marker ? 245 : static_cast<std::uint8_t>(stripe ? 45 : 180);
            pixels[offset + 3] = 255;
        }
    }
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.hInstance = instance;
    windowClass.lpfnWndProc = TestWindowProc;
    windowClass.lpszClassName = kWindowClass;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassExW(&windowClass)) return 1;

    RECT bounds{0, 0, static_cast<LONG>(kWidth), static_cast<LONG>(kHeight)};
    AdjustWindowRect(&bounds, WS_OVERLAPPEDWINDOW, FALSE);
    HWND window = CreateWindowExW(0, kWindowClass,
        L"FrameForge D3D11 Flip Test (offline single-player test)",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
        bounds.right - bounds.left, bounds.bottom - bounds.top,
        nullptr, nullptr, instance, nullptr);
    if (!window) {
        UnregisterClassW(kWindowClass, instance);
        return 1;
    }

    DXGI_SWAP_CHAIN_DESC swapDesc{};
    swapDesc.BufferDesc.Width = kWidth;
    swapDesc.BufferDesc.Height = kHeight;
    swapDesc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    swapDesc.BufferDesc.RefreshRate.Numerator = 60;
    swapDesc.BufferDesc.RefreshRate.Denominator = 1;
    swapDesc.SampleDesc.Count = 1;
    swapDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapDesc.BufferCount = 2;
    swapDesc.OutputWindow = window;
    swapDesc.Windowed = TRUE;
    swapDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    const D3D_FEATURE_LEVEL requested[] = {
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0
    };
    D3D_FEATURE_LEVEL obtained{};
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swapChain = nullptr;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE,
        nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, requested,
        ARRAYSIZE(requested), D3D11_SDK_VERSION, &swapDesc,
        &swapChain, &device, &obtained, &context);
    if (hr == E_INVALIDARG) {
        // Older runtimes may not accept the 11.1 feature-level enum.
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE,
            nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, requested + 1,
            ARRAYSIZE(requested) - 1, D3D11_SDK_VERSION, &swapDesc,
            &swapChain, &device, &obtained, &context);
    }
    if (FAILED(hr) || !swapChain || !device || !context) {
        wchar_t message[160]{};
        swprintf_s(message, L"Could not create the D3D11 flip-model test swapchain (HRESULT 0x%08X).",
            static_cast<unsigned>(hr));
        MessageBoxW(window, message, L"FrameForge test app", MB_OK | MB_ICONERROR);
        if (swapChain) swapChain->Release();
        if (context) context->Release();
        if (device) device->Release();
        DestroyWindow(window);
        UnregisterClassW(kWindowClass, instance);
        return 2;
    }

    IDXGISwapChain3* swapChain3 = nullptr;
    if (FAILED(swapChain->QueryInterface(__uuidof(IDXGISwapChain3),
        reinterpret_cast<void**>(&swapChain3))) || !swapChain3) {
        MessageBoxW(window, L"IDXGISwapChain3 is required for this flip-model test.",
            L"FrameForge test app", MB_OK | MB_ICONERROR);
        swapChain->Release();
        context->Release();
        device->Release();
        DestroyWindow(window);
        UnregisterClassW(kWindowClass, instance);
        return 3;
    }

    ShowWindow(window, showCommand);
    UpdateWindow(window);
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(kWidth) * kHeight * 4);
    MSG message{};
    std::uint64_t frame = 0;
    bool running = true;
    while (running) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) {
                running = false;
                break;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (!running) break;

        FillMovingPattern(pixels, frame++);
        const UINT index = swapChain3->GetCurrentBackBufferIndex();
        ID3D11Texture2D* backBuffer = nullptr;
        hr = swapChain->GetBuffer(index, __uuidof(ID3D11Texture2D),
            reinterpret_cast<void**>(&backBuffer));
        if (FAILED(hr) || !backBuffer) break;
        context->UpdateSubresource(backBuffer, 0, nullptr, pixels.data(), kWidth * 4, 0);
        backBuffer->Release();
        hr = swapChain->Present(1, 0);
        if (FAILED(hr)) break;
    }

    swapChain3->Release();
    swapChain->Release();
    context->Release();
    device->Release();
    if (IsWindow(window)) DestroyWindow(window);
    UnregisterClassW(kWindowClass, instance);
    return 0;
}
