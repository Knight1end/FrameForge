# FrameForge 0.3.0 — Capture and performance overlay milestone

FrameForge is a C++20 Windows application being developed toward real-time game frame interpolation.

## Implemented in this version
- Native Windows desktop application.
- Enumerates visible, sizeable top-level windows and shows their process names.
- Refreshes and selects a game window.
- Starts a DirectX 11 Desktop Duplication capture session on the monitor containing the selected window.
- Crops the captured desktop image to the selected window's current bounds.
- Displays a live preview and reports capture errors.
- F2 global hotkey toggles a small, click-through performance overlay.
- Overlay follows the selected game window and hides when another application is foreground (Alt+Tab).
- Capture FPS is counted only when a new Desktop Duplication frame sequence arrives, avoiding repeated-frame inflation.
- Overlay includes a 60-sample graph for capture and generated FPS.
- Writes crash diagnostics to `crash.log`.

## Important capture limitations
This is the first capture milestone, not a finished frame-generation product:
- It captures the monitor and crops the selected window; it is not isolated per-window capture.
- Other windows, overlays, or the cursor may appear over the game in the preview.
- Keep the game visible and preferably windowed or borderless. Minimized windows cannot be expected to capture correctly.
- Fullscreen-exclusive compatibility is not guaranteed.
- The UI preview still uses a CPU readback. A separate AddRef'd GPU-resident BGRA8 crop is exposed by `CaptureSession::GetLatestGpuTexture()`. This is only a capture handoff; the CPU preview path remains active.
- **AI interpolation is not connected yet.** The generated-FPS field deliberately shows `--` instead of inventing a value. The GPU texture handoff currently supports BGRA8 desktop-duplication frames; RGBA8/RGB10A2 remain available to the CPU preview but do not produce a GPU inference texture.
- No generated frames are displayed or inserted into the game's presentation path.

## Inference dependency decision: no TensorRT requirement

TensorRT is no longer a required dependency. The selected NVIDIA path is **ONNX Runtime CUDA Execution Provider**, which uses CUDA and cuDNN without requiring the TensorRT SDK or its gated download approval.

For this machine:
- GPU: GeForce RTX 3060 Ti (Ampere, CUDA-capable).
- CUDA Toolkit: the user is installing CUDA 13.5.
- ONNX Runtime GPU packages from version 1.27 onward are built for CUDA 13.0 by default and require CUDA 13.0 or newer plus cuDNN 9.x. CUDA 13.5 satisfies the CUDA-version floor; the matching cuDNN 9 runtime is still required.
- The official ONNX Runtime compatibility table lists CUDA 13.0 builds for versions 1.27–1.30 and NuGet GPU packages.

The capture side now exposes both the AddRef'd BGRA8 GPU texture and its exact owning D3D11 device through `CaptureSession::GetLatestGpuTexture()`. This matters because a CUDA/D3D11 interop consumer must use the device that owns the captured texture, rather than silently creating a separate D3D11 device.

**Important:** ONNX Runtime CUDA, cuDNN, model loading, preprocessing, interpolation, and generated-frame presentation have **not** been integrated yet. The current program remains a capture/overlay prototype. The next engineering work is to connect D3D11 capture to CUDA safely, run a verified two-frame ONNX interpolation model through ONNX Runtime, and present only successfully generated output.

DirectML is retained as a fallback option because it supports DirectX 12 GPUs on Windows 10 1903+, including NVIDIA GTX 600-series and newer. It avoids CUDA/cuDNN installation, but its execution provider uses D3D12 and has different resource-interoperability requirements. DirectML is in sustained engineering; Microsoft points new Windows deployments toward WinML.

Official references:
- ONNX Runtime CUDA provider and CUDA/cuDNN compatibility: https://onnxruntime.ai/docs/execution-providers/CUDA-ExecutionProvider.html
- ONNX Runtime GPU NuGet package: https://www.nuget.org/packages/Microsoft.ML.OnnxRuntime.Gpu
- ONNX Runtime DirectML provider: https://onnxruntime.ai/docs/execution-providers/DirectML-ExecutionProvider.html

## Build on Windows 10/11

Requirements for the current capture milestone:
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
1. Validate capture stability, overlay positioning, and F2 behaviour on multiple games and displays.
2. Validate the GPU texture handoff and design a low-copy D3D11-to-CUDA inference bridge using the capture session's owning D3D11 device.
3. Integrate ONNX Runtime CUDA Execution Provider with a CUDA 13-compatible build and matching cuDNN 9 runtime, plus a legally redistributable, compatible frame-interpolation ONNX model.
4. Implement interpolation, including model input/output validation and correct frame pacing.
5. Design a supported frame-presentation/output path.
6. Measure frame pacing, latency, quality, GPU memory use, and compatibility.

Do not describe the app as frame generation until interpolation and presentation are implemented and tested.

## Crash logging

FrameForge writes `crash.log` beside `FrameForge.exe` (normally `build\\Release\\crash.log`). It records startup/normal shutdown and details for unhandled Windows exceptions, `std::terminate`, invalid CRT parameters, and pure virtual calls.

If the application crashes, send `crash.log` back with the steps that caused the crash. Some abrupt failures (for example power loss, forced termination, or a GPU driver reset that kills the process) may not be loggable.

## Dependency setup helper

Run `Setup-FrameForge.bat` from the extracted project folder. It checks the NVIDIA driver, optional CUDA Toolkit, CMake, and MSVC. It no longer blocks setup on TensorRT. It also shows the official ONNX Runtime DirectML C++/NuGet resources for the planned inference backend.

The helper does not silently install drivers, download third-party binaries from unofficial mirrors, or accept licences on your behalf.

**Important:** the current application is still a capture prototype; AI frame interpolation and generated-frame presentation have not yet been integrated.
