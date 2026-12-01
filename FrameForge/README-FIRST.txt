FrameForge 0.4.0 - Windows x64 AI preview

QUICK START
1. Install the current NVIDIA driver for your GeForce RTX GPU.
2. Install CUDA Toolkit 13.x.
3. Install cuDNN 9.x built for CUDA 13.x.
4. Extract this package completely into a normal folder.
5. Run Launch-FrameForge.bat.

INCLUDED
- FrameForge.exe
- RIFE 4.9 ONNX interpolation model
- ONNX Runtime CUDA provider/runtime DLLs
- RIFE and ONNX Runtime licence notices

NOT INCLUDED
CUDA Toolkit and cuDNN are NVIDIA prerequisites and are not bundled. The NVIDIA display driver by itself is not sufficient for the ONNX Runtime CUDA provider. TensorRT is not required.

PATH SETUP
The launcher automatically adds %CUDA_PATH%\bin and %CUDNN_ROOT%\bin (or bin\x64) for that launch. If CUDA_PATH is not set, add your CUDA Toolkit 13.x bin folder to PATH. If cuDNN is extracted separately, set CUDNN_ROOT to the folder containing its include and bin folders.

This build generates RIFE midpoint frames in the FrameForge preview. It does not insert generated frames into games or increase in-game FPS yet.
