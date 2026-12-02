$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$ortVersion = "1.32.0"
$ortPackageSha256 = "485c1af4e5719d7336c2f1cdf6d3342a3fcec88d3bad9621e33a283fff77c4c7"
$modelSha256 = "76e4cef9ab42fa7dd4e8f6e4aba47462051e3faa969e4bca6479784fbab0ac6f"
$ortDir = Join-Path $root "onnxruntime-gpu"
$modelDir = Join-Path $root "models"
New-Item -ItemType Directory -Force -Path $modelDir | Out-Null

Write-Host "FrameForge AI dependency setup" -ForegroundColor Cyan
Write-Host "Downloads ONNX Runtime 1.32 CUDA 13 and the MIT-licensed RIFE 4.9 ONNX model."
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
    foreach ($candidate in @($rootPath, (Join-Path $rootPath "bin\13.5\x64"))) {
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
$ortLib = Join-Path $ortDir "lib\onnxruntime.lib"
$cudaProvider = Join-Path $ortDir "lib\onnxruntime_providers_cuda.dll"
if (-not (Test-Path $ortHeader) -or -not (Test-Path $ortLib) -or -not (Test-Path $cudaProvider)) {
    $package = Join-Path $env:TEMP "microsoft.ml.onnxruntime.gpu.windows.$ortVersion.nupkg"
    $packageUrl = "https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime.gpu.windows/$ortVersion/microsoft.ml.onnxruntime.gpu.windows.$ortVersion.nupkg"
    Write-Host "Downloading official ONNX Runtime GPU Windows NuGet package..."
    Invoke-WebRequest -Uri $packageUrl -OutFile $package
    $actualPackageHash = (Get-FileHash $package -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($actualPackageHash -ne $ortPackageSha256) {
        Remove-Item $package -Force
        throw "ONNX Runtime package SHA-256 mismatch. Expected $ortPackageSha256 but received $actualPackageHash"
    }

    $stage = Join-Path $env:TEMP "frameforge-ort-stage"
    if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
    $unpacked = Join-Path $stage "package"
    New-Item -ItemType Directory -Force -Path $unpacked | Out-Null
    # NuGet packages use the .nupkg extension; Expand-Archive expects a ZIP extension.
    $archive = "$package.zip"
    Copy-Item $package $archive -Force
    Expand-Archive -Path $archive -DestinationPath $unpacked -Force
    Remove-Item $package,$archive -Force

    $headerRoot = Join-Path $unpacked "buildTransitive\native\include"
    if (-not (Test-Path $headerRoot)) { $headerRoot = Join-Path $unpacked "build\native\include" }
    $nativeRoot = Join-Path $unpacked "runtimes\win-x64\native"
    if (-not (Test-Path $headerRoot) -or -not (Test-Path $nativeRoot)) {
        throw "NuGet package layout did not contain expected native headers and win-x64 runtime files."
    }

    $stageSdk = Join-Path $stage "sdk"
    $includeDir = Join-Path $stageSdk "include"
    $libDir = Join-Path $stageSdk "lib"
    New-Item -ItemType Directory -Force -Path $includeDir,$libDir | Out-Null
    Get-ChildItem $headerRoot -Filter "*.h" -File -Recurse | ForEach-Object {
        $relative = $_.FullName.Substring($headerRoot.Length).TrimStart('\','/')
        $destination = Join-Path $includeDir $relative
        New-Item -ItemType Directory -Force -Path (Split-Path $destination) | Out-Null
        Copy-Item $_.FullName $destination -Force
    }
    # Also flatten public headers to the include root for CMake and the source includes.
    Get-ChildItem $headerRoot -Filter "*.h" -File -Recurse | Copy-Item -Destination $includeDir -Force
    $cudaFactoryHeader = Get-ChildItem $headerRoot -Filter "cuda_provider_factory.h" -File -Recurse | Select-Object -First 1
    if ($cudaFactoryHeader -and -not (Test-Path (Join-Path $includeDir "cuda_provider_factory.h"))) {
        Copy-Item $cudaFactoryHeader.FullName (Join-Path $includeDir "cuda_provider_factory.h") -Force
    }
    Copy-Item (Join-Path $nativeRoot "*") $libDir -Recurse -Force
    foreach ($requiredFile in @("onnxruntime.lib", "onnxruntime.dll", "onnxruntime_providers_cuda.dll")) {
        if (-not (Test-Path (Join-Path $libDir $requiredFile))) {
            $foundFile = Get-ChildItem $unpacked -Filter $requiredFile -File -Recurse | Select-Object -First 1
            if ($foundFile) { Copy-Item $foundFile.FullName (Join-Path $libDir $requiredFile) -Force }
        }
    }
    Get-ChildItem $unpacked -File | Where-Object { $_.Name -match "^(LICENSE|ThirdPartyNotices)" } | Copy-Item -Destination $stageSdk -Force
    $missing = @("onnxruntime.lib", "onnxruntime.dll", "onnxruntime_providers_cuda.dll") | Where-Object { -not (Test-Path (Join-Path $libDir $_)) }
    if ($missing.Count -gt 0) {
        throw "NuGet package staging missing: $($missing -join ', '). Native package contents: $((Get-ChildItem $unpacked -File -Recurse | Select-Object -ExpandProperty FullName) -join '; ')"
    }

    if (Test-Path $ortDir) { Remove-Item $ortDir -Recurse -Force }
    Move-Item $stageSdk $ortDir
    Remove-Item $stage -Recurse -Force
}
if (-not (Test-Path $ortHeader) -or -not (Test-Path $ortLib) -or -not (Test-Path $cudaProvider)) {
    $libFiles = (Get-ChildItem (Join-Path $ortDir "lib") -File -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name) -join ", "
    throw "ONNX Runtime CUDA SDK incomplete. header=$([bool](Test-Path $ortHeader)); importLib=$([bool](Test-Path $ortLib)); cudaProvider=$([bool](Test-Path $cudaProvider)); staged lib files: $libFiles"
}
$env:ORT_ROOT = $ortDir
[Environment]::SetEnvironmentVariable("ORT_ROOT", $ortDir, "User")
Write-Host "ONNX Runtime CUDA SDK installed to $ortDir" -ForegroundColor Green

$model = Join-Path $modelDir "rife49.onnx"
if (-not (Test-Path $model) -or (Get-FileHash $model -Algorithm SHA256).Hash.ToLowerInvariant() -ne $modelSha256) {
    Write-Host "Downloading RIFE 4.9 ONNX model (21.5 MB)..."
    Invoke-WebRequest -Uri "https://huggingface.co/edgetools/rife/resolve/main/rife49.onnx" -OutFile $model
}
$actualModelHash = (Get-FileHash $model -Algorithm SHA256).Hash.ToLowerInvariant()
if ($actualModelHash -ne $modelSha256) {
    Remove-Item $model -Force
    throw "RIFE model SHA-256 mismatch. Expected $modelSha256 but received $actualModelHash"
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
Write-Host "The CUDA provider must register successfully; FrameForge will report an error rather than use a CPU-only session."
if (-not $env:CI) { Read-Host "Press Enter to close" }
