$ErrorActionPreference = "Continue"
$Host.UI.RawUI.WindowTitle = "FrameForge - Dependency Setup"

function Write-Section($message) {
    Write-Host ""
    Write-Host "=== $message ===" -ForegroundColor Cyan
}
function Test-Command($name) {
    return [bool](Get-Command $name -ErrorAction SilentlyContinue)
}

Write-Host "FRAMEFORGE SETUP" -ForegroundColor Green
Write-Host "TensorRT is NOT required. The primary AI route is ONNX Runtime CUDA."
Write-Host "RIFE inference uses ONNX Runtime CUDA when installed. Run Setup-AI.bat to download the runtime and model."

Write-Section "1. NVIDIA GPU and driver"
if (Test-Command "nvidia-smi") {
    nvidia-smi
} else {
    Write-Warning "nvidia-smi was not found. Check that the NVIDIA driver is installed."
}

Write-Section "2. CUDA Toolkit"
$cudaRoot = $env:CUDA_PATH
$nvcc = Get-Command "nvcc" -ErrorAction SilentlyContinue
if ($nvcc) {
    nvcc --version
} elseif ($cudaRoot -and (Test-Path (Join-Path $cudaRoot "bin\nvcc.exe"))) {
    & (Join-Path $cudaRoot "bin\nvcc.exe") --version
} else {
    Write-Warning "CUDA Toolkit compiler (nvcc) was not found."
    Write-Host "Install CUDA Toolkit from https://developer.nvidia.com/cuda-downloads"
}
if ($cudaRoot) {
    Write-Host "CUDA_PATH: $cudaRoot"
} else {
    Write-Warning "CUDA_PATH is not set in this PowerShell session. Reopen the terminal after installation."
}

Write-Section "3. cuDNN 9 (required for ONNX Runtime CUDA)"
$cudnnRoots = @()
if ($env:CUDNN_ROOT) { $cudnnRoots += $env:CUDNN_ROOT }
if ($cudaRoot) { $cudnnRoots += $cudaRoot }
$cudnnFound = $false
foreach ($root in ($cudnnRoots | Select-Object -Unique)) {
    $header = Join-Path $root "include\cudnn_version.h"
    $dll = Join-Path $root "bin\cudnn64_9.dll"
    if (-not (Test-Path $dll)) { $dll = Join-Path $root "bin\x64\cudnn64_9.dll" }
    if ((Test-Path $header) -and (Test-Path $dll)) {
        Write-Host "cuDNN 9 found under: $root" -ForegroundColor Green
        $cudnnFound = $true
        break
    }
}
if (-not $cudnnFound) {
    Write-Warning "cuDNN 9 was not detected. ONNX Runtime CUDA inference will need cuDNN 9 DLLs."
    Write-Host "Official NVIDIA cuDNN downloads: https://developer.nvidia.com/cudnn"
    Write-Host "Use a cuDNN 9 build compatible with CUDA 13.x. Set CUDNN_ROOT if extracted separately."
}

Write-Section "4. ONNX Runtime (no TensorRT)"
Write-Host "AI setup pins ONNX Runtime 1.32.0 GPU Windows NuGet package built for CUDA 13 and cuDNN 9."
Write-Host "CUDA 13.0+ packages are compatible with CUDA 13.5; cuDNN major version must match."
Write-Host "Official compatibility table: https://onnxruntime.ai/docs/execution-providers/CUDA-ExecutionProvider.html"
Write-Host "Official NuGet package: https://www.nuget.org/packages/Microsoft.ML.OnnxRuntime.Gpu"
Write-Host "DirectML (possible future alternative; not wired into the current inference path): https://www.nuget.org/packages/Microsoft.ML.OnnxRuntime.DirectML"
$ortCandidates = @()
if ($env:ORT_ROOT) { $ortCandidates += $env:ORT_ROOT }
$ortCandidates += @(
    (Join-Path $PSScriptRoot "onnxruntime-gpu"),
    (Join-Path $PSScriptRoot "onnxruntime")
)
$ortRoot = $null
foreach ($candidate in ($ortCandidates | Select-Object -Unique)) {
    if ($candidate -and
        (Test-Path (Join-Path $candidate "include\onnxruntime_cxx_api.h")) -and
        ((Test-Path (Join-Path $candidate "lib\onnxruntime.lib")) -or
         (Test-Path (Join-Path $candidate "runtimes\win-x64\native\onnxruntime.dll")))) {
        $ortRoot = (Resolve-Path $candidate).Path
        break
    }
}
if ($ortRoot) {
    Write-Host "ONNX Runtime files found: $ortRoot" -ForegroundColor Green
} else {
    Write-Host "ONNX Runtime is not installed yet. Capture works without it; RIFE AI preview requires Setup-AI.bat." -ForegroundColor Yellow
}

Write-Section "5. Build tools"
$cmakeOk = Test-Command "cmake"
$clOk = Test-Command "cl"
if ($cmakeOk) { cmake --version | Select-Object -First 1 }
else { Write-Warning "CMake was not found in PATH." }
if ($clOk) { Write-Host "MSVC compiler (cl.exe) is available." -ForegroundColor Green }
else { Write-Warning "MSVC compiler is not available in this PowerShell session. Open 'Developer PowerShell for VS 2022'." }

Write-Section "Result"
if ($cmakeOk -and $clOk) {
    Write-Host "Build prerequisites for the capture and preview app are present." -ForegroundColor Green
    Write-Host "AI inference dependencies are installed separately with Setup-AI.bat."
} else {
    Write-Host "Build setup is incomplete. Install the missing build tools, then run this wizard again." -ForegroundColor Yellow
}
Write-Host ""
Read-Host "Press Enter to close"
