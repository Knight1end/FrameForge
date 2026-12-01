# FrameForge 0.2.0 — Windows capture prototype

FrameForge is a fresh C++20 Windows application intended to become a game frame-generation tool.

## Implemented in this version
- Native Windows desktop application.
- Enumerates visible, sizeable top-level windows and shows their process names.
- Refreshes and selects a game window.
- Starts a DirectX 11 Desktop Duplication capture session on the monitor containing the selected window.
- Crops the captured desktop image to the selected window's current bounds.
- Displays a live preview and reports capture errors.
- Writes crash diagnostics to `crash.log`.

## Important capture limitations
This is the first capture milestone, not a finished frame-generation product:
- It captures the monitor and crops the selected window; it is not isolated per-window capture.
- Other windows, overlays, or the cursor may appear over the game in the preview.
- Keep the game visible and preferably windowed or borderless. Minimized windows cannot be expected to capture correctly.
- Fullscreen-exclusive compatibility is not guaranteed.
- Captured frames are copied to CPU memory for this prototype, so performance is not optimized.
- No optical-flow or AI interpolation is implemented yet.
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

## Next engineering milestones
1. Validate capture stability and performance on multiple games and displays.
2. Keep captured frames on the GPU and add a D3D11 processing pipeline.
3. Implement motion estimation and frame interpolation.
4. Design a supported frame-presentation/output path.
5. Measure frame pacing, latency, and compatibility.

Do not describe the app as frame generation until interpolation and presentation are implemented and tested.

## Crash logging

FrameForge writes `crash.log` beside `FrameForge.exe` (normally `build\\Release\\crash.log`). It records startup/normal shutdown and details for unhandled Windows exceptions, `std::terminate`, invalid CRT parameters, and pure virtual calls.

If the application crashes, send `crash.log` back with the steps that caused the crash. Some abrupt failures (for example power loss, forced termination, or a GPU driver reset that kills the process) may not be loggable.
