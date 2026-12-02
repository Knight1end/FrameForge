# FrameForge experimental DXGI/RIFE hook

**Offline single-player test applications only. Experimental. No anti-cheat bypass.**

## Package contents

- `FrameForgePresentHook.dll`: D3D11 DXGI Present hook with ordered RIFE midpoint insertion.
- `FrameForgeHookLoader.exe`: explicit process/window selector and install/uninstall helper.
- `FrameForgeD3D11TestApp.exe`: included moving-pattern test app using a D3D11 FLIP_DISCARD swapchain.
- `models/rife49.onnx`: Practical-RIFE 4.9 ONNX model and its MIT licence notice.
- ONNX Runtime DLLs and applicable third-party notices.

## Requirements and compatibility

- Windows 10/11 x64.
- Windowed D3D11 with BGRA8, single-sample rendering, and dimensions up to 2560x1440.
- Supported swap effects: `DXGI_SWAP_EFFECT_DISCARD`, `DXGI_SWAP_EFFECT_FLIP_DISCARD`, and `DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL`.
- Flip-model swapchains must expose `IDXGISwapChain3`; FrameForge resolves the current backbuffer index for each capture and write.
- NVIDIA GPU/driver compatible with the CUDA 13 ONNX Runtime package.
- CUDA 13.x and cuDNN 9.x runtime DLLs must be installed and discoverable by the target process. They are not bundled in this package.
- Run the loader at the same privilege level as the target application.

D3D12, Vulkan, OpenGL, HDR, exclusive fullscreen, multisampling, and applications that exclusively call `Present1` remain unsupported/pass-through. Vulkan runtime detection is not Vulkan frame-generation support. The loader's process-name guard is only a precaution, not proof that a process has no anti-cheat. Do not attach to multiplayer, protected, or anti-cheat-enabled software.

## Controlled offline test

1. Run `FrameForgeD3D11TestApp.exe` from this folder. It opens a moving-pattern window using a known D3D11 `FLIP_DISCARD` swapchain and calls `IDXGISwapChain::Present`.
2. Open the main FrameForge app and press **Refresh**.
3. Select **FrameForge D3D11 Flip Test** from **Detected Windows**.
4. Click **Attach in-game RIFE**.
5. Confirm by typing `OFFLINE` in the loader console.

The test app is deliberately offline and does not use multiplayer or anti-cheat services. It is intended to validate the hook's flip-model path, not to guarantee a particular generated FPS. Inspect the log below to see whether the hook recognized the swapchain and whether any midpoint frames were actually inserted.

## Attach to another offline test application

1. Start an offline single-player test application.
2. Open the main FrameForge app and press **Refresh**.
3. Select the game window from **Detected Windows**.
4. Click **Attach in-game RIFE**. FrameForge passes the selected window handle to the loader; the loader resolves the owning process and PID automatically.
5. Confirm by typing `OFFLINE` in the loader console.

No manual PID lookup or PID entry is required. The standalone `Install-FrameForge-Hook.bat` fallback also enumerates visible application windows and lets you select the target by name.

## Diagnostics

The per-process log is written to:

```text
%TEMP%\\FrameForge-Present-<PID>.log
```

It distinguishes game Present rate from successfully inserted RIFE midpoint count/rate and reports the most recent capture/readback, wait, and inference durations. `async drops` includes failed readback slots and stale/over-capacity midpoint results discarded by the ordered scheduler. These are diagnostic timings, not end-to-end display latency.

The log reports swapchain compatibility details when insertion is skipped. If the test app does not show a supported flip-model swapchain, do not proceed to other applications until that is resolved.

## Ordered in-game insertion

Ordered asynchronous insertion is enabled by default. The hook uses a three-slot D3D11 staging ring, polls completed copies with `D3D11_MAP_FLAG_DO_NOT_WAIT`, and submits completed frames to the RIFE worker without waiting for readback or inference on the game's Present call. It holds captured source frames and emits `A, midpoint(A,B), B` in sequence when the exact midpoint is ready.

The source queue is bounded to three captured frames. If inference falls behind, old original frames are released and stale midpoint results are discarded to prevent unbounded latency. If a readback cannot be queued, the current game frame is presented untouched and delayed work is flushed to avoid presenting older frames after newer ones.

To opt into the older synchronous bounded-wait path instead, set this variable in the target process before loading the hook:

```cmd
set FRAMEFORGE_ASYNC_CAPTURE=0
```

The synchronous path waits up to the configured render-thread budget and may stall the game. The default asynchronous path may add visible presentation latency while it waits for exact RIFE results. It prioritizes correct temporal ordering over lowest latency; test offline only.

## Remove

While the target process is still running, run `Remove-FrameForge-Hook.bat` and enter the PID, or use:

```cmd
FrameForgeHookLoader.exe uninstall <PID> "%CD%\\FrameForgePresentHook.dll"
```

The hook is disabled and the Present slot is restored where possible. The DLL remains loaded until the target process exits.

## Performance limitations

Both insertion paths copy the game's backbuffer to CPU memory, convert frames to CPU float tensors, run ONNX Runtime CUDA inference, convert the result back to CPU BGRA, and upload it to the backbuffer. This readback/upload path can stall the render thread and is not a low-latency production design. The asynchronous path avoids a blocking CPU Map during capture but still uses CPU BGRA tensors and CPU reconstruction. GPU-resident preprocessing/inference and a lower-latency output path remain future work.

The render-thread wait defaults to 6 ms and can be changed with `FRAMEFORGE_RIFE_WAIT_MS` (0-12 ms). Larger values are clamped to 12 ms. If RIFE cannot finish for the exact source-frame pair within the wait, that midpoint is dropped.

A successful build and CPU model smoke test prove compilation, packaging, and basic model execution; they do not prove compatibility or real-time performance in a particular game. Validate with the included offline test app and inspect its per-process log before testing any other offline application.
