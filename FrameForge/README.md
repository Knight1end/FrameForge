# FrameForge 0.1.0 — Windows prototype

FrameForge is a fresh C++20 Windows application intended to become a game frame-generation tool.

## What this first prototype does
- Opens a native Windows desktop application.
- Enumerates visible, sizeable top-level windows.
- Shows each window title and its process executable.
- Lets you refresh the list and select a window.

## What it does NOT do yet
This is an honest first milestone, not a finished frame-generation product:
- No game capture pipeline yet.
- No optical-flow or AI interpolation yet.
- No generated frames are displayed.
- Start/Stop controls are placeholders for the future capture session.

## Build on Windows 10/11

Requirements:
- Visual Studio 2022 Build Tools (Desktop development with C++)
- CMake 3.24 or newer

From the FrameForge folder, run:

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
```

The executable should be created at:

```text
build\\Release\\FrameForge.exe
```

## Next engineering milestones
1. Add DXGI Desktop Duplication capture for supported window/display paths.
2. Add a D3D11/D3D12 GPU processing pipeline.
3. Implement motion estimation and frame interpolation.
4. Present generated frames with a controlled output path.
5. Measure frame pacing, latency, and compatibility.

Do not describe the app as frame generation until those stages are implemented and tested.


## Crash logging

FrameForge writes `crash.log` beside `FrameForge.exe` (normally
`build\Release\crash.log`). It records startup/normal shutdown and details
for unhandled Windows exceptions, `std::terminate`, invalid CRT parameters,
and pure virtual calls.

If the application crashes, send `crash.log` back with the steps that caused
the crash. Some abrupt failures (for example power loss, forced termination,
or a GPU driver reset that kills the process) may not be loggable.
