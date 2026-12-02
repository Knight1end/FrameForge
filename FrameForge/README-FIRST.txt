FrameForge 1.0.0-rc.1 - Windows x64 reliability release candidate

QUICK START
1. Install the current NVIDIA driver for your GeForce RTX GPU.
2. Install CUDA Toolkit 13.x.
3. Install cuDNN 9.x built for CUDA 13.x.
4. Extract this package completely into a normal folder.
5. Run Launch-FrameForge.bat.

INCLUDED
- FrameForge.exe
- FrameForgeInferenceSmokeTest.exe (CPU smoke test and optional full-HD CUDA benchmark)
- RIFE 4.9 ONNX interpolation model
- ONNX Runtime CUDA provider/runtime DLLs
- RIFE and ONNX Runtime licence notices

NOT INCLUDED
CUDA Toolkit and cuDNN are NVIDIA prerequisites and are not bundled. The NVIDIA display driver by itself is not sufficient for the ONNX Runtime CUDA provider. TensorRT is not required.

PATH SETUP
The launcher adds both %CUDA_PATH%\bin and %CUDA_PATH%\bin\x64 when present. It supports CUDNN_ROOT folders with bin, bin\x64, or bin\13.5\x64 layouts. It also automatically detects NVIDIA's standard installation layout at %ProgramFiles%\NVIDIA\CUDNN\v*\bin\13.5\x64, including the v9.28 layout. No manual DLL copying or Nsight installation is required.

LOCAL GPU CHECK
After extracting the package and installing the NVIDIA CUDA/cuDNN prerequisites, open CMD in this folder and run:
  FrameForgeInferenceSmokeTest.exe models\\rife49.onnx --cuda
This runs a synthetic 1920x1080 RIFE test using the CUDA provider and reports preprocessing, ONNX Run, reconstruction, and total time. It is a GPU/model benchmark, not a game compatibility or end-to-end latency test.

This build generates RIFE midpoint frames in the FrameForge preview. The experimental DXGI hook is in the separate DXGI-Hook-Experimental folder; its game presentation path is not yet validated for general use.
