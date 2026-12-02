#pragma once
#include "Capture.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <memory>
#include <string>
#include <thread>

#ifdef FRAMEFORGE_WITH_ONNXRUNTIME
#include <onnxruntime_cxx_api.h>
#endif

struct FrameInterpolationMetrics {
    float preprocessMs = 0.0f;
    float ortRunMs = 0.0f;
    float reconstructMs = 0.0f;
    float totalMs = 0.0f;
    std::uint64_t droppedPendingFrames = 0;
};

class FrameInterpolationEngine {
public:
    FrameInterpolationEngine() = default;
    ~FrameInterpolationEngine();
    FrameInterpolationEngine(const FrameInterpolationEngine&) = delete;
    FrameInterpolationEngine& operator=(const FrameInterpolationEngine&) = delete;

    bool Start(const std::wstring& modelPath, bool requireCuda, std::wstring& error);
    void Stop();
    void Submit(const CaptureFrame& frame);
    bool GetLatestFrame(CaptureFrame& frame, float& inferenceMs);
    bool GetNextGeneratedFrame(CaptureFrame& frame, float& inferenceMs);
    bool WaitForLatestFrame(CaptureFrame& frame, float& inferenceMs, std::chrono::milliseconds timeout);
    bool IsReady() const { return ready_.load(); }
    std::wstring GetStatus();
    FrameInterpolationMetrics GetMetrics();

private:
    void Worker();
#ifdef FRAMEFORGE_WITH_ONNXRUNTIME
    bool RunRife(const CaptureFrame& first, const CaptureFrame& second,
                 CaptureFrame& output, float& elapsedMs,
                 FrameInterpolationMetrics& metrics, std::wstring& error);
    std::unique_ptr<Ort::Session> session_;
    std::unique_ptr<Ort::Env> env_;
    bool useCuda_ = false;
    // Reused by the single inference worker to avoid allocating large NCHW tensors every frame.
    std::vector<float> input0Scratch_;
    std::vector<float> input1Scratch_;
#endif
    std::atomic<bool> running_{false};
    std::atomic<bool> ready_{false};
    std::thread worker_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    CaptureFrame pending_;
    CaptureFrame previous_;
    CaptureFrame latestOutput_;
    std::deque<CaptureFrame> completedOutputs_;
    std::uint64_t nextOutputSequence_ = 0;
    std::uint64_t lastReadSequence_ = 0;
    float latestInferenceMs_ = 0.0f;
    FrameInterpolationMetrics latestMetrics_{};
    std::uint64_t droppedPendingFrames_ = 0;
    int adaptiveScale_ = 4;
    std::wstring status_;
};
