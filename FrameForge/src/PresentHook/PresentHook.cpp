#define FRAMEFORGE_PRESENT_HOOK_EXPORTS
#include "FrameForgePresentHook.h"

#include <d3d11.h>
#include <dxgi.h>
#include <atomic>
#include <chrono>
#include <cwchar>
#include <cstdint>
#include <string>
#include <windows.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

namespace {
using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);

HMODULE g_module = nullptr;
PresentFn g_originalPresent = nullptr;
void** g_presentSlot = nullptr;
HWND g_targetWindow = nullptr;
std::atomic<bool> g_installed{false};
std::atomic<std::uint64_t> g_presentCount{0};
std::chrono::steady_clock::time_point g_windowStart{};

void WritePresentRate(std::uint64_t count, double seconds) {
    wchar_t tempPath[MAX_PATH]{};
    const DWORD length = GetTempPathW(MAX_PATH, tempPath);
    if (!length || length >= MAX_PATH) return;

    wchar_t filePath[MAX_PATH]{};
    swprintf_s(filePath, L"%sFrameForge-Present-%lu.log", tempPath, GetCurrentProcessId());

    HANDLE file = CreateFileW(filePath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;

    wchar_t line[256]{};
    const double fps = seconds > 0.0 ? static_cast<double>(count) / seconds : 0.0;
    const int chars = swprintf_s(line, L"Present calls: %llu | window: %.3f s | rate: %.2f Present/s\r\n",
        static_cast<unsigned long long>(count), seconds, fps);
    if (chars > 0) {
        DWORD written = 0;
        WriteFile(file, line, static_cast<DWORD>(chars * sizeof(wchar_t)), &written, nullptr);
    }
    CloseHandle(file);
}

HRESULT STDMETHODCALLTYPE HookPresent(IDXGISwapChain* swapChain, UINT syncInterval, UINT flags) {
    if (!g_originalPresent) return DXGI_ERROR_INVALID_CALL;

    if (g_installed.load(std::memory_order_relaxed) && !(flags & DXGI_PRESENT_TEST)) {
        DXGI_SWAP_CHAIN_DESC desc{};
        if (SUCCEEDED(swapChain->GetDesc(&desc)) && desc.OutputWindow == g_targetWindow) {
            g_presentCount.fetch_add(1, std::memory_order_relaxed);
            const auto now = std::chrono::steady_clock::now();
            const double seconds = std::chrono::duration<double>(now - g_windowStart).count();
            if (seconds >= 1.0) {
                const auto count = g_presentCount.exchange(0, std::memory_order_relaxed);
                WritePresentRate(count, seconds);
                g_windowStart = now;
            }
        }
    }

    return g_originalPresent(swapChain, syncInterval, flags);
}

LRESULT CALLBACK DummyWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool FindPresentSlot(void*** slot) {
    const wchar_t className[] = L"FrameForgePresentHookDummyWindow";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DummyWindowProc;
    wc.hInstance = g_module;
    wc.lpszClassName = className;
    RegisterClassExW(&wc);

    HWND window = CreateWindowExW(0, className, L"", WS_OVERLAPPED,
        0, 0, 16, 16, nullptr, nullptr, g_module, nullptr);
    if (!window) {
        UnregisterClassW(className, g_module);
        return false;
    }

    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferDesc.Width = 16;
    desc.BufferDesc.Height = 16;
    desc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.OutputWindow = window;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL featureLevel{};
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swapChain = nullptr;
    const HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE,
        nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, ARRAYSIZE(levels),
        D3D11_SDK_VERSION, &desc, &swapChain, &device, &featureLevel, &context);

    bool ok = false;
    if (SUCCEEDED(hr) && swapChain) {
        auto** vtable = *reinterpret_cast<void***>(swapChain);
        *slot = &vtable[8]; // IDXGISwapChain::Present
        ok = true;
    }

    if (swapChain) swapChain->Release();
    if (context) context->Release();
    if (device) device->Release();
    DestroyWindow(window);
    UnregisterClassW(className, g_module);
    return ok;
}
}

BOOL WINAPI FrameForgeInstallPresentHook(HWND targetWindow) {
    if (!IsWindow(targetWindow)) return FALSE;
    if (g_installed.load()) return g_targetWindow == targetWindow;

    void** slot = nullptr;
    if (!FindPresentSlot(&slot) || !slot) return FALSE;

    DWORD oldProtect = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect))
        return FALSE;

    g_presentSlot = slot;
    g_originalPresent = reinterpret_cast<PresentFn>(
        InterlockedExchangePointer(reinterpret_cast<void* volatile*>(slot),
            reinterpret_cast<void*>(&HookPresent)));

    DWORD ignored = 0;
    VirtualProtect(slot, sizeof(void*), oldProtect, &ignored);
    if (!g_originalPresent) {
        g_presentSlot = nullptr;
        return FALSE;
    }

    g_targetWindow = targetWindow;
    g_presentCount.store(0);
    g_windowStart = std::chrono::steady_clock::now();
    g_installed.store(true);
    OutputDebugStringW(L"FrameForge: DXGI Present telemetry hook installed. No frame insertion is enabled.\n");
    return TRUE;
}

void WINAPI FrameForgeUninstallPresentHook() {
    if (!g_installed.exchange(false)) return;

    if (g_presentSlot && g_originalPresent) {
        DWORD oldProtect = 0;
        if (VirtualProtect(g_presentSlot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect)) {
            InterlockedExchangePointer(reinterpret_cast<void* volatile*>(g_presentSlot),
                reinterpret_cast<void*>(g_originalPresent));
            DWORD ignored = 0;
            VirtualProtect(g_presentSlot, sizeof(void*), oldProtect, &ignored);
        }
    }

    g_presentSlot = nullptr;
    g_originalPresent = nullptr;
    g_targetWindow = nullptr;
    OutputDebugStringW(L"FrameForge: DXGI Present telemetry hook removed.\n");
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}
