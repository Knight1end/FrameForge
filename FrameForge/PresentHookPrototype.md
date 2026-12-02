# FrameForge DXGI Present hook prototype

**Experimental / telemetry-only / offline single-player testing.**

This branch adds a separate in-process DXGI hook DLL. Its first milestone is to measure the selected application's actual `IDXGISwapChain::Present` calls, rather than Windows Desktop Duplication updates.

## Current scope

- Hooks the DXGI 1.0 `IDXGISwapChain::Present` vtable slot in the process that loads the DLL.
- Counts Present calls for one explicitly selected top-level window.
- Writes a once-per-second rate to `%TEMP%\FrameForge-Present-<PID>.log`.
- Leaves the original Present call, sync interval, and flags unchanged.
- Does not hook protected processes, bypass anti-cheat, or hide its presence.
- Does **not** insert RIFE frames yet. This telemetry milestone is needed to validate the hook and establish the real present cadence before attempting frame pacing.

## Build

Configure and build the normal FrameForge project. When the prototype target is enabled, CMake also produces `FrameForgePresentHook.dll`.

The DLL exports:
- `FrameForgeInstallPresentHook(HWND targetWindow)`
- `FrameForgeUninstallPresentHook()`

The companion `FrameForgeHookLoader.exe` performs an explicit remote `LoadLibrary` into the selected process, then calls the exported install function. It lists visible windows for the PID and requires the operator to type `OFFLINE` before installing. It also refuses several common anti-cheat process-name patterns. This is deliberately visible and non-stealthy; do not use it with anti-cheat-protected or multiplayer games.

Example from the build output directory (replace PID and paths):
```cmd
FrameForgeHookLoader.exe install 1234 "C:\\full\\path\\FrameForgePresentHook.dll"
```

The once-per-second log appears at `%TEMP%\\FrameForge-Present-1234.log`. To remove the hook while the target is still running:
```cmd
FrameForgeHookLoader.exe uninstall 1234 "C:\\full\\path\\FrameForgePresentHook.dll"
```

The existing `fix/cuda-cudnn-preload` branch is not changed.

## Known limitations

- The hook currently targets the classic `IDXGISwapChain::Present` entry point. It does not yet instrument `Present1` or D3D12 command queues.
- It measures calls, not successful displayed frames; `DXGI_PRESENT_TEST` calls are excluded.
- This is a first-pass prototype and has not been built or validated on the user's Windows machine.
- Actual generated-frame insertion is a separate milestone. It needs a tested backbuffer-preservation path, swap-effect-aware buffer indexing, resize/device-loss handling, and bounded frame pacing. It must not be enabled until those are verified.
