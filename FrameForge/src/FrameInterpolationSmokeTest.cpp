#include "FrameInterpolation.h"

#include <chrono>
#include <iostream>
#include <thread>

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::wcerr << L"Usage: FrameForgeInferenceSmokeTest.exe <rife49.onnx>\n";
        return 2;
    }

    FrameInterpolationEngine engine;
    std::wstring error;
    if (!engine.Start(argv[1], false, error)) {
        std::wcerr << L"Could not load RIFE model: " << error << L"\n";
        return 3;
    }

    CaptureFrame first;
    first.width = 64;
    first.height = 64;
    first.sequence = 1;
    first.bgra.resize(64u * 64u * 4u);
    CaptureFrame second = first;
    second.sequence = 2;

    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const size_t i = (static_cast<size_t>(y) * 64 + x) * 4;
            first.bgra[i + 0] = static_cast<std::uint8_t>((x * 4) & 255);
            first.bgra[i + 1] = static_cast<std::uint8_t>((y * 4) & 255);
            first.bgra[i + 2] = 32;
            first.bgra[i + 3] = 255;

            const int shiftedX = (x + 8) & 63;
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

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    CaptureFrame generated;
    float inferenceMs = 0.0f;
    while (std::chrono::steady_clock::now() < deadline) {
        if (engine.GetLatestFrame(generated, inferenceMs))
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    const bool valid = generated.width == 64 && generated.height == 64 &&
        generated.bgra.size() == 64u * 64u * 4u;
    const std::wstring status = engine.GetStatus();
    engine.Stop();

    if (!valid) {
        std::wcerr << L"RIFE did not produce a valid 64x64 output within 60 seconds. Status: "
                   << status << L"\n";
        return 4;
    }

    std::wcout << L"RIFE CPU smoke test passed; output " << generated.width << L"x"
               << generated.height << L", inference " << inferenceMs << L" ms.\n";
    return 0;
}
