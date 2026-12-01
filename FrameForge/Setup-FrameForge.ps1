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
Write-Host "This wizard checks your PC and opens official NVIDIA download pages when needed."
Write-Host "It will NOT silently install drivers or accept third-party licences."

Write-Section "1. NVIDIA GPU and driver"
if (Test-Command "nvidia-smi") {
    nvidia-smi
} else {
    Write-Warning "nvidia-smi was not found. Install/update the NVIDIA Game Ready or Studio driver first."
    Start-Process "https://www.nvidia.com/Download/index.aspx"
}

Write-Section "2. CUDA Toolkit"
$cuda = Test-Command "nvcc"
if ($cuda) {
    nvcc --version
} else {
    Write-Warning "CUDA Toolkit compiler (nvcc) was not found."
    Write-Host "Opening NVIDIA's official CUDA Toolkit download page..."
    Start-Process "https://developer.nvidia.com/cuda-downloads"
    Write-Host "Install the Windows x86_64 version, then close and reopen this wizard."
}

Write-Section "3. TensorRT SDK"
$trtCandidates = @()
if ($env:TENSORRT_ROOT) { $trtCandidates += $env:TENSORRT_ROOT }
$trtCandidates += @(
    (Join-Path $PSScriptRoot "TensorRT"),
    (Join-Path $PSScriptRoot "TensorRT-10"),
    "C:\TensorRT",
    "C:\TensorRT-10",
    "C:\Program Files\TensorRT"
)
$trtRoot = $null
foreach ($candidate in ($trtCandidates | Select-Object -Unique)) {
    if ($candidate -and (Test-Path (Join-Path $candidate "include\NvInfer.h"))) {
        $trtRoot = (Resolve-Path $candidate).Path
        break
    }
}
if ($trtRoot) {
    Write-Host "TensorRT headers found: $trtRoot" -ForegroundColor Green
    $libFound = (Test-Path (Join-Path $trtRoot "lib\nvinfer_10.lib")) -or
                (Test-Path (Join-Path $trtRoot "lib\x64\nvinfer_10.lib")) -or
                (Test-Path (Join-Path $trtRoot "lib\nvinfer.lib")) -or
                (Test-Path (Join-Path $trtRoot "lib\x64\nvinfer.lib"))
    if ($libFound) {
        Write-Host "TensorRT library files found." -ForegroundColor Green
    } else {
        Write-Warning "Headers found, but expected TensorRT .lib files were not found in lib or lib\x64."
    }
} else {
    Write-Warning "TensorRT SDK was not found."
    Write-Host "Opening NVIDIA's official TensorRT download page..."
    Start-Process "https://developer.nvidia.com/tensorrt"
    Write-Host "Download the Windows ZIP matching the CUDA version supported by the project."
    Write-Host "Extract it into a folder named TensorRT beside this script, or set TENSORRT_ROOT."
}

Write-Section "4. Build tools"
$cmakeOk = Test-Command "cmake"
$clOk = Test-Command "cl"
if ($cmakeOk) { cmake --version | Select-Object -First 1 }
else { Write-Warning "CMake was not found in PATH." }
if ($clOk) { Write-Host "MSVC compiler (cl.exe) is available." -ForegroundColor Green }
else { Write-Warning "MSVC compiler is not available in this PowerShell session. Open 'Developer PowerShell for VS 2022'." }

Write-Section "Result"
if ($cuda -and $trtRoot -and $cmakeOk -and $clOk) {
    Write-Host "CUDA, TensorRT, CMake and MSVC checks passed." -ForegroundColor Green
    Write-Host "This confirms dependencies are present; it does not yet mean frame generation is integrated or working."
} else {
    Write-Host "Setup is incomplete. Follow the messages above, then run Setup-FrameForge.bat again." -ForegroundColor Yellow
}
Write-Host ""
Read-Host "Press Enter to close"
