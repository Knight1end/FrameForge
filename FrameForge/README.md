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
The initial setup plan expected the NVIDIA TensorRT SDK. Its gated download process is an unnecessary blocker for the Windows 10 target, so TensorRT is no longer a required dependency.

The selected no-TensorRT investigation path is **ONNX Runtime with the DirectML execution provider**:
- It supports Windows 10 1903 and later and DirectX 12-capable GPUs, including NVIDIA GPUs.
- It does not require the TensorRT SDK, CUDA Toolkit, or cuDNN to run inference.
- DirectML is in Microsoft's sustained-engineering/maintenance mode. It remains supported, but Microsoft recommends Windows ML for newer Windows releases.
- The current project has **not integrated ONNX Runtime or DirectML yet**. A D3D11-to-inference resource bridge, model compatibility work, and GPU performance validation are still required.

CUDA Toolkit 13.5 is optional for the current capture build and may be useful for future CUDA-specific processing. It is not a substitute for ONNX Runtime, and installing it does not by itself enable AI inference.

Official references:
- ONNX Runtime C++ packages: https://onnxruntime.ai/docs/get-started/with-cpp.html
- DirectML execution provider: https://onnxruntime.ai/docs/execution-providers/DirectML-ExecutionProvider.html
- ONNX Runtime installation and CUDA compatibility: https://onnxruntime.ai/docs/install/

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
2. Validate the GPU texture handoff and design a low-copy D3D11-to-DirectML inference bridge.
3. Integrate ONNX Runtime DirectML and a legally redistributable, compatible frame-interpolation ONNX model.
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
