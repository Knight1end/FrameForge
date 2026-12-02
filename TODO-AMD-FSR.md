# FrameForge — AMD FSR Frame Generation integration TODO

**Status: planned only. No AMD code or SDK binaries are integrated yet.**
**Base:** `experimental/dxgi-present-prototype`
**Target:** AMD FidelityFX SDK frame-generation swapchain 3.1.7, with the 3.1.6 frame-generation effect available only if a game integration can supply its required inputs.

## Goals

- [ ] Integrate AMD's official FidelityFX SDK through its documented loader/API; do not reimplement or reverse-engineer proprietary components.
- [ ] Keep this work isolated from `fix/cuda-cudnn-preload`, the existing RIFE branch, and the current DXGI prototype.
- [ ] Preserve RIFE 4.9 ONNX as an independent fallback backend.
- [ ] Add a backend selector: RIFE, AMD FSR, or Auto (only choose a backend when its input requirements and presentation API are satisfied).
- [ ] Add a shared frame scheduler/telemetry layer for source-frame IDs, timestamps, generated-frame counts, pacing, dropped/late frames, and end-to-end latency.
- [ ] Never run RIFE and FSR on the same frame pair by default; avoid duplicate generation and unnecessary GPU contention.

## AMD integration work

- [ ] Pin and document the official AMD FidelityFX SDK release and its MIT license/notices.
- [ ] Review the official FSR Frame Generation Swapchain 3.1.7 sample, API, runtime loader, DLL deployment rules, and platform requirements before coding.
- [ ] Add an opt-in CMake feature flag so normal/RIFE-only builds do not require the AMD SDK.
- [ ] Implement a DirectX 12 integration first using AMD's documented swapchain integration. This is a new renderer/presentation path; the existing D3D11 classic DISCARD hook is not an FSR 3.1.7 integration.
- [ ] Evaluate Vulkan support as a separate backend after DX12 works.
- [ ] Verify device support for typed UAV loads and `R16G16B16A16_UNORM` (or the Vulkan storage-image equivalent).
- [ ] Implement required resource lifetime, command queue/list, fence, swapchain, resize, device-loss, and UI composition handling.
- [ ] Determine whether a target application can be integrated legitimately and safely. A generic post-process/DXGI backbuffer hook does not automatically expose motion vectors, depth, render-resolution inputs, or engine timing.
- [ ] Only enable the standalone FSR 3.1.6 frame-generation effect when valid motion vectors, depth, and other required game-render data are available. Do not fabricate these inputs from a finished screenshot.
- [ ] Keep unsupported D3D11, flip-model, DX12, Vulkan, HDR, and fullscreen cases in explicit pass-through mode until individually implemented and tested.

## Dependencies and requirements to confirm

- [ ] Windows 10/11 x64 and a compatible graphics driver.
- [ ] Visual Studio 2022 C++ toolchain, Windows SDK, and CMake.
- [ ] Official AMD FidelityFX SDK package (headers/sample source plus the required signed runtime loader/effect DLLs); retain AMD license and third-party notices.
- [ ] DX12 device/queue integration and the matching Agility SDK/runtime requirements for the selected sample/API version.
- [ ] Optional Vulkan SDK/runtime for the later Vulkan backend.
- [ ] GPU support for typed UAV loads and `R16G16B16A16_UNORM` required by FSR swapchain FG. Confirm on the RTX 3060 Ti rather than assuming compatibility from vendor alone.
- [ ] A supported target game/engine integration that can supply correct motion vectors/depth for the non-swapchain FSR FG effect, or an app that can use the documented FSR FG swapchain path.
- [ ] No AMD Radeon GPU is required for the 3.1.7 swapchain implementation; do not target the newer 4.0.0 path as the baseline for an NVIDIA RTX 3060 Ti.

## Validation / acceptance criteria

- [ ] Build AMD integration with the feature disabled and confirm existing RIFE/DXGI builds remain unchanged.
- [ ] Build with AMD SDK enabled on Windows x64.
- [ ] Verify official runtime DLL loading and report clear missing-dependency errors.
- [ ] Run an AMD SDK sample/reference test before connecting FrameForge's own presentation path.
- [ ] Verify generated-frame ordering, pacing, resize/device-loss recovery, no duplicate/stale frames, and clean fallback.
- [ ] Measure base FPS, generated FPS, GPU utilization, inference/workload time, frame pacing, and end-to-end latency on the RTX 3060 Ti.
- [ ] Compare quality and performance against RIFE; do not claim real-time operation until measured.
- [ ] Test only offline single-player or owned test applications; no anti-cheat bypass or protected/multiplayer use.

## Official references

- AMD FidelityFX SDK: https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK
- FSR Frame Generation Swapchain documentation: https://gpuopen.com/manuals/fsr_sdk/techniques/frame-interpolation-swap-chain/
- SDK getting started and supported APIs: https://gpuopen.com/manuals/fsr_sdk/
- SDK releases: https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/releases

## Important architecture note

FSR Frame Generation Swapchain 3.1.7 provides frame-interpolation workload dispatch and presentation/pacing integration for DirectX 12 and Vulkan. It is not a universal injector for arbitrary games. The swapchain path and the standalone FSR frame-generation effect are distinct integration options. The latter requires real game-render inputs such as motion vectors and depth. The current FrameForge DXGI prototype captures a D3D11 backbuffer and does not have those inputs, so simply loading AMD's DLL beside the existing hook will not make FSR generation work.
