# FrameForge DXGI Present + RIFE insertion prototype

**Experimental / offline single-player only / D3D11 DISCARD and flip-model swapchains.**

This branch adds an in-process DXGI hook DLL and a bounded RIFE frame-insertion path. It is intentionally separate from the main preview application and the CUDA-fix branch.

## Current implementation

- Hooks the classic DXGI `IDXGISwapChain::Present` vtable slot.
- Filters to the explicitly selected top-level window.
- Measures the game's own Present calls (not Windows Desktop Duplication updates).
- Captures the D3D11 BGRA8 backbuffer through a staging texture and submits consecutive frames to the existing quarter-resolution-by-default RIFE 4.9 ONNX engine.
- Waits a bounded time for the midpoint belonging to the current second source frame.
- When that exact midpoint is ready, temporarily writes it to the backbuffer and calls the original Present, restores the game's current frame, then calls the original Present again. This preserves display order: previous source frame, RIFE midpoint, current source frame.
- Late midpoints are discarded instead of being shown out of order.
- Logs game Present rate separately from successful RIFE midpoint count/rate, plus latest CPU capture/readback time, bounded wait time, and inference duration to `%TEMP%\\FrameForge-Present-<PID>.log`.
- Does not patch game logic or input handling, but the bounded wait and CPU readback can stall the render thread and reduce responsiveness.

## Compatibility gate

Frame insertion is enabled only when all of these are true:
- The selected swapchain is D3D11 and windowed (not exclusive fullscreen).
- The swap effect is `DXGI_SWAP_EFFECT_DISCARD`, `DXGI_SWAP_EFFECT_FLIP_DISCARD`, or `DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL`.
- Flip-model swapchains must expose `IDXGISwapChain3`; FrameForge queries `GetCurrentBackBufferIndex()` for every capture and backbuffer write.
- The backbuffer is `DXGI_FORMAT_B8G8R8A8_UNORM`, single-sampled.
- Dimensions are no larger than 2560x1440.
- The original Present uses sync interval 0 or 1 and has no special flags.

D3D12, Vulkan, OpenGL, `Present1`-only applications, HDR formats, multisampling, and other unsupported paths remain telemetry-only / normal presentation. Flip-model support is limited to applications that reach the hooked `IDXGISwapChain::Present` entry point; a game that exclusively calls `Present1` is not intercepted.

## Runtime detection

The FrameForge game-window picker inspects the selected process's loaded modules and labels detected Vulkan, D3D12, D3D11, or OpenGL runtime DLLs. This is a compatibility hint only: a process can load more than one graphics runtime, and module presence does not prove which API owns the active swapchain. The picker deliberately blocks attempts to attach the current D3D11 hook when a Vulkan or D3D12 runtime is detected, rather than inviting a known-incompatible injection attempt.

**Vulkan status:** runtime detection only. There is no Vulkan loader layer, Vulkan swapchain capture, or Vulkan RIFE frame insertion in this branch yet. Do not interpret the Vulkan label as Vulkan frame-generation support.

## Build

Configure and build the normal FrameForge project. With the ONNX Runtime GPU SDK and RIFE model installed, CMake also produces:
- `FrameForgePresentHook.dll`
- `FrameForgeHookLoader.exe`

The hook target links the same `FrameInterpolation.cpp` engine and copies ONNX Runtime DLLs plus `models\\rife49.onnx` beside the DLL. CMake also builds `FrameForgeD3D11TestApp.exe`, an offline moving-pattern application using a known D3D11 `FLIP_DISCARD` swapchain and the hooked `Present` entry point.

## Install / remove

From the build output directory, replace PID and DLL path:

```cmd
FrameForgeHookLoader.exe install 1234 "C:\\full\\path\\FrameForgePresentHook.dll"
```

The loader lists visible windows for that process and requires typing `OFFLINE`. It refuses several common anti-cheat process-name patterns. Do not use it with anti-cheat-protected or multiplayer games.

To remove the hook while the target is still running:

```cmd
FrameForgeHookLoader.exe uninstall 1234 "C:\\full\\path\\FrameForgePresentHook.dll"
```

The once-per-second log is written to:

```text
%TEMP%\\FrameForge-Present-1234.log
```

## Tuning

The render thread waits up to 6 ms by default for the matching RIFE midpoint. Set `FRAMEFORGE_RIFE_WAIT_MS` in the target process environment to a value from 0 to 12 to change that limit. Larger values are clamped to 12 ms. Results that arrive after the matching source frame are dropped.

The DLL expects `models\\rife49.onnx` beside itself. Alternatively set `FRAMEFORGE_RIFE_MODEL` to the full model path. CUDA 13.x and cuDNN 9.x must be available to the target process.

## Known limitations and test status

- This is a first experimental insertion path, not a production frame-generation implementation.
- Backbuffer readback and upload currently use CPU memory and may be expensive. It can stall the game's render thread.
- RIFE inference must finish within the bounded wait to be inserted. The current CPU packing / readback path may not meet 60-FPS frame budgets on every system. Quarter-resolution inference is now the default (`FRAMEFORGE_RIFE_SCALE=2` selects half-resolution detail), and the large CPU input tensor buffers are reused between inferences.
- The D3D11 insertion path supports legacy DISCARD and flip-model swapchains when IDXGISwapChain3 is available. The current backbuffer index is queried for every read/write. Applications that exclusively call Present1 remain unsupported.
- Resize/device-loss handling now invalidates the asynchronous readback ring and queued frames when the D3D11 device, dimensions, or format changes. Present1, D3D12, Vulkan, HDR, and GPU-resident ONNX I/O binding are not implemented.
- The Windows workflow now includes the ONNX-enabled hook target in its build and assembles a separate hook package. This is build/package automation only; it does not prove that the DLL attaches safely to every application or that a particular game's swapchain is compatible. Runtime validation on the included offline D3D11 flip-discard test application is still required. Start the test app, refresh the FrameForge game-window list, select its window, attach the hook, and inspect the per-process log. This exercises the flip-model path without involving multiplayer or anti-cheat software.
- The `fix/cuda-cudnn-preload` branch remains unchanged.


## Performance instrumentation added on the RIFE performance branch

The once-per-second log reports these as separate values:
- `game FPS`: original game Present calls per measurement interval.
- `generated FPS`: successfully inserted midpoint frames per measurement interval (not the sum of game and generated FPS).
- `capture/readback`: most recent CPU staging copy/map/copy duration.
- `wait`: time spent waiting for the matching RIFE result on the Present thread.
- `inference`: ONNX Runtime RIFE duration for the most recently inserted result.

These timings help identify bottlenecks but do not measure scan-out, input latency, or end-to-end display latency. The current CPU readback and upload architecture remains a known bottleneck; GPU-resident preprocessing/inference interop and a properly buffered presentation scheduler are still required before describing this as a low-latency frame-generation system. RIFE now defaults to quarter linear resolution (set `FRAMEFORGE_RIFE_SCALE=2` for half-resolution detail) and reuses its large input tensor buffers between inferences.
