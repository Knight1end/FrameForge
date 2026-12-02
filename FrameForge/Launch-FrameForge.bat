@echo off
setlocal
cd /d "%~dp0"

rem Add CUDA Toolkit runtime folders for this launch only.
if defined CUDA_PATH (
  if exist "%CUDA_PATH%\bin" set "PATH=%CUDA_PATH%\bin;%PATH%"
  if exist "%CUDA_PATH%\bin\x64" set "PATH=%CUDA_PATH%\bin\x64;%PATH%"
)

rem Support a user-provided cuDNN root (the folder containing bin).
if defined CUDNN_ROOT (
  if exist "%CUDNN_ROOT%\bin" set "PATH=%CUDNN_ROOT%\bin;%PATH%"
  if exist "%CUDNN_ROOT%\bin\x64" set "PATH=%CUDNN_ROOT%\bin\x64;%PATH%"
  if exist "%CUDNN_ROOT%\bin\13.5\x64" set "PATH=%CUDNN_ROOT%\bin\13.5\x64;%PATH%"
)

rem Auto-detect NVIDIA's standard cuDNN installer layout, including v9.28.
for /d %%V in ("%ProgramFiles%\NVIDIA\CUDNN\v*") do (
  if exist "%%~fV\bin\13.5\x64\cudnn64_9.dll" set "PATH=%%~fV\bin\13.5\x64;%PATH%"
  if exist "%%~fV\bin\13.5\x64\cudnn64_9.dll" set "CUDNN_FOUND=1"
)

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

if exist "%~dp0build\Release\FrameForge.exe" (
  set "APP_DIR=%~dp0build\Release"
) else (
  set "APP_DIR=%~dp0"
)
if not exist "%APP_DIR%\FrameForge.exe" (
  echo FrameForge.exe was not found. Build the project or extract the release package.
  pause
  exit /b 5
)
if not exist "%APP_DIR%\onnxruntime_providers_cuda.dll" (
  echo Missing ONNX Runtime CUDA provider DLL in "%APP_DIR%".
  pause
  exit /b 2
)
if not exist "%APP_DIR%\models\rife49.onnx" (
  echo Missing RIFE model in "%APP_DIR%\models". Run Setup-AI.bat and rebuild.
  pause
  exit /b 2
)
start "" "%APP_DIR%\FrameForge.exe"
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
echo The launcher also checks the standard NVIDIA CUDNN installation folder.
pause
exit /b 4
