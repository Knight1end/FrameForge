#include "FrameInterpolation.h"

#include <chrono>
#include <iostream>
#include <thread>
#include <string>

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::wcerr << L"Usage: FrameForgeInferenceSmokeTest.exe <rife49.onnx> [--cuda]\n";
        return 2;
    }

    const bool requireCuda = argc >= 3 && std::wstring(argv[2]) == L"--cuda";
    const int width = requireCuda ? 1920 : 64;
    const int height = requireCuda ? 1080 : 64;

    FrameInterpolationEngine engine;
    std::wstring error;
    if (!engine.Start(argv[1], requireCuda, error)) {
        std::wcerr << (requireCuda ? L"Could not start RIFE with CUDA: " : L"Could not load RIFE model: ")
                   << error << L"\n";
        return 3;
    }

    CaptureFrame first;
    first.width = width;
    first.height = height;
    first.sequence = 1;
    first.bgra.resize(static_cast<size_t>(width) * height * 4);
    CaptureFrame second = first;
    second.sequence = 2;

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t i = (static_cast<size_t>(y) * width + x) * 4;
            first.bgra[i + 0] = static_cast<std::uint8_t>((x * 4) & 255);
            first.bgra[i + 1] = static_cast<std::uint8_t>((y * 4) & 255);
            first.bgra[i + 2] = 32;
            first.bgra[i + 3] = 255;

            const int shiftedX = (x + (width / 8)) % width;
            second.bgra[i + 0] = static_cast<std::uint8_t>((shiftedX * 4) & 255);
            second.bgra[i + 1] = static_cast<std::uint8_t>((y * 4) & 255);
            second.bgra[i + 2] = 192;
            second.bgra[i + 3] = 255;
        }
    }

    // Let the worker consume the first image before submitting the second.
    engine.Submit(first);
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    engine.Submit(second);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    CaptureFrame generated;
    float inferenceMs = 0.0f;
    while (std::chrono::steady_clock::now() < deadline) {
        if (engine.GetLatestFrame(generated, inferenceMs))
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }

    const bool valid = generated.width == width && generated.height == height &&
        generated.bgra.size() == static_cast<size_t>(width) * height * 4;
    const auto metrics = engine.GetMetrics();
    const std::wstring status = engine.GetStatus();
    engine.Stop();

    if (!valid) {
        std::wcerr << L"RIFE did not produce a valid " << width << L"x" << height
                   << L" output within 90 seconds. Status: " << status << L"\n";
        return 4;
    }

    std::wcout << L"RIFE " << (requireCuda ? L"CUDA" : L"CPU")
               << L" test passed; output " << generated.width << L"x" << generated.height
               << L", total " << inferenceMs << L" ms"
               << L", preprocess " << metrics.preprocessMs << L" ms"
               << L", ONNX Run " << metrics.ortRunMs << L" ms"
               << L", reconstruction " << metrics.reconstructMs << L" ms"
               << L", dropped pending frames " << metrics.droppedPendingFrames << L".\n";
    return 0;
}
