#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct CaptureFrame {
    int width = 0;
    int height = 0;
    std::uint64_t sequence = 0;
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
    std::wstring GetError();

private:
    void Run(HWND targetWindow);

    std::atomic<bool> running_{ false };
    std::thread worker_;
    std::mutex frameMutex_;
    std::mutex errorMutex_;
    CaptureFrame latestFrame_;
    std::uint64_t nextSequence_ = 0;
    std::wstring error_;
};
