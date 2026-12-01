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
Write-Host "This wizard checks the current capture app and the planned AI runtime."
Write-Host "TensorRT is OPTIONAL and is NOT required by the selected no-TensorRT route."

Write-Section "1. NVIDIA GPU and driver"
if (Test-Command "nvidia-smi") {
    nvidia-smi
} else {
    Write-Warning "nvidia-smi was not found. The capture-only app can still build, but NVIDIA GPU inference will not be available."
}

Write-Section "2. CUDA Toolkit (optional for the current capture build)"
$cuda = Test-Command "nvcc"
if ($cuda) {
    nvcc --version
} else {
    Write-Warning "CUDA Toolkit compiler (nvcc) was not found."
    Write-Host "CUDA is not needed to compile the current DirectX 11 capture milestone."
    Write-Host "If you want CUDA development tools, use the official installer:"
    Write-Host "https://developer.nvidia.com/cuda-downloads"
}

Write-Section "3. AI runtime route: ONNX Runtime + DirectML"
Write-Host "Selected fallback: ONNX Runtime DirectML. It supports Windows 10 and NVIDIA DirectX 12 GPUs."
Write-Host "TensorRT approval/download is not required for this route."
$ortCandidates = @()
if ($env:ORT_ROOT) { $ortCandidates += $env:ORT_ROOT }
$ortCandidates += @(
    (Join-Path $PSScriptRoot "onnxruntime-directml"),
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
    Write-Host "ONNX Runtime DirectML is not installed yet (not needed for the current capture-only build)." -ForegroundColor Yellow
    Write-Host "Official C++ / Windows package information:"
    Write-Host "https://onnxruntime.ai/docs/get-started/with-cpp.html"
    Write-Host "Official NuGet package:"
    Write-Host "https://www.nuget.org/packages/Microsoft.ML.OnnxRuntime.DirectML"
}
Write-Host ""
Write-Host "TensorRT check skipped: FrameForge is being moved to an ONNX Runtime backend."

Write-Section "4. Build tools"
$cmakeOk = Test-Command "cmake"
$clOk = Test-Command "cl"
if ($cmakeOk) { cmake --version | Select-Object -First 1 }
else { Write-Warning "CMake was not found in PATH." }
if ($clOk) { Write-Host "MSVC compiler (cl.exe) is available." -ForegroundColor Green }
else { Write-Warning "MSVC compiler is not available in this PowerShell session. Open 'Developer PowerShell for VS 2022'." }

Write-Section "Result"
if ($cmakeOk -and $clOk) {
    Write-Host "Build prerequisites for the current capture app are present." -ForegroundColor Green
    Write-Host "CUDA and ONNX Runtime are optional until their inference integration is added."
} else {
    Write-Host "Build setup is incomplete. Install the missing build tools, then run this wizard again." -ForegroundColor Yellow
}
Write-Host ""
Read-Host "Press Enter to close"
