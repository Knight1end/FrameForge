#pragma once
#include <windows.h>

#ifdef FRAMEFORGE_PRESENT_HOOK_EXPORTS
#define FRAMEFORGE_HOOK_API extern "C" __declspec(dllexport)
#else
#define FRAMEFORGE_HOOK_API extern "C" __declspec(dllimport)
#endif

// Install the experimental Present/RIFE path for one explicitly selected HWND.
// RIFE insertion is limited to compatible D3D11 DISCARD swapchains; other paths
// pass through unchanged. This does not bypass anti-cheat or target protected games.
FRAMEFORGE_HOOK_API BOOL WINAPI FrameForgeInstallPresentHook(HWND targetWindow);
FRAMEFORGE_HOOK_API void WINAPI FrameForgeUninstallPresentHook();
