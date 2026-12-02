#pragma once

#include <windows.h>
#include <dxgi.h>

#ifdef FRAMEFORGE_PRESENT_HOOK_EXPORTS
#define FRAMEFORGE_PRESENT_API __declspec(dllexport)
#else
#define FRAMEFORGE_PRESENT_API __declspec(dllimport)
#endif

// Experimental, in-process DXGI hook API. The caller must own the process
// containing the swap chain and must stop Present calls before uninstalling.
extern "C" {
FRAMEFORGE_PRESENT_API BOOL WINAPI FrameForgeInstallPresentHook(IDXGISwapChain* swapChain);
FRAMEFORGE_PRESENT_API BOOL WINAPI FrameForgeUninstallPresentHook();
FRAMEFORGE_PRESENT_API unsigned long long WINAPI FrameForgeGetPresentCount();
}
