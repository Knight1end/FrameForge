# FrameForge 0.3.0 — Capture and performance overlay milestone

FrameForge is a fresh C++20 Windows application intended to become a game frame-generation tool.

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
- The UI preview still uses a CPU readback. A separate AddRef'd GPU-resident BGRA8 crop is now exposed by `CaptureSession::GetLatestGpuTexture()` for the upcoming D3D11/CUDA inference backend. This is a capture handoff, not AI inference; the CPU preview path remains active.
- **AI interpolation is not connected yet.** The generated-FPS field deliberately shows `--` instead of inventing a value. The GPU texture handoff currently supports BGRA8 desktop-duplication frames; RGBA8/RGB10A2 remain available to the CPU preview but do not produce a GPU inference texture.
- No generated frames are displayed or inserted into the game's presentation path.

## Build on Windows 10/11

Requirements:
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
2. Validate the GPU texture handoff and move the preview/capture path off the CPU readback.
3. Integrate and validate a licensed AI interpolation model and TensorRT execution path.
4. Design a supported frame-presentation/output path.
5. Measure frame pacing, latency, and compatibility.

Do not describe the app as frame generation until interpolation and presentation are implemented and tested.

## Crash logging

FrameForge writes `crash.log` beside `FrameForge.exe` (normally `build\\Release\\crash.log`). It records startup/normal shutdown and details for unhandled Windows exceptions, `std::terminate`, invalid CRT parameters, and pure virtual calls.

If the application crashes, send `crash.log` back with the steps that caused the crash. Some abrupt failures (for example power loss, forced termination, or a GPU driver reset that kills the process) may not be loggable.


## Dependency setup helper

Run \`Setup-FrameForge.bat\` from the extracted project folder to check for the NVIDIA driver, CUDA Toolkit, TensorRT SDK, CMake, and MSVC. If a dependency is missing, the helper opens the relevant official vendor download page and explains what to do next.

The helper does not silently install GPU drivers, download TensorRT from unofficial mirrors, or accept licences on your behalf. TensorRT is a separate NVIDIA SDK and may require an NVIDIA developer login and manual ZIP extraction. Put the extracted SDK in a \`TensorRT\` folder beside the setup script, or set the \`TENSORRT_ROOT\` environment variable.

**Important:** this helper only checks prerequisites. The current FrameForge application is still a capture prototype; AI frame interpolation and generated-frame presentation have not yet been integrated.
