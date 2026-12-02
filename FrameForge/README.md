# FrameForge 1.0.0-rc.1 — Reliability release candidate

FrameForge is a C++20 Windows application being developed toward real-time game frame interpolation.

## Implemented in this release candidate
- Native Windows desktop application.
- Enumerates visible, sizeable top-level windows and shows their process names.
- Refreshes and selects a game window.
- Starts a DirectX 11 Desktop Duplication capture session on the monitor containing the selected window.
- Crops the captured desktop image to the selected window's client-area bounds (excluding title bar and non-client borders).
- Displays a live preview and reports capture errors.
- Professional dark UI with a custom FrameForge pulse icon.
- Live RIFE profiles: Ultra Performance (quarter linear resolution), Balanced (one-third linear resolution), Quality (half linear resolution), and Auto. Auto adjusts resolution between the three supported scales using total measured preprocessing + ONNX Runtime + reconstruction time, with hysteresis to reduce profile oscillation. Change profiles while running; the next inference uses the selected profile.
- Capture polling options: 8 ms low-latency UI/AI submission polling, 16 ms balanced, or 33 ms low-overhead. This changes how often FrameForge checks for a new desktop-capture frame; it does not change the game's render rate or guarantee end-to-end latency.
- F2 global hotkey toggles a small, click-through performance overlay.
- XInput gamepads can toggle the overlay by holding LB + RB + View/Back + Menu/Start together for 650 ms; the chord is edge-triggered and must be released before it can toggle again. It is polled only while capture is active.
- Overlay follows the selected game client area and hides when another application is foreground (Alt+Tab); its visibility is refreshed by the UI timer.
- Capture FPS is counted only when a new image-content signature arrives. A sampled 2x2 pixel grid filters repeated desktop-compositor frames, reducing false 60/100+ FPS readings when a game is capped below the desktop refresh rate.
- RIFE telemetry separates CPU preprocessing, ONNX Runtime execution (including provider transfer/synchronization overhead), CPU reconstruction, total inference time, and frames dropped by the latest-frame-wins queue. These are pipeline timings, not end-to-end display latency.
- Overlay includes a 60-sample graph for capture and generated FPS, plus capture-to-UI age telemetry. The age starts after the CPU preview copy completes; it is not end-to-end display latency.
- Writes crash diagnostics to `crash.log`.

## Controller support

The shortcut uses Windows XInput and targets Xbox-compatible controllers and devices exposing an XInput interface. It checks all four XInput user slots. The four-button hold reduces accidental activation, but games may still bind those buttons; configurable remapping and non-XInput backends (including native PlayStation HID/Steam Input integration) remain future work.

## Experimental in-game RIFE hook (separate build)

This branch also builds a separate `FrameForgePresentHook.dll` and `FrameForgeHookLoader.exe` for offline single-player D3D11 test applications. The hook is deliberately limited to windowed BGRA8, single-sample, legacy `DXGI_SWAP_EFFECT_DISCARD` swapchains; unsupported presentation paths pass through unchanged. It is not a general injector for modern games.

The ONNX-enabled Windows CI job builds and packages the hook separately from the preview application. See [README-HOOK.txt](README-HOOK.txt) for prerequisites, compatibility limits, install/removal commands, and safety restrictions. The hook's current CPU backbuffer readback and upload path can stall the game render thread; its performance counters are diagnostic and do not establish end-to-end latency or guaranteed FPS gains. Do not use it with multiplayer, protected, or anti-cheat-enabled applications.

## Important capture limitations
This is an experimental inference-preview milestone, not a finished in-game frame-generation product:
- It captures the monitor and crops the selected window; it is not isolated per-window capture.
- Other windows, overlays, or the cursor may appear over the game in the preview.
- Keep the game visible and preferably windowed or borderless. Minimized windows cannot be expected to capture correctly.
- Fullscreen-exclusive compatibility is not guaranteed.
- The UI preview still uses a CPU readback, but the staging surface is now cropped on the GPU to the selected client area before mapping; it no longer reads back the full monitor. A separate AddRef'd GPU-resident BGRA8 client-area crop is exposed by `CaptureSession::GetLatestGpuTexture()`. This is not GPU-only capture: the GPU crop is currently allocated per frame and the CPU preview path remains active.
- **RIFE inference code is now connected as an experimental preview path.** When the ONNX Runtime CUDA package and `models/rife49.onnx` are installed, the app validates the RIFE model schema, sends consecutive captured frames to a worker thread, and generates the midpoint (`t=0.5`) with RIFE v4.9. Only completed inference outputs contribute to Generated FPS. The generated frame is shown in FrameForge's preview window.
- This is not yet a game-FPS multiplier: generated frames are **not inserted into the game's swapchain or displayed by the game**. The app still has no supported game presentation path.
- If CUDA/cuDNN initialization fails, the app retries RIFE with ONNX Runtime's CPU provider. The status identifies CPU fallback and warns that it will be slower. If both providers fail, capture remains available and the full failure is reported.

## Inference dependency decision: no TensorRT requirement

TensorRT is no longer a required dependency. The selected NVIDIA path is **ONNX Runtime CUDA Execution Provider**, which uses CUDA and cuDNN without requiring the TensorRT SDK or its gated download approval.

For this machine:
- GPU: GeForce RTX 3060 Ti (Ampere, CUDA-capable).
- CUDA Toolkit: the user is installing CUDA 13.5.
- The setup script downloads the Windows x64 ONNX Runtime 1.32.0 CUDA 13 GPU NuGet package; it requires CUDA 13.0 or newer plus cuDNN 9.x. CUDA 13.5 satisfies the CUDA-version floor; the matching cuDNN 9 runtime is still required.
- The setup script uses the official NuGet GPU Windows package. It verifies the package SHA-256 before extracting headers, import library, runtime DLLs, and provider DLLs.

The capture side exposes both the AddRef'd BGRA8 GPU texture and its exact owning D3D11 device through `CaptureSession::GetLatestGpuTexture()`. This matters because a CUDA/D3D11 interop consumer must use the device that owns the captured texture, rather than silently creating a separate D3D11 device.

**Important:** the current inference path converts captured BGRA frames to RIFE's RGB NCHW float tensors on the CPU, runs the model through ONNX Runtime's CUDA execution provider, then converts the generated tensor back to BGRA for the app preview. GPU-resident D3D11-to-CUDA tensor interop and zero-copy preprocessing are not implemented. This is an experimental inference milestone, not a finished game frame-generation/presentation system.

DirectML is not wired into the current inference path. It remains a possible future alternative because it supports DirectX 12 GPUs on Windows 10 1903+, but it uses D3D12 and has different resource-interoperability requirements. DirectML is in sustained engineering; Microsoft points new Windows deployments toward WinML.

Official references:
- ONNX Runtime CUDA provider and CUDA/cuDNN compatibility: https://onnxruntime.ai/docs/execution-providers/CUDA-ExecutionProvider.html
- ONNX Runtime GPU NuGet package: https://www.nuget.org/packages/Microsoft.ML.OnnxRuntime.Gpu
- ONNX Runtime DirectML provider: https://onnxruntime.ai/docs/execution-providers/DirectML-ExecutionProvider.html

## Ready-to-run Windows package

The Windows CI workflow builds a separate x64 AI package containing `FrameForge.exe`, the RIFE 4.9 ONNX model, ONNX Runtime DLLs, and licence notices. Download the single `FrameForge-Complete-Windows-x64` ZIP artifact from the latest successful [Actions run](https://github.com/Knight1end/FrameForge/actions). Extract it and open `START-HERE.txt`. CUDA Toolkit 13.x and cuDNN 9.x are required for CUDA acceleration; if unavailable, the app attempts CPU inference and reports that fallback.

## Enable the experimental RIFE CUDA inference path

1. Install CUDA Toolkit 13.x and a cuDNN 9.x package compatible with that CUDA version. TensorRT is not required.
2. Run `Setup-AI.bat`. It downloads the official ONNX Runtime 1.32.0 CUDA 13 GPU NuGet package and the RIFE 4.9 ONNX model, then verifies both package/model checksums.
3. Make sure the CUDA Toolkit and cuDNN DLL folders are available on the Windows `PATH` when FrameForge starts.
4. Reconfigure and rebuild from the FrameForge folder:

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
```

The build detects ONNX Runtime under `onnxruntime-gpu` (or `ORT_ROOT`). If it is absent, CMake warns and creates a capture-only build. The model is copied beside the executable under `models\\rife49.onnx`. When ONNX Runtime is found, CMake also builds `FrameForgeInferenceSmokeTest`; CI runs it against the downloaded model with the CPU provider to verify that two sample frames produce a valid midpoint output. This does not validate CUDA execution or GPU performance.

RIFE model provenance: Practical-RIFE v4.9 ONNX export from [edgetools/rife](https://huggingface.co/edgetools/rife), MIT licensed. Model SHA-256: `76e4cef9ab42fa7dd4e8f6e4aba47462051e3faa969e4bca6479784fbab0ac6f`. The model's MIT notice is included in `models/RIFE-LICENSE.txt`.

## Build on Windows 10/11

Requirements for the capture and experimental inference preview:
- Visual Studio 2022 Build Tools (Desktop development with C++)
- CMake 3.24 or newer
- A graphics driver supporting DXGI Desktop Duplication

From the FrameForge folder, run:

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
```

The executable is created at:

```text
build\\Release\\FrameForge.exe
```

## Remaining engineering milestones
1. Replace per-frame GPU texture allocation with a safe reusable/ring-buffered GPU surface strategy and remove the remaining CPU readback from the normal inference path. The preview currently reads back only the cropped game client area.
2. Add a Windows Graphics Capture backend for isolated window capture; DXGI Desktop Duplication remains a monitor-crop fallback and can include occluding windows/cursor.
3. Move preprocessing and D3D11-to-CUDA tensor transfer off the CPU path, and optimize GPU memory reuse.
4. Expand model compatibility and resolution handling; current code targets the documented RIFE 4.9 dynamic NCHW schema.
5. Implement a supported output/presentation route into a game or supported compositor, frame pacing, stale-frame dropping, and end-to-end latency instrumentation. Current preview-only generation does not increase in-game FPS.
6. Test inference speed/quality and packaged builds on a clean Windows environment and on the target RTX 3060 Ti.

Do not describe the app as an in-game FPS multiplier until generated frames are presented through a supported game/compositor path and tested.

## Crash logging

FrameForge writes `crash.log` beside `FrameForge.exe` (normally `build\\Release\\crash.log`). It records startup/normal shutdown and details for unhandled Windows exceptions, `std::terminate`, invalid CRT parameters, and pure virtual calls.

If the application crashes, send `crash.log` back with the steps that caused the crash. Some abrupt failures (for example power loss, forced termination, or a GPU driver reset that kills the process) may not be loggable.

## Dependency setup helper

Run `Setup-FrameForge.bat` from the extracted project folder. It checks the NVIDIA driver, optional CUDA Toolkit, CMake, and MSVC. It no longer blocks setup on TensorRT. It also shows optional DirectML references; the current experimental inference path uses ONNX Runtime CUDA.

The helper does not silently install drivers, download third-party binaries from unofficial mirrors, or accept licences on your behalf.

**Important:** the current application now has experimental RIFE midpoint inference in its own preview, but generated frames are not yet presented inside games and do not increase in-game FPS.
