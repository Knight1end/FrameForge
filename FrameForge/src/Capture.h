#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct ID3D11Texture2D;
struct ID3D11Device;

struct CaptureFrame {
    int width = 0;
    int height = 0;
    std::uint64_t sequence = 0;
    // Steady-clock timestamp taken after the CPU preview copy completes.
    std::uint64_t captureTimestampNs = 0;
    std::uint64_t sourceFirstSequence = 0;
    std::uint64_t sourceSecondSequence = 0;
    std::vector<std::uint8_t> bgra;
};

class CaptureSession {
public:
    CaptureSession() = default;
    ~CaptureSession();
    CaptureSession(const CaptureSession&) = delete;
    CaptureSession& operator=(const CaptureSession&) = delete;

    bool Start(HWND targetWindow);
    void Stop();
    bool GetLatestFrame(CaptureFrame& frame);
    // Returns an AddRef'd GPU-resident BGRA8 texture and, optionally, its owning D3D11 device.
    // The caller must Release() both returned COM interfaces. The device is the exact device
    // that created the texture, which is required for safe D3D11/CUDA interop.
    // Returns false when no compatible frame is available.
    bool GetLatestGpuTexture(ID3D11Texture2D** texture,
        std::uint64_t* sequence = nullptr, ID3D11Device** device = nullptr);
    std::wstring GetError();

private:
    void Run(HWND targetWindow);

    std::atomic<bool> running_{ false };
    std::thread worker_;
    std::mutex frameMutex_;
    std::mutex errorMutex_;
    CaptureFrame latestFrame_;
    ID3D11Texture2D* latestGpuFrame_ = nullptr;
    std::uint64_t latestGpuSequence_ = 0;
    std::uint64_t nextSequence_ = 0;
    std::wstring error_;
};
