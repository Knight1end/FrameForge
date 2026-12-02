#include "Capture.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <utility>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

namespace {
template <typename T>
void SafeRelease(T*& value) {
    if (value) {
        value->Release();
        value = nullptr;
    }
}

void SetThreadError(std::mutex& mutex, std::wstring& target, const wchar_t* message) {
    std::lock_guard lock(mutex);
    target = message;
}

std::uint8_t To8Bit(std::uint32_t value, std::uint32_t maxValue) {
    return static_cast<std::uint8_t>((value * 255u + maxValue / 2u) / maxValue);
}

// Desktop Duplication can report compositor refreshes that repeat the same
// game image (for example a 30 FPS game on a 60 Hz desktop). Hash a 2x2 pixel
// grid so duplicate images do not inflate capture FPS or waste RIFE inference.
std::uint64_t HashFrameGrid(const std::vector<std::uint8_t>& bgra, int width, int height) {
    std::uint64_t hash = 1469598103934665603ull;
    for (int y = 0; y < height; y += 2) {
        const auto* row = bgra.data() + static_cast<size_t>(y) * width * 4;
        for (int x = 0; x < width; x += 2) {
            const std::uint32_t pixel =
                static_cast<std::uint32_t>(row[x * 4 + 0]) |
                (static_cast<std::uint32_t>(row[x * 4 + 1]) << 8) |
                (static_cast<std::uint32_t>(row[x * 4 + 2]) << 16);
            hash ^= pixel;
            hash *= 1099511628211ull;
        }
    }
    return hash;
}
}

CaptureSession::~CaptureSession() {
    Stop();
}

bool CaptureSession::Start(HWND targetWindow) {
    Stop();
    if (!IsWindow(targetWindow)) {
        std::lock_guard lock(errorMutex_);
        error_ = L"The selected game window is no longer available.";
        return false;
    }

    {
        std::lock_guard lock(frameMutex_);
        latestFrame_ = {};
        nextSequence_ = 0;
    }
    {
        std::lock_guard lock(errorMutex_);
        error_.clear();
    }

    running_ = true;
    worker_ = std::thread(&CaptureSession::Run, this, targetWindow);
    return true;
}

void CaptureSession::Stop() {
    running_ = false;
    if (worker_.joinable())
        worker_.join();
    {
        std::lock_guard lock(frameMutex_);
        SafeRelease(latestGpuFrame_);
        latestGpuSequence_ = 0;
    }
}

bool CaptureSession::GetLatestFrame(CaptureFrame& frame) {
    std::lock_guard lock(frameMutex_);
    if (latestFrame_.bgra.empty())
        return false;
    frame = latestFrame_;
    return true;
}

bool CaptureSession::GetLatestGpuTexture(ID3D11Texture2D** texture,
    std::uint64_t* sequence, ID3D11Device** device) {
    if (!texture) return false;
    *texture = nullptr;
    if (device) *device = nullptr;

    std::lock_guard lock(frameMutex_);
    if (!latestGpuFrame_) return false;

    // Return the texture and its actual owning device. A downstream CUDA/D3D
    // consumer must use this device rather than silently creating a second one.
    if (device) {
        latestGpuFrame_->GetDevice(device);
        if (!*device) return false;
    }
    latestGpuFrame_->AddRef();
    *texture = latestGpuFrame_;
    if (sequence) *sequence = latestGpuSequence_;
    return true;
}

std::wstring CaptureSession::GetError() {
    std::lock_guard lock(errorMutex_);
    return error_;
}

void CaptureSession::Run(HWND targetWindow) {
    IDXGIFactory1* factory = nullptr;
    IDXGIAdapter1* adapter = nullptr;
    IDXGIOutput* output = nullptr;
    IDXGIOutput1* output1 = nullptr;
    IDXGIOutputDuplication* duplication = nullptr;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    ID3D11Texture2D* staging = nullptr;
    std::uint64_t lastContentHash = 0;
    bool haveContentHash = false;

    auto fail = [&](const wchar_t* message) {
        SetThreadError(errorMutex_, error_, message);
        running_ = false;
    };

    HMONITOR targetMonitor = MonitorFromWindow(targetWindow, MONITOR_DEFAULTTONEAREST);
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1),
        reinterpret_cast<void**>(&factory)))) {
        fail(L"Could not create the DXGI factory.");
        goto cleanup;
    }

    for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
        for (UINT o = 0; adapter->EnumOutputs(o, &output) != DXGI_ERROR_NOT_FOUND; ++o) {
            DXGI_OUTPUT_DESC outputDesc{};
            if (SUCCEEDED(output->GetDesc(&outputDesc)) && outputDesc.Monitor == targetMonitor)
                break;
            SafeRelease(output);
        }
        if (output) break;
        SafeRelease(adapter);
    }

    if (!adapter || !output) {
        fail(L"Could not find the display containing the selected game.");
        goto cleanup;
    }

    {
        D3D_FEATURE_LEVEL featureLevel{};
        const D3D_FEATURE_LEVEL levels[] = {
            D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0
        };
        HRESULT hr = D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, ARRAYSIZE(levels),
            D3D11_SDK_VERSION, &device, &featureLevel, &context);
        if (FAILED(hr)) {
            fail(L"Could not create the Direct3D 11 device.");
            goto cleanup;
        }
    }

    if (FAILED(output->QueryInterface(__uuidof(IDXGIOutput1),
        reinterpret_cast<void**>(&output1))) ||
        FAILED(output1->DuplicateOutput(device, &duplication))) {
        fail(L"Desktop Duplication could not start. Try windowed or borderless mode.");
        goto cleanup;
    }

    while (running_ && IsWindow(targetWindow)) {
        DXGI_OUTDUPL_FRAME_INFO frameInfo{};
        IDXGIResource* desktopResource = nullptr;
        HRESULT hr = duplication->AcquireNextFrame(100, &frameInfo, &desktopResource);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT)
            continue;
        if (hr == DXGI_ERROR_ACCESS_LOST) {
            fail(L"Display capture was interrupted. Stop and start capture again.");
            break;
        }
        if (FAILED(hr)) {
            fail(L"Failed while acquiring a desktop frame.");
            break;
        }

        // Ignore cursor-only updates: they are not newly presented game images.
        if (frameInfo.LastPresentTime.QuadPart == 0) {
            duplication->ReleaseFrame();
            continue;
        }

        ID3D11Texture2D* desktopTexture = nullptr;
        hr = desktopResource->QueryInterface(__uuidof(ID3D11Texture2D),
            reinterpret_cast<void**>(&desktopTexture));
        SafeRelease(desktopResource);
        if (FAILED(hr) || !desktopTexture) {
            duplication->ReleaseFrame();
            fail(L"Could not access the captured desktop image.");
            break;
        }

        D3D11_TEXTURE2D_DESC desc{};
        desktopTexture->GetDesc(&desc);
        if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM &&
            desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM &&
            desc.Format != DXGI_FORMAT_R10G10B10A2_UNORM) {
            SafeRelease(desktopTexture);
            duplication->ReleaseFrame();
            fail(L"Unsupported desktop pixel format. FrameForge supports BGRA8, RGBA8 and RGB10A2.");
            break;
        }

        // Capture the client area rather than the outer window rectangle:
        // this excludes the title bar and non-client borders from the game image.
        RECT clientRect{};
        if (!GetClientRect(targetWindow, &clientRect)) {
            SafeRelease(desktopTexture);
            duplication->ReleaseFrame();
            fail(L"Could not read the selected game client area.");
            break;
        }
        POINT clientTopLeft{ clientRect.left, clientRect.top };
        POINT clientBottomRight{ clientRect.right, clientRect.bottom };
        if (!ClientToScreen(targetWindow, &clientTopLeft) ||
            !ClientToScreen(targetWindow, &clientBottomRight)) {
            SafeRelease(desktopTexture);
            duplication->ReleaseFrame();
            fail(L"Could not convert the game client area to screen coordinates.");
            break;
        }

        DXGI_OUTPUT_DESC outputDesc{};
        output->GetDesc(&outputDesc);
        const RECT desktopRect = outputDesc.DesktopCoordinates;
        const int left = std::clamp(clientTopLeft.x - desktopRect.left, 0L,
                                    static_cast<LONG>(desc.Width));
        const int top = std::clamp(clientTopLeft.y - desktopRect.top, 0L,
                                   static_cast<LONG>(desc.Height));
        const int right = std::clamp(clientBottomRight.x - desktopRect.left, 0L,
                                     static_cast<LONG>(desc.Width));
        const int bottom = std::clamp(clientBottomRight.y - desktopRect.top, 0L,
                                      static_cast<LONG>(desc.Height));

        if (right > left && bottom > top) {
            const UINT cropWidth = static_cast<UINT>(right - left);
            const UINT cropHeight = static_cast<UINT>(bottom - top);
            const D3D11_BOX cropBox{
                static_cast<UINT>(left), static_cast<UINT>(top), 0,
                static_cast<UINT>(right), static_cast<UINT>(bottom), 1
            };

            // Read back only the selected game client crop, not the entire monitor.
            // This reduces PCIe/readback traffic substantially for small game windows.
            bool recreateStaging = (staging == nullptr);
            if (staging) {
                D3D11_TEXTURE2D_DESC stagingDesc{};
                staging->GetDesc(&stagingDesc);
                recreateStaging = stagingDesc.Width != cropWidth ||
                    stagingDesc.Height != cropHeight || stagingDesc.Format != desc.Format;
            }
            if (recreateStaging) {
                SafeRelease(staging);
                D3D11_TEXTURE2D_DESC stagingDesc = desc;
                stagingDesc.Width = cropWidth;
                stagingDesc.Height = cropHeight;
                stagingDesc.Usage = D3D11_USAGE_STAGING;
                stagingDesc.BindFlags = 0;
                stagingDesc.MiscFlags = 0;
                stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                if (FAILED(device->CreateTexture2D(&stagingDesc, nullptr, &staging))) {
                    SafeRelease(desktopTexture);
                    duplication->ReleaseFrame();
                    fail(L"Could not create the cropped CPU-readable capture surface.");
                    break;
                }
            }
            context->CopySubresourceRegion(staging, 0, 0, 0, 0,
                desktopTexture, 0, &cropBox);

            // Prepare a GPU-resident crop, but publish it only after the CPU map
            // succeeds so both capture paths share the same committed frame sequence.
            ID3D11Texture2D* gpuCrop = nullptr;
            if (desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM) {
                D3D11_TEXTURE2D_DESC gpuDesc{};
                gpuDesc.Width = static_cast<UINT>(right - left);
                gpuDesc.Height = static_cast<UINT>(bottom - top);
                gpuDesc.MipLevels = 1;
                gpuDesc.ArraySize = 1;
                gpuDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                gpuDesc.SampleDesc.Count = 1;
                gpuDesc.Usage = D3D11_USAGE_DEFAULT;
                gpuDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                if (SUCCEEDED(device->CreateTexture2D(&gpuDesc, nullptr, &gpuCrop))) {
                    context->CopySubresourceRegion(gpuCrop, 0, 0, 0, 0,
                        desktopTexture, 0, &cropBox);
                }
            }

            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
                CaptureFrame frame;
                frame.width = right - left;
                frame.height = bottom - top;
                frame.bgra.resize(static_cast<size_t>(frame.width) * frame.height * 4);
                const auto* source = static_cast<const std::uint8_t*>(mapped.pData);
                for (int y = 0; y < frame.height; ++y) {
                    const auto* srcRow = source +
                        static_cast<size_t>(y) * mapped.RowPitch;
                    auto* dstRow = frame.bgra.data() +
                        static_cast<size_t>(y) * frame.width * 4;

                    if (desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM) {
                        std::copy_n(srcRow, static_cast<size_t>(frame.width) * 4, dstRow);
                    } else if (desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM) {
                        for (int x = 0; x < frame.width; ++x) {
                            dstRow[x * 4 + 0] = srcRow[x * 4 + 2];
                            dstRow[x * 4 + 1] = srcRow[x * 4 + 1];
                            dstRow[x * 4 + 2] = srcRow[x * 4 + 0];
                            dstRow[x * 4 + 3] = 255;
                        }
                    } else {
                        const auto* src32 = reinterpret_cast<const std::uint32_t*>(srcRow);
                        for (int x = 0; x < frame.width; ++x) {
                            const std::uint32_t pixel = src32[x];
                            const std::uint32_t red = pixel & 0x3FFu;
                            const std::uint32_t green = (pixel >> 10) & 0x3FFu;
                            const std::uint32_t blue = (pixel >> 20) & 0x3FFu;
                            dstRow[x * 4 + 0] = To8Bit(blue, 1023u);
                            dstRow[x * 4 + 1] = To8Bit(green, 1023u);
                            dstRow[x * 4 + 2] = To8Bit(red, 1023u);
                            dstRow[x * 4 + 3] = 255;
                        }
                    }
                }
                context->Unmap(staging, 0);
                const std::uint64_t contentHash =
                    HashFrameGrid(frame.bgra, frame.width, frame.height);
                if (!haveContentHash || contentHash != lastContentHash) {
                    lastContentHash = contentHash;
                    haveContentHash = true;
                    std::lock_guard lock(frameMutex_);
                    frame.sequence = ++nextSequence_;
                    frame.captureTimestampNs = static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::steady_clock::now().time_since_epoch()).count());
                    latestFrame_ = std::move(frame);
                    SafeRelease(latestGpuFrame_);
                    latestGpuFrame_ = gpuCrop;
                    if (latestGpuFrame_) {
                        latestGpuFrame_->AddRef();
                        latestGpuSequence_ = nextSequence_;
                    } else {
                        latestGpuSequence_ = 0;
                    }
                }
            } else {
                // Do not leave an older GPU texture visible when this frame's
                // CPU-readable copy failed; consumers must never pair mismatched frames.
                std::lock_guard lock(frameMutex_);
                SafeRelease(latestGpuFrame_);
                latestGpuSequence_ = 0;
            }
            SafeRelease(gpuCrop);
        } else {
            std::lock_guard lock(frameMutex_);
            SafeRelease(latestGpuFrame_);
            latestGpuSequence_ = 0;
        }

        SafeRelease(desktopTexture);
        duplication->ReleaseFrame();
    }

    if (running_ && !IsWindow(targetWindow))
        fail(L"The selected game window was closed.");

cleanup:
    SafeRelease(staging);
    SafeRelease(duplication);
    SafeRelease(output1);
    SafeRelease(output);
    SafeRelease(adapter);
    SafeRelease(context);
    SafeRelease(device);
    SafeRelease(factory);
    running_ = false;
}
