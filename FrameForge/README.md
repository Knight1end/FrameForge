# FrameForge 0.4.0 — Experimental RIFE interpolation preview

FrameForge is a C++20 Windows application being developed toward real-time game frame interpolation.

## Implemented in this version
- Native Windows desktop application.
- Enumerates visible, sizeable top-level windows and shows their process names.
- Refreshes and selects a game window.
- Starts a DirectX 11 Desktop Duplication capture session on the monitor containing the selected window.
- Crops the captured desktop image to the selected window's client-area bounds (excluding title bar and non-client borders).
- Displays a live preview and reports capture errors.
- F2 global hotkey toggles a small, click-through performance overlay.
- XInput gamepads can toggle the overlay by holding LB + RB + View/Back + Menu/Start together for 650 ms; the chord is edge-triggered and must be released before it can toggle again. It is polled only while capture is active.
- Overlay follows the selected game client area and hides when another application is foreground (Alt+Tab); its visibility is refreshed by the UI timer.
- Capture FPS is counted only when a new Desktop Duplication frame sequence arrives, avoiding repeated-frame inflation.
- Overlay includes a 60-sample graph for capture and generated FPS, plus capture-to-UI age telemetry. The age starts after the CPU preview copy completes; it is not end-to-end display latency.
- Writes crash diagnostics to `crash.log`.

## Controller support

The shortcut uses Windows XInput and targets Xbox-compatible controllers and devices exposing an XInput interface. It checks all four XInput user slots. The four-button hold reduces accidental activation, but games may still bind those buttons; configurable remapping and non-XInput backends (including native PlayStation HID/Steam Input integration) remain future work.

## Important capture limitations
This is an experimental inference-preview milestone, not a finished in-game frame-generation product:
- It captures the monitor and crops the selected window; it is not isolated per-window capture.
- Other windows, overlays, or the cursor may appear over the game in the preview.
- Keep the game visible and preferably windowed or borderless. Minimized windows cannot be expected to capture correctly.
- Fullscreen-exclusive compatibility is not guaranteed.
- The UI preview still uses a CPU readback, but the staging surface is now cropped on the GPU to the selected client area before mapping; it no longer reads back the full monitor. A separate AddRef'd GPU-resident BGRA8 client-area crop is exposed by `CaptureSession::GetLatestGpuTexture()`. This is not GPU-only capture: the GPU crop is currently allocated per frame and the CPU preview path remains active.
- **RIFE inference code is now connected as an experimental preview path.** When the ONNX Runtime CUDA package and `models/rife49.onnx` are installed, the app validates the RIFE model schema, sends consecutive captured frames to a worker thread, and generates the midpoint (`t=0.5`) with RIFE v4.9. Only completed inference outputs contribute to Generated FPS. The generated frame is shown in FrameForge's preview window.
- This is not yet a game-FPS multiplier: generated frames are **not inserted into the game's swapchain or displayed by the game**. The app still has no supported game presentation path.
- If built without ONNX Runtime or if the CUDA provider/model is unavailable, the app remains capture-only and reports why. It does not silently count duplicate frames or claim generated FPS.

## Experimental DXGI in-process presentation prototype

This branch adds an isolated DirectX 11 / DXGI `IDXGISwapChain::Present` interception prototype. It is intentionally separate from the main FrameForge executable and is not enabled by default.

Current prototype scope:
- Builds `FrameForgePresentHook.dll`, which can observe `Present` calls on a swap chain in the same process.
- Uses a per-swap-chain shadow vtable and restores the original vtable on explicit uninstall.
- Builds `FrameForgePresentHookTest.exe`, a small standalone D3D11 program that creates its own swap chain, installs the observer, presents 120 test frames, and verifies the observed count.
- Adds a CTest smoke test so the interception can be checked independently of the capture/AI application.
- Does not inject into another process, patch another process, bypass anti-cheat, or attach to protected multiplayer games.
- Does not yet copy RIFE output into a game's back buffer, schedule a generated frame between two game presents, or increase a game's displayed FPS.

### Build and test the isolated prototype

From the `FrameForge` source folder in an x64 Developer Command Prompt:

```bat
cmake -S . -B build -A x64
cmake --build build --config Release --target FrameForgePresentHookTest
ctest --test-dir build -C Release --output-on-failure -R FrameForgePresentHookSmokeTest
```

The test creates and hooks its own D3D11 swap chain. A passing result verifies only that the in-process Present observer is called and can be uninstalled. It is not proof of compatibility with third-party games.

### Safety and current limitations

The host must stop its render/present thread before calling `FrameForgeUninstallPresentHook()`; this prototype deliberately keeps installation and removal explicit. It currently observes Present only. A later stage must safely preserve the game's original back buffer, upload an interpolated frame, present it with correct frame pacing, and then present the current game frame. That work must be tested first in a purpose-built test application and then only in explicitly supported offline single-player titles. No anti-cheat bypass or stealth loading mechanism is part of this project.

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

The Windows CI workflow builds a separate x64 AI package containing `FrameForge.exe`, the RIFE 4.9 ONNX model, ONNX Runtime DLLs, and licence notices. Download the `FrameForge-0.4.0-Windows-x64-AI` artifact from the latest successful [Actions run](https://github.com/Knight1end/FrameForge/actions). Extract the complete artifact folder and run `Launch-FrameForge.bat`. CUDA Toolkit 13.x and cuDNN 9.x remain separate NVIDIA prerequisites; the launcher checks for their runtime DLLs and explains missing dependencies.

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
