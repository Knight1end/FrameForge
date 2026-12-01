$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$ortVersion = "1.27.0"
$modelSha256 = "76e4cef9ab42fa7dd4e8f6e4aba47462051e3faa969e4bca6479784fbab0ac6f"
$ortDir = Join-Path $root "onnxruntime-gpu"
$modelDir = Join-Path $root "models"
New-Item -ItemType Directory -Force -Path $modelDir | Out-Null

Write-Host "FrameForge AI dependency setup" -ForegroundColor Cyan
Write-Host "Downloads ONNX Runtime CUDA and the MIT-licensed RIFE 4.9 ONNX model."
Write-Host "CUDA Toolkit 13.x and cuDNN 9.x must already be installed."

$cudaBin = $null
if ($env:CUDA_PATH) {
    $candidate = Join-Path $env:CUDA_PATH "bin"
    if (Test-Path $candidate) { $cudaBin = $candidate }
}
$cudnnBin = $null
$cudnnRoots = @()
if ($env:CUDNN_ROOT) { $cudnnRoots += $env:CUDNN_ROOT }
if ($env:CUDA_PATH) { $cudnnRoots += $env:CUDA_PATH }
foreach ($rootPath in ($cudnnRoots | Select-Object -Unique)) {
    foreach ($candidate in @((Join-Path $rootPath "bin"), (Join-Path $rootPath "bin\x64"))) {
        if (Test-Path (Join-Path $candidate "cudnn64_9.dll")) {
            $cudnnBin = $candidate
            break
        }
    }
    if ($cudnnBin) { break }
}
if (-not $cudaBin) { Write-Warning "CUDA_PATH/bin was not found. Install CUDA Toolkit 13.x first." }
if (-not $cudnnBin) { Write-Warning "cuDNN 9 DLL cudnn64_9.dll was not found. Install cuDNN 9 and set CUDNN_ROOT." }

$ortHeader = Join-Path $ortDir "include\onnxruntime_cxx_api.h"
if (-not (Test-Path $ortHeader) -or -not (Test-Path (Join-Path $ortDir "lib\onnxruntime_providers_cuda.dll"))) {
    $zip = Join-Path $env:TEMP "onnxruntime-win-x64-gpu_cuda13-$ortVersion.zip"
    $url = "https://github.com/microsoft/onnxruntime/releases/download/v$ortVersion/onnxruntime-win-x64-gpu_cuda13-$ortVersion.zip"
    Write-Host "Downloading ONNX Runtime $ortVersion GPU package..."
    Invoke-WebRequest -Uri $url -OutFile $zip
    if (Test-Path $ortDir) { Remove-Item -Recurse -Force $ortDir }
    $extractDir = Join-Path $env:TEMP "ff-ort-extract"
    if (Test-Path $extractDir) { Remove-Item -Recurse -Force $extractDir }
    New-Item -ItemType Directory -Force -Path $extractDir | Out-Null
    Expand-Archive -Path $zip -DestinationPath $extractDir -Force
    $extracted = Get-ChildItem $extractDir -Directory | Select-Object -First 1
    if (-not $extracted) { throw "ONNX Runtime archive did not contain an expected folder." }
    Move-Item $extracted.FullName $ortDir
    Remove-Item $zip -Force
}
if (-not (Test-Path $ortHeader) -or -not (Test-Path (Join-Path $ortDir "lib\onnxruntime.lib")) -or -not (Test-Path (Join-Path $ortDir "lib\onnxruntime_providers_cuda.dll"))) { throw "ONNX Runtime CUDA package is incomplete (headers, import library, or CUDA provider DLL missing)." }
$env:ORT_ROOT = $ortDir
[Environment]::SetEnvironmentVariable("ORT_ROOT", $ortDir, "User")
Write-Host "ONNX Runtime installed to $ortDir" -ForegroundColor Green

$model = Join-Path $modelDir "rife49.onnx"
if (-not (Test-Path $model) -or (Get-FileHash $model -Algorithm SHA256).Hash.ToLowerInvariant() -ne "$modelSha256") {
    Write-Host "Downloading RIFE 4.9 ONNX model (21.5 MB)..."
    Invoke-WebRequest -Uri "https://huggingface.co/edgetools/rife/resolve/main/rife49.onnx" -OutFile "$model"
}
$actual = (Get-FileHash $model -Algorithm SHA256).Hash.ToLowerInvariant()
if ($actual -ne "$modelSha256") {
    Remove-Item $model -Force
    throw "RIFE model SHA-256 mismatch. Expected $modelSha256 but received $actual"
}
Write-Host "RIFE model verified (SHA-256 $modelSha256)." -ForegroundColor Green

# Persist runtime search paths for launching FrameForge later from Explorer.
$userPath = [Environment]::GetEnvironmentVariable("Path", "User")
$pathItems = @()
if ($userPath) { $pathItems += $userPath -split ";" }
foreach ($runtimeBin in @($cudaBin, $cudnnBin)) {
    if ($runtimeBin -and $pathItems -notcontains $runtimeBin) { $pathItems += $runtimeBin }
}
if ($pathItems.Count -gt 0) {
    [Environment]::SetEnvironmentVariable("Path", ($pathItems -join ";"), "User")
    $env:Path = ($pathItems -join ";") + ";" + $env:Path
}
Write-Host ""
Write-Host "Next: ensure CUDA 13.x and cuDNN 9.x DLLs are available on PATH."
Write-Host "Then rebuild: cmake -S . -B build -A x64 ; cmake --build build --config Release"
Write-Host "The CUDA provider will not silently fall back to CPU."
Read-Host "Press Enter to close"
