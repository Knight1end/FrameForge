# FrameForge experimental DXGI/RIFE hook

**Offline single-player test applications only. Experimental. No anti-cheat bypass.**

This package contains:
- `FrameForgePresentHook.dll`: D3D11 DXGI Present hook with ordered RIFE midpoint insertion enabled by default.
- `FrameForgeHookLoader.exe`: explicit process/window selector and install/uninstall helper.
- `models/rife49.onnx`: Practical-RIFE 4.9 ONNX model and its MIT licence notice.
- ONNX Runtime DLLs and applicable third-party notices.

## Requirements

- Windows 10/11 x64.
- A 64-bit D3D11 application using a windowed `DXGI_SWAP_EFFECT_DISCARD` swapchain, BGRA8 backbuffer, single-sample rendering, and dimensions up to 2560x1440.
- NVIDIA GPU/driver compatible with the CUDA 13 ONNX Runtime package.
- CUDA 13.x and cuDNN 9.x runtime DLLs installed and discoverable by the target process. The CUDA/cuDNN runtimes are not bundled in this package.
- Run the loader at the same privilege level as the target application.

Flip-model swapchains, D3D12, Vulkan, OpenGL, HDR, exclusive fullscreen, and Present1 are pass-through only. Many modern games use unsupported presentation paths. The loader's process-name guard is only a precaution, not proof that a process has no anti-cheat. Do not attach to multiplayer, protected, or anti-cheat-enabled software.

## Install

1. Start an offline single-player test application.
2. Find its PID in Task Manager.
3. Open an elevated or non-elevated Command Prompt at this extracted package folder, matching the target application's privilege level.
4. Run:

```cmd
FrameForgeHookLoader.exe install <PID> "%CD%\FrameForgePresentHook.dll"
```

5. Confirm the selected window and type `OFFLINE`.

The loader reports whether the hook installation succeeded. RIFE initialization errors and frame-generation counters are written to:

```text
%TEMP%\FrameForge-Present-<PID>.log
```

The log distinguishes game Present rate from successfully inserted RIFE midpoint count/rate and reports the most recent capture/readback, wait, and inference durations. These are diagnostic timings, not end-to-end display latency.

## Ordered in-game insertion

Ordered asynchronous insertion is enabled by default; no environment variable is required. The hook uses a three-slot D3D11 staging ring, polls completed copies with `D3D11_MAP_FLAG_DO_NOT_WAIT`, and submits completed frames to the RIFE worker without waiting for readback or inference on the game's Present call. It holds captured source frames and emits `A, midpoint(A,B), B` in sequence when the exact midpoint is ready. If inference falls behind by more than six captured frames, it releases old source frames without interpolation to bound queue latency; stale midpoints are discarded. If a readback cannot be queued, the current game frame is presented untouched and delayed work is flushed to avoid freezing or presenting older frames after newer ones.

To opt into the older synchronous bounded-wait path instead, set this variable in the target process before loading the hook:

```cmd
set FRAMEFORGE_ASYNC_CAPTURE=0
```

The synchronous path waits up to the configured render-thread budget and may stall the game. A delayed presentation scheduler holds source frames and emits `A, midpoint(A,B), B` in sequence when the matching midpoint is ready. If inference falls behind by more than six captured frames, it releases old source frames without interpolation to bound queue latency; stale midpoints are discarded. The log reports completed asynchronous readbacks and ring drops. Ordered insertion is experimental and adds presentation latency by design; test offline only.

## Remove

While the target process is still running:

```cmd
FrameForgeHookLoader.exe uninstall <PID> "%CD%\FrameForgePresentHook.dll"
```

The hook is disabled and the Present slot is restored where possible. The DLL remains loaded until the target process exits.

## Important performance limitation

The synchronous insertion prototype copies the game's backbuffer to CPU memory, converts frames to CPU float tensors, runs ONNX Runtime CUDA inference, converts the result back to CPU BGRA, and uploads it to the backbuffer. This readback/upload path can stall the render thread and is not a low-latency production design. The optional async mode removes the blocking CPU Map from capture and includes an ordered delayed-presentation scheduler. It still uses CPU BGRA tensors and CPU reconstruction, so GPU-resident preprocessing/inference and a lower-latency output path remain future work. The render-thread wait defaults to 6 ms and can be changed with `FRAMEFORGE_RIFE_WAIT_MS` (0-12 ms). Larger values are clamped to 12 ms to avoid multi-frame stalls. If RIFE cannot finish for the exact source-frame pair within the wait, that midpoint is dropped.

This package and its CI build establish compilation and packaging, not proof of compatibility with a particular game or proof of real-time performance on a particular GPU. Validate only with an offline test application and inspect the log. Do not interpret game FPS plus inserted frames as a guaranteed smooth or latency-free experience.
