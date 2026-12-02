#pragma once
#include <windows.h>

#ifdef FRAMEFORGE_PRESENT_HOOK_EXPORTS
#define FRAMEFORGE_HOOK_API extern "C" __declspec(dllexport)
#else
#define FRAMEFORGE_HOOK_API extern "C" __declspec(dllimport)
#endif

// Install a transparent Present telemetry hook for one explicitly selected HWND.
// This prototype measures actual IDXGISwapChain::Present calls in the target process.
// It does not patch game code, bypass anti-cheat, or insert generated frames.
FRAMEFORGE_HOOK_API BOOL WINAPI FrameForgeInstallPresentHook(HWND targetWindow);
FRAMEFORGE_HOOK_API void WINAPI FrameForgeUninstallPresentHook();
