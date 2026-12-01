@echo off
setlocal
cd /d "%~dp0"

rem Add standard CUDA Toolkit and cuDNN locations for this launch only.
if defined CUDA_PATH if exist "%CUDA_PATH%\bin" set "PATH=%CUDA_PATH%\bin;%PATH%"
if defined CUDNN_ROOT if exist "%CUDNN_ROOT%\bin" set "PATH=%CUDNN_ROOT%\bin;%PATH%"
if defined CUDNN_ROOT if exist "%CUDNN_ROOT%\bin\x64" set "PATH=%CUDNN_ROOT%\bin\x64;%PATH%"

where cudart64_13.dll >nul 2>nul || goto :missing_cuda
where cublas64_13.dll >nul 2>nul || goto :missing_cuda
where cudnn64_9.dll >nul 2>nul || goto :missing_cudnn

if not exist "onnxruntime_providers_cuda.dll" (
  echo Missing ONNX Runtime CUDA provider DLL. Re-extract the complete package.
  pause
  exit /b 2
)
if not exist "models\rife49.onnx" (
  echo Missing RIFE model: models\rife49.onnx
  pause
  exit /b 2
)

start "" "%~dp0FrameForge.exe"
exit /b 0

:missing_cuda
echo CUDA 13 runtime DLLs were not found.
echo Install CUDA Toolkit 13.x and ensure CUDA_PATH is set, or add its bin folder to PATH.
echo The NVIDIA display driver alone is not the CUDA Toolkit.
pause
exit /b 3

:missing_cudnn
echo cuDNN 9 runtime DLL cudnn64_9.dll was not found.
echo Install cuDNN 9 for CUDA 13.x and set CUDNN_ROOT to its extracted folder.
pause
exit /b 4
