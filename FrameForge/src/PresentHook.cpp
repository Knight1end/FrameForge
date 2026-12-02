#include "PresentHook.h"

#include <atomic>
#include <cstddef>
#include <cstring>
#include <mutex>

namespace {
constexpr std::size_t kSwapChainVtableEntries = 18;
constexpr std::size_t kPresentVtableIndex = 8;

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);

std::mutex g_hookMutex;
std::atomic<unsigned long long> g_presentCount{ 0 };
IDXGISwapChain* g_swapChain = nullptr;
void** g_originalVtable = nullptr;
void** g_shadowVtable = nullptr;
PresentFn g_originalPresent = nullptr;
bool g_installed = false;

HRESULT STDMETHODCALLTYPE ObservedPresent(IDXGISwapChain* swapChain,
    UINT syncInterval, UINT flags) {
    g_presentCount.fetch_add(1, std::memory_order_relaxed);
    const PresentFn original = g_originalPresent;
    if (!original) return DXGI_ERROR_INVALID_CALL;
    return original(swapChain, syncInterval, flags);
}
}

extern "C" BOOL WINAPI FrameForgeInstallPresentHook(IDXGISwapChain* swapChain) {
    if (!swapChain) return FALSE;

    std::lock_guard<std::mutex> lock(g_hookMutex);
    if (g_installed) return g_swapChain == swapChain ? TRUE : FALSE;

    auto** objectVtable = reinterpret_cast<void***>(swapChain);
    void** originalVtable = *objectVtable;
    if (!originalVtable) return FALSE;

    auto* shadowVtable = static_cast<void**>(
        VirtualAlloc(nullptr, sizeof(void*) * kSwapChainVtableEntries,
            MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!shadowVtable) return FALSE;

    std::memcpy(shadowVtable, originalVtable,
        sizeof(void*) * kSwapChainVtableEntries);

    auto originalPresent = reinterpret_cast<PresentFn>(
        originalVtable[kPresentVtableIndex]);
    if (!originalPresent) {
        VirtualFree(shadowVtable, 0, MEM_RELEASE);
        return FALSE;
    }

    shadowVtable[kPresentVtableIndex] =
        reinterpret_cast<void*>(&ObservedPresent);

    DWORD oldProtection = 0;
    if (!VirtualProtect(objectVtable, sizeof(void*), PAGE_READWRITE,
        &oldProtection)) {
        VirtualFree(shadowVtable, 0, MEM_RELEASE);
        return FALSE;
    }

    *objectVtable = shadowVtable;
    DWORD ignored = 0;
    VirtualProtect(objectVtable, sizeof(void*), oldProtection, &ignored);

    swapChain->AddRef();
    g_swapChain = swapChain;
    g_originalVtable = originalVtable;
    g_shadowVtable = shadowVtable;
    g_originalPresent = originalPresent;
    g_presentCount.store(0, std::memory_order_relaxed);
    g_installed = true;
    return TRUE;
}

extern "C" BOOL WINAPI FrameForgeUninstallPresentHook() {
    std::lock_guard<std::mutex> lock(g_hookMutex);
    if (!g_installed || !g_swapChain) return TRUE;

    // The host must quiesce its render thread before calling this function.
    // That guarantees no thread is still executing ObservedPresent.
    auto** objectVtable = reinterpret_cast<void***>(g_swapChain);
    if (*objectVtable == g_shadowVtable) {
        DWORD oldProtection = 0;
        if (!VirtualProtect(objectVtable, sizeof(void*), PAGE_READWRITE,
            &oldProtection)) {
            return FALSE;
        }
        *objectVtable = g_originalVtable;
        DWORD ignored = 0;
        VirtualProtect(objectVtable, sizeof(void*), oldProtection, &ignored);
    }

    VirtualFree(g_shadowVtable, 0, MEM_RELEASE);
    g_shadowVtable = nullptr;
    g_originalVtable = nullptr;
    g_installed = false;

    IDXGISwapChain* heldSwapChain = g_swapChain;
    g_swapChain = nullptr;
    heldSwapChain->Release();
    return TRUE;
}

extern "C" unsigned long long WINAPI FrameForgeGetPresentCount() {
    return g_presentCount.load(std::memory_order_relaxed);
}
