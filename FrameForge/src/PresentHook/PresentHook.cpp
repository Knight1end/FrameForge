#include "FrameForgePresentHook.h"

#include "../Capture.h"
#include "../FrameInterpolation.h"

#include <d3d11.h>
#include <algorithm>
#include <cwchar>
#include <dxgi.h>
#include <dxgi1_4.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <new>
#include <string>
#include <vector>
#include <windows.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

namespace {
using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);

HMODULE g_module = nullptr;
PresentFn g_originalPresent = nullptr;
void** g_presentSlot = nullptr;
HWND g_targetWindow = nullptr;
std::atomic<bool> g_installed{false};
std::atomic<std::uint64_t> g_presentCount{0};
std::atomic<std::uint64_t> g_insertedCount{0};
std::atomic<float> g_lastInferenceMs{0.0f};
std::atomic<float> g_lastCaptureMs{0.0f};
std::atomic<float> g_lastWaitMs{0.0f};
std::chrono::steady_clock::time_point g_windowStart{};
std::mutex g_presentMutex;
ID3D11Texture2D* g_staging = nullptr;
UINT g_stagingWidth = 0;
UINT g_stagingHeight = 0;
DXGI_FORMAT g_stagingFormat = DXGI_FORMAT_UNKNOWN;
FrameInterpolationEngine* g_rife = nullptr;
bool g_rifeStarted = false;
bool g_haveRifePair = false;
bool g_loggedUnsupported = false;
int g_lastFrameWidth = 0;
int g_lastFrameHeight = 0;
std::uint64_t g_captureSequence = 0;
std::uint64_t g_asyncDropped = 0;
std::uint64_t g_asyncCompleted = 0;

void WriteLog(const std::wstring& message) {
    const std::wstring line = L"FrameForge: " + message + L"\r\n";
    OutputDebugStringW(line.c_str());

    wchar_t tempPath[MAX_PATH]{};
    const DWORD length = GetTempPathW(MAX_PATH, tempPath);
    if (!length || length >= MAX_PATH) return;
    wchar_t filePath[MAX_PATH]{};
    swprintf_s(filePath, L"%sFrameForge-Present-%lu.log", tempPath, GetCurrentProcessId());
    HANDLE file = CreateFileW(filePath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(file, line.data(), static_cast<DWORD>(line.size() * sizeof(wchar_t)), &written, nullptr);
    CloseHandle(file);
}

void WritePresentRate(std::uint64_t count, double seconds) {
    wchar_t tempPath[MAX_PATH]{};
    const DWORD length = GetTempPathW(MAX_PATH, tempPath);
    if (!length || length >= MAX_PATH) return;

    wchar_t filePath[MAX_PATH]{};
    swprintf_s(filePath, L"%sFrameForge-Present-%lu.log", tempPath, GetCurrentProcessId());

    HANDLE file = CreateFileW(filePath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;

    wchar_t line[320]{};
    const double fps = seconds > 0.0 ? static_cast<double>(count) / seconds : 0.0;
    const auto inserted = g_insertedCount.exchange(0, std::memory_order_relaxed);
    const float inferenceMs = g_lastInferenceMs.load(std::memory_order_relaxed);
    const float captureMs = g_lastCaptureMs.load(std::memory_order_relaxed);
    const float waitMs = g_lastWaitMs.load(std::memory_order_relaxed);
    const auto asyncCompleted = g_asyncCompleted;
    const auto asyncDropped = g_asyncDropped;
    g_asyncCompleted = 0;
    g_asyncDropped = 0;
    const double generatedFps = seconds > 0.0 ? static_cast<double>(inserted) / seconds : 0.0;
    const int chars = swprintf_s(line, L"Game Presents: %llu | game FPS: %.2f | RIFE generated: %llu | generated FPS: %.2f | capture/readback: %.2f ms | wait: %.2f ms | inference: %.2f ms | async readbacks: %llu | async drops: %llu\r\n",
        static_cast<unsigned long long>(count), fps,
        static_cast<unsigned long long>(inserted), generatedFps, captureMs, waitMs, inferenceMs,
        static_cast<unsigned long long>(asyncCompleted),
        static_cast<unsigned long long>(asyncDropped));
    if (chars > 0) {
        DWORD written = 0;
        WriteFile(file, line, static_cast<DWORD>(chars * sizeof(wchar_t)), &written, nullptr);
    }
    CloseHandle(file);
}

std::filesystem::path GetModuleDirectory() {
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(g_module, path, ARRAYSIZE(path));
    if (!length || length >= ARRAYSIZE(path)) return {};
    return std::filesystem::path(path).parent_path();
}

std::wstring ResolveModelPath() {
    wchar_t configured[MAX_PATH * 4]{};
    const DWORD length = GetEnvironmentVariableW(L"FRAMEFORGE_RIFE_MODEL", configured, ARRAYSIZE(configured));
    if (length && length < ARRAYSIZE(configured) && std::filesystem::exists(configured))
        return configured;

    const auto candidate = GetModuleDirectory() / L"models" / L"rife49.onnx";
    if (std::filesystem::exists(candidate)) return candidate.wstring();
    return {};
}

bool GetCurrentBackBufferIndex(IDXGISwapChain* swapChain, UINT& index) {
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(swapChain->GetDesc(&desc))) return false;
    if (desc.SwapEffect == DXGI_SWAP_EFFECT_DISCARD) {
        index = 0;
        return true;
    }
    if (desc.SwapEffect != DXGI_SWAP_EFFECT_FLIP_DISCARD &&
        desc.SwapEffect != DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL)
        return false;

    IDXGISwapChain3* swapChain3 = nullptr;
    if (FAILED(swapChain->QueryInterface(__uuidof(IDXGISwapChain3),
        reinterpret_cast<void**>(&swapChain3))) || !swapChain3)
        return false;
    index = swapChain3->GetCurrentBackBufferIndex();
    swapChain3->Release();
    return true;
}

bool IsSupportedD3D11SwapChain(const DXGI_SWAP_CHAIN_DESC& desc) {
    const bool legacyDiscard = desc.SwapEffect == DXGI_SWAP_EFFECT_DISCARD;
    const bool flipModel = desc.SwapEffect == DXGI_SWAP_EFFECT_FLIP_DISCARD ||
        desc.SwapEffect == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    return desc.Windowed && (legacyDiscard || (flipModel && desc.BufferCount >= 2)) &&
        desc.BufferDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM &&
        desc.SampleDesc.Count == 1 && desc.BufferDesc.Width <= 2560 &&
        desc.BufferDesc.Height <= 1440;
}

bool EnsureStagingTexture(ID3D11Device* device, const D3D11_TEXTURE2D_DESC& sourceDesc) {
    if (g_staging && g_stagingWidth == sourceDesc.Width &&
        g_stagingHeight == sourceDesc.Height && g_stagingFormat == sourceDesc.Format)
        return true;

    if (g_staging) { g_staging->Release(); g_staging = nullptr; }
    D3D11_TEXTURE2D_DESC stagingDesc = sourceDesc;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.BindFlags = 0;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    stagingDesc.MiscFlags = 0;
    stagingDesc.MipLevels = 1;
    stagingDesc.ArraySize = 1;
    stagingDesc.SampleDesc.Count = 1;
    stagingDesc.SampleDesc.Quality = 0;

    if (FAILED(device->CreateTexture2D(&stagingDesc, nullptr, &g_staging))) return false;
    g_stagingWidth = sourceDesc.Width;
    g_stagingHeight = sourceDesc.Height;
    g_stagingFormat = sourceDesc.Format;
    return true;
}

struct AsyncReadbackSlot {
    ID3D11Texture2D* staging = nullptr;
    bool pending = false;
    std::uint64_t sequence = 0;
    std::uint64_t timestampNs = 0;
};
constexpr size_t kAsyncReadbackSlots = 3;
AsyncReadbackSlot g_asyncSlots[kAsyncReadbackSlots]{};
ID3D11Device* g_asyncDevice = nullptr;
UINT g_asyncWidth = 0, g_asyncHeight = 0;
DXGI_FORMAT g_asyncFormat = DXGI_FORMAT_UNKNOWN;
std::uint64_t g_asyncSequence = 0;
std::deque<CaptureFrame> g_asyncSourceFrames;
std::deque<CaptureFrame> g_asyncGeneratedFrames;
std::uint64_t g_asyncLastDisplayedSource = 0;

void ResetAsyncReadbackRing() {
    for (auto& slot : g_asyncSlots) {
        if (slot.pending) ++g_asyncDropped;
        if (slot.staging) slot.staging->Release();
        slot = {};
    }
    if (g_asyncDevice) g_asyncDevice->Release();
    g_asyncDevice = nullptr;
    g_asyncWidth = g_asyncHeight = 0;
    g_asyncFormat = DXGI_FORMAT_UNKNOWN;

    // Device loss and resize invalidate every queued CPU frame from the old
    // surface. Keep the sequence monotonic so new captures cannot match stale
    // RIFE output from before the reset.
    g_asyncSourceFrames.clear();
    g_asyncGeneratedFrames.clear();
    g_asyncLastDisplayedSource = g_asyncSequence;
}

bool EnsureAsyncReadbackRing(ID3D11Device* device, const D3D11_TEXTURE2D_DESC& source) {
    if (g_asyncDevice) {
        if (g_asyncDevice != device || g_asyncWidth != source.Width ||
            g_asyncHeight != source.Height || g_asyncFormat != source.Format)
            ResetAsyncReadbackRing();
    }
    if (!g_asyncDevice) {
        g_asyncDevice = device;
        g_asyncDevice->AddRef();
        g_asyncWidth = source.Width;
        g_asyncHeight = source.Height;
        g_asyncFormat = source.Format;
    }
    for (auto& slot : g_asyncSlots) {
        if (slot.staging) continue;
        D3D11_TEXTURE2D_DESC desc = source;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        desc.MiscFlags = 0;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.SampleDesc.Count = 1;
        desc.SampleDesc.Quality = 0;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &slot.staging))) {
            ResetAsyncReadbackRing();
            return false;
        }
    }
    return true;
}

// Poll a previously submitted GPU copy without waiting for it. If the GPU has
// not completed the transfer, leave the slot queued and return immediately.
bool PollAsyncReadback(ID3D11DeviceContext* context, CaptureFrame& frame) {
    AsyncReadbackSlot* oldest = nullptr;
    for (auto& slot : g_asyncSlots) {
        if (slot.pending && (!oldest || slot.sequence < oldest->sequence))
            oldest = &slot;
    }
    if (!oldest) return false;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = context->Map(oldest->staging, 0, D3D11_MAP_READ,
        D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
    if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return false;
    if (FAILED(hr)) {
        oldest->pending = false;
        ++g_asyncDropped;
        return false;
    }

    frame.width = static_cast<int>(g_asyncWidth);
    frame.height = static_cast<int>(g_asyncHeight);
    frame.sequence = oldest->sequence;
    frame.captureTimestampNs = oldest->timestampNs;
    frame.bgra.resize(static_cast<size_t>(frame.width) * frame.height * 4);
    const size_t rowBytes = static_cast<size_t>(frame.width) * 4;
    for (int y = 0; y < frame.height; ++y) {
        const auto* src = static_cast<const std::uint8_t*>(mapped.pData) +
            static_cast<size_t>(y) * mapped.RowPitch;
        auto* dst = frame.bgra.data() + static_cast<size_t>(y) * rowBytes;
        memcpy(dst, src, rowBytes);
    }
    context->Unmap(oldest->staging, 0);
    oldest->pending = false;
    ++g_asyncCompleted;
    return true;
}

bool EnqueueAsyncReadback(IDXGISwapChain* swapChain, ID3D11Device* device,
    ID3D11DeviceContext* context, std::uint64_t frameSequence) {
    UINT backBufferIndex = 0;
    if (!GetCurrentBackBufferIndex(swapChain, backBufferIndex)) return false;
    ID3D11Texture2D* backBuffer = nullptr;
    if (FAILED(swapChain->GetBuffer(backBufferIndex, __uuidof(ID3D11Texture2D),
        reinterpret_cast<void**>(&backBuffer))) || !backBuffer)
        return false;
    D3D11_TEXTURE2D_DESC desc{};
    backBuffer->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM ||
        desc.SampleDesc.Count != 1 || !desc.Width || !desc.Height ||
        desc.Width > 2560 || desc.Height > 1440 ||
        !EnsureAsyncReadbackRing(device, desc)) {
        backBuffer->Release();
        return false;
    }

    AsyncReadbackSlot* freeSlot = nullptr;
    for (auto& slot : g_asyncSlots) {
        if (!slot.pending) { freeSlot = &slot; break; }
    }
    if (!freeSlot) {
        ++g_asyncDropped;
        backBuffer->Release();
        return false;
    }

    context->CopyResource(freeSlot->staging, backBuffer);
    freeSlot->sequence = frameSequence;
    freeSlot->timestampNs = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    freeSlot->pending = true;
    backBuffer->Release();
    return true;
}

bool AsyncCaptureEnabled() {
    wchar_t value[8]{};
    const DWORD n = GetEnvironmentVariableW(L"FRAMEFORGE_ASYNC_CAPTURE", value, ARRAYSIZE(value));
    // Ordered asynchronous insertion is the default. Set the variable to 0
    // before starting the game to opt into the older bounded-wait path.
    if (n == 0) return true;
    return !(n == 1 && value[0] == L'0');
}

bool ReadBackBuffer(IDXGISwapChain* swapChain, ID3D11Device* device,
                    ID3D11DeviceContext* context, CaptureFrame& frame,
                    std::uint64_t frameSequence) {
    UINT backBufferIndex = 0;
    if (!GetCurrentBackBufferIndex(swapChain, backBufferIndex)) return false;
    ID3D11Texture2D* backBuffer = nullptr;
    if (FAILED(swapChain->GetBuffer(backBufferIndex, __uuidof(ID3D11Texture2D),
        reinterpret_cast<void**>(&backBuffer))) || !backBuffer)
        return false;

    D3D11_TEXTURE2D_DESC desc{};
    backBuffer->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM ||
        desc.SampleDesc.Count != 1 || desc.Width == 0 || desc.Height == 0 ||
        desc.Width > 2560 || desc.Height > 1440) {
        backBuffer->Release();
        return false;
    }

    if (!EnsureStagingTexture(device, desc)) {
        backBuffer->Release();
        return false;
    }

    context->CopyResource(g_staging, backBuffer);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT mapResult = context->Map(g_staging, 0, D3D11_MAP_READ, 0, &mapped);
    backBuffer->Release();
    if (FAILED(mapResult)) return false;

    frame.width = static_cast<int>(desc.Width);
    frame.height = static_cast<int>(desc.Height);
    frame.sequence = frameSequence;
    frame.captureTimestampNs = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    frame.bgra.resize(static_cast<size_t>(desc.Width) * desc.Height * 4);
    const size_t rowBytes = static_cast<size_t>(desc.Width) * 4;
    for (UINT y = 0; y < desc.Height; ++y) {
        const auto* source = static_cast<const std::uint8_t*>(mapped.pData) +
            static_cast<size_t>(y) * mapped.RowPitch;
        auto* destination = frame.bgra.data() + static_cast<size_t>(y) * rowBytes;
        memcpy(destination, source, rowBytes);
    }
    context->Unmap(g_staging, 0);
    return true;
}

bool WriteFrameToBackBuffer(IDXGISwapChain* swapChain, ID3D11DeviceContext* context,
                            const CaptureFrame& frame) {
    UINT backBufferIndex = 0;
    if (!GetCurrentBackBufferIndex(swapChain, backBufferIndex)) return false;
    ID3D11Texture2D* backBuffer = nullptr;
    if (FAILED(swapChain->GetBuffer(backBufferIndex, __uuidof(ID3D11Texture2D),
        reinterpret_cast<void**>(&backBuffer))) || !backBuffer)
        return false;

    D3D11_TEXTURE2D_DESC desc{};
    backBuffer->GetDesc(&desc);
    const bool compatible = desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM &&
        desc.SampleDesc.Count == 1 && desc.Width == static_cast<UINT>(frame.width) &&
        desc.Height == static_cast<UINT>(frame.height) &&
        frame.bgra.size() >= static_cast<size_t>(frame.width) * frame.height * 4;
    if (compatible) {
        context->UpdateSubresource(backBuffer, 0, nullptr, frame.bgra.data(),
            static_cast<UINT>(frame.width * 4), 0);
    }
    backBuffer->Release();
    return compatible;
}

// Delayed presentation scheduler for async mode. Source frames are held
// until their exact midpoint is ready. It emits A, midpoint(A,B), B in order;
// if inference falls too far behind, it releases old source frames without a
// midpoint to keep latency bounded. It never waits for inference on Present.
bool RunAsyncPresentationScheduler(IDXGISwapChain* swapChain,
    ID3D11DeviceContext* context, HRESULT& handledResult) {
    handledResult = S_OK;
    if (!g_rifeStarted || !g_rife) return false;

    CaptureFrame generated;
    float inferenceMs = 0.0f;
    while (g_rife->GetNextGeneratedFrame(generated, inferenceMs)) {
        g_asyncGeneratedFrames.push_back(std::move(generated));
        while (g_asyncGeneratedFrames.size() > 4) {
            g_asyncGeneratedFrames.pop_front();
            ++g_asyncDropped;
        }
    }

    bool presentedAny = false;
    auto presentFrame = [&](const CaptureFrame& frame, bool isGenerated) -> bool {
        if (!WriteFrameToBackBuffer(swapChain, context, frame)) return false;
        const HRESULT hr = g_originalPresent(swapChain, 0, 0);
        if (FAILED(hr)) return false;
        if (isGenerated) {
            g_insertedCount.fetch_add(1, std::memory_order_relaxed);
            g_lastInferenceMs.store(inferenceMs, std::memory_order_relaxed);
        }
        handledResult = hr;
        presentedAny = true;
        return true;
    };

    while (!g_asyncGeneratedFrames.empty()) {
        const CaptureFrame& midpoint = g_asyncGeneratedFrames.front();
        const auto first = std::find_if(g_asyncSourceFrames.begin(), g_asyncSourceFrames.end(),
            [&](const CaptureFrame& frame) { return frame.sequence == midpoint.sourceFirstSequence; });
        const auto second = std::find_if(g_asyncSourceFrames.begin(), g_asyncSourceFrames.end(),
            [&](const CaptureFrame& frame) { return frame.sequence == midpoint.sourceSecondSequence; });

        if (midpoint.sourceSecondSequence <= g_asyncLastDisplayedSource) {
            g_asyncGeneratedFrames.pop_front();
            ++g_asyncDropped;
            continue;
        }
        if (second == g_asyncSourceFrames.end()) {
            if (!g_asyncSourceFrames.empty() &&
                midpoint.sourceSecondSequence < g_asyncSourceFrames.front().sequence) {
                g_asyncGeneratedFrames.pop_front();
                continue;
            }
            break;
        }
        if (first == g_asyncSourceFrames.end() &&
            midpoint.sourceFirstSequence != g_asyncLastDisplayedSource) {
            // The first source frame may have been released by the latency
            // fallback. Only accept this midpoint if that exact first source
            // was already displayed; otherwise its temporal position is lost.
            if (midpoint.sourceFirstSequence < g_asyncLastDisplayedSource) {
                g_asyncGeneratedFrames.pop_front();
                ++g_asyncDropped;
                continue;
            }
            break;
        }

        if (midpoint.sourceFirstSequence > g_asyncLastDisplayedSource) {
            if (first == g_asyncSourceFrames.end() || !presentFrame(*first, false)) break;
            g_asyncLastDisplayedSource = midpoint.sourceFirstSequence;
        }
        if (!presentFrame(midpoint, true)) break;
        // Once a midpoint has actually reached Present, never retry it even if
        // presenting its following source frame fails. The source frame will be
        // released by the bounded fallback on a later Present.
        const std::uint64_t completedSecondSequence = midpoint.sourceSecondSequence;
        g_asyncGeneratedFrames.pop_front();
        if (!presentFrame(*second, false)) break;
        g_asyncLastDisplayedSource = completedSecondSequence;

        // Keep the second source frame as the anchor for the next pair.
        while (!g_asyncSourceFrames.empty() &&
            g_asyncSourceFrames.front().sequence < g_asyncLastDisplayedSource)
            g_asyncSourceFrames.pop_front();
    }

    // Bounded-latency fallback: keep at most three source frames queued.
    // The old six-frame threshold could add roughly 100 ms of avoidable latency
    // at 60 Hz. If inference cannot keep up, release the oldest original frame
    // sooner and discard stale midpoints rather than letting input feel delayed.
    // No old generated frame is ever shown after a newer source frame has been presented.
    while (g_asyncSourceFrames.size() > 3) {
        const CaptureFrame& oldest = g_asyncSourceFrames.front();
        if (oldest.sequence > g_asyncLastDisplayedSource) {
            if (!presentFrame(oldest, false)) break;
            g_asyncLastDisplayedSource = oldest.sequence;
        }
        g_asyncSourceFrames.pop_front();
        while (!g_asyncGeneratedFrames.empty() &&
            g_asyncGeneratedFrames.front().sourceSecondSequence <= g_asyncLastDisplayedSource) {
            g_asyncGeneratedFrames.pop_front();
            ++g_asyncDropped;
        }
    }

    return presentedAny;
}

bool TryInsertRifeFrame(IDXGISwapChain* swapChain, const DXGI_SWAP_CHAIN_DESC& swapDesc,
                        ID3D11DeviceContext* context,
                        const CaptureFrame& currentFrame, UINT syncInterval, UINT flags,
                        HRESULT& handledResult) {
    handledResult = S_OK;
#ifndef FRAMEFORGE_WITH_ONNXRUNTIME
    (void)swapChain; (void)swapDesc; (void)context;
    (void)currentFrame; (void)syncInterval; (void)flags;
    return false;
#else
    if (!g_rifeStarted || !g_rife->IsReady()) return false;
    // D3D11 legacy DISCARD and DXGI 1.4 flip-model swapchains are supported.
    // Flip-model backbuffer selection is resolved through IDXGISwapChain3 on
    // every capture/write so each Present uses the current rotating buffer.
    if (!IsSupportedD3D11SwapChain(swapDesc) || syncInterval > 1 || flags != 0)
        return false;

    // Wait only a bounded time on the render thread. A midpoint is inserted
    // before the exact second source frame it belongs to; stale midpoints are
    // discarded rather than displayed out of order on a later game frame.
    // Keep render-thread blocking tightly bounded. Quarter-resolution RIFE is
    // the default performance mode; a user override may raise this to 12 ms,
    // but larger waits are intentionally rejected to avoid multi-frame stalls.
    DWORD waitMs = 6;
    wchar_t waitValue[32]{};
    const DWORD waitLength = GetEnvironmentVariableW(L"FRAMEFORGE_RIFE_WAIT_MS", waitValue, ARRAYSIZE(waitValue));
    if (waitLength && waitLength < ARRAYSIZE(waitValue)) {
        wchar_t* end = nullptr;
        const unsigned long configured = wcstoul(waitValue, &end, 10);
        if (end != waitValue && *end == L'\0')
            waitMs = static_cast<DWORD>((std::min)(configured, 12UL));
    }
    const auto waitStarted = std::chrono::steady_clock::now();
    const auto deadline = waitStarted + std::chrono::milliseconds(waitMs);
    CaptureFrame generated;
    float inferenceMs = 0.0f;
    bool matchingOutput = false;
    while (std::chrono::steady_clock::now() < deadline) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (!g_rife->WaitForLatestFrame(generated, inferenceMs, remaining)) break;
        if (generated.captureTimestampNs == currentFrame.captureTimestampNs) {
            matchingOutput = true;
            break;
        }
        // A late result for an earlier pair is consumed and dropped. Continue
        // waiting briefly for the current pair, if the worker has reached it.
    }
    g_lastWaitMs.store(std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - waitStarted).count(), std::memory_order_relaxed);
    if (!matchingOutput || generated.width != currentFrame.width ||
        generated.height != currentFrame.height) return false;

    if (!WriteFrameToBackBuffer(swapChain, context, generated)) return false;

    // Present the synthesized midpoint without waiting for vblank, then restore
    // the game's current frame into the same DISCARD backbuffer and present it
    // with the game's original sync interval. Game logic is not patched, but the
    // bounded wait and CPU readback can stall the render thread.
    const HRESULT generatedHr = g_originalPresent(swapChain, 0, 0);
    if (FAILED(generatedHr)) {
        WriteFrameToBackBuffer(swapChain, context, currentFrame);
        return false;
    }
    // Count the midpoint at the point it has actually been submitted to the
    // game's swapchain. Restoration of the original frame is a separate step;
    // a restoration failure must not erase a frame that was already presented.
    g_insertedCount.fetch_add(1, std::memory_order_relaxed);
    g_lastInferenceMs.store(inferenceMs, std::memory_order_relaxed);

    if (!WriteFrameToBackBuffer(swapChain, context, currentFrame)) {
        WriteLog(L"RIFE midpoint was presented, but restoring the original frame failed; disabling insertion.");
        g_rife->Stop();
        g_rifeStarted = false;
        handledResult = generatedHr;
        return true;
    }
    const HRESULT originalHr = g_originalPresent(swapChain, syncInterval, flags);
    if (FAILED(originalHr)) WriteLog(L"Original Present failed after RIFE midpoint insertion.");
    handledResult = originalHr;
    // The generated Present has already happened. Do not retry from HookPresent,
    // which would otherwise submit the current game frame a second time.
    return true;
#endif
}

HRESULT STDMETHODCALLTYPE HookPresent(IDXGISwapChain* swapChain, UINT syncInterval, UINT flags) {
    if (!g_originalPresent) return DXGI_ERROR_INVALID_CALL;
    if (!g_installed.load(std::memory_order_relaxed) || (flags & DXGI_PRESENT_TEST))
        return g_originalPresent(swapChain, syncInterval, flags);

    std::lock_guard<std::mutex> lock(g_presentMutex);
    DXGI_SWAP_CHAIN_DESC swapDesc{};
    if (SUCCEEDED(swapChain->GetDesc(&swapDesc)) && swapDesc.OutputWindow == g_targetWindow) {
        g_presentCount.fetch_add(1, std::memory_order_relaxed);
        const auto now = std::chrono::steady_clock::now();
        const double seconds = std::chrono::duration<double>(now - g_windowStart).count();
        if (seconds >= 1.0) {
            const auto count = g_presentCount.exchange(0, std::memory_order_relaxed);
            WritePresentRate(count, seconds);
            g_windowStart = now;
        }

        // Read back only swapchains for which the current backbuffer can be
        // identified reliably. Flip-model requires IDXGISwapChain3.
        if (!IsSupportedD3D11SwapChain(swapDesc)) {
            g_haveRifePair = false;
            if (!g_loggedUnsupported) {
                wchar_t compatibility[512]{};
                swprintf_s(compatibility,
                    L"RIFE insertion skipped: unsupported D3D11 swapchain (windowed=%u, effect=%u, format=%u, samples=%u, buffers=%u, size=%ux%u). Required: windowed DISCARD or flip-model, BGRA8, single-sample, <=2560x1440; flip-model also requires IDXGISwapChain3.",
                    swapDesc.Windowed ? 1u : 0u,
                    static_cast<unsigned>(swapDesc.SwapEffect),
                    static_cast<unsigned>(swapDesc.BufferDesc.Format),
                    swapDesc.SampleDesc.Count,
                    swapDesc.BufferCount,
                    swapDesc.BufferDesc.Width,
                    swapDesc.BufferDesc.Height);
                WriteLog(compatibility);
                g_loggedUnsupported = true;
            }
            return g_originalPresent(swapChain, syncInterval, flags);
        }
#ifndef FRAMEFORGE_WITH_ONNXRUNTIME
        return g_originalPresent(swapChain, syncInterval, flags);
#else
        if (!g_rifeStarted || !g_rife) return g_originalPresent(swapChain, syncInterval, flags);
#endif

        ID3D11Device* device = nullptr;
        if (SUCCEEDED(swapChain->GetDevice(__uuidof(ID3D11Device),
            reinterpret_cast<void**>(&device))) && device) {
            ID3D11DeviceContext* context = nullptr;
            device->GetImmediateContext(&context);
            if (context) {
                CaptureFrame currentFrame;
                const auto captureStarted = std::chrono::steady_clock::now();
                if (AsyncCaptureEnabled()) {
                    // Experimental asynchronous mode: enqueue a GPU copy, poll
                    // an older staging slot with DO_NOT_WAIT, and never stall
                    // Present for a CPU readback. Presentation insertion stays
                    // disabled in this mode until the delayed scheduler is active.
                    // Allocate a sequence for every game Present, including dropped
                    // readbacks. Gaps prevent RIFE from interpolating across a frame
                    // that the hook failed to capture.
                    const std::uint64_t frameSequence = ++g_asyncSequence;
                    const bool enqueued = EnqueueAsyncReadback(
                        swapChain, device, context, frameSequence);
                    const bool captured = PollAsyncReadback(context, currentFrame);
                    g_lastCaptureMs.store(std::chrono::duration<float, std::milli>(
                        std::chrono::steady_clock::now() - captureStarted).count(), std::memory_order_relaxed);
                    if (captured) {
                        g_asyncSourceFrames.push_back(currentFrame);
                        g_rife->Submit(currentFrame);
                    }
                    if (!enqueued) {
                        // Do not run the delayed scheduler here: it rewrites
                        // the backbuffer and would overwrite this uncaptured
                        // current game frame. Present it untouched, then flush
                        // older delayed work so nothing can appear out of order.
                        context->Release();
                        device->Release();
                        g_asyncSourceFrames.clear();
                        g_asyncGeneratedFrames.clear();
                        g_asyncLastDisplayedSource = frameSequence;
                        ++g_asyncDropped;
                        return g_originalPresent(swapChain, syncInterval, flags);
                    }
                    HRESULT scheduledResult = S_OK;
                    RunAsyncPresentationScheduler(swapChain, context, scheduledResult);
                    context->Release();
                    device->Release();
                    // Successfully queued source frames are held until their
                    // exact RIFE midpoint is ready. This deliberately trades
                    // presentation latency for ordered frame insertion.
                    return scheduledResult;
                }
                // Advance for every original Present, not only successful readbacks.
                // A failed capture must leave a sequence gap so RIFE never blends
                // frames from opposite sides of a missing source frame.
                const std::uint64_t frameSequence = ++g_captureSequence;
                const bool captured = ReadBackBuffer(
                    swapChain, device, context, currentFrame, frameSequence);
                g_lastCaptureMs.store(std::chrono::duration<float, std::milli>(
                    std::chrono::steady_clock::now() - captureStarted).count(), std::memory_order_relaxed);
                if (captured) {
                    bool inserted = false;
                    HRESULT insertionResult = S_OK;
#ifdef FRAMEFORGE_WITH_ONNXRUNTIME
                    if (g_rifeStarted) {
                        if (currentFrame.width != g_lastFrameWidth ||
                            currentFrame.height != g_lastFrameHeight) {
                            g_haveRifePair = false;
                            g_lastFrameWidth = currentFrame.width;
                            g_lastFrameHeight = currentFrame.height;
                        }
                        g_rife->Submit(currentFrame);
                        if (g_haveRifePair) {
                            inserted = TryInsertRifeFrame(swapChain, swapDesc,
                            context, currentFrame, syncInterval, flags, insertionResult);
                        }
                        g_haveRifePair = true;
                    }
#endif
                    context->Release();
                    device->Release();
                    if (inserted) return insertionResult;
                    return g_originalPresent(swapChain, syncInterval, flags);
                } else {
                    // Break the pair after a failed readback so we never synthesize
                    // across an uncaptured source frame.
                    g_haveRifePair = false;
                }
                context->Release();
            }
            device->Release();
        }
    }
    return g_originalPresent(swapChain, syncInterval, flags);
}

LRESULT CALLBACK DummyWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool FindPresentSlot(void*** slot) {
    const wchar_t className[] = L"FrameForgePresentHookDummyWindow";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DummyWindowProc;
    wc.hInstance = g_module;
    wc.lpszClassName = className;
    RegisterClassExW(&wc);

    HWND window = CreateWindowExW(0, className, L"", WS_OVERLAPPED,
        0, 0, 16, 16, nullptr, nullptr, g_module, nullptr);
    if (!window) {
        UnregisterClassW(className, g_module);
        return false;
    }

    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferDesc.Width = 16;
    desc.BufferDesc.Height = 16;
    desc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.OutputWindow = window;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL featureLevel{};
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swapChain = nullptr;
    const HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE,
        nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, ARRAYSIZE(levels),
        D3D11_SDK_VERSION, &desc, &swapChain, &device, &featureLevel, &context);

    bool ok = false;
    if (SUCCEEDED(hr) && swapChain) {
        auto** vtable = *reinterpret_cast<void***>(swapChain);
        *slot = &vtable[8];
        ok = true;
    }
    if (swapChain) swapChain->Release();
    if (context) context->Release();
    if (device) device->Release();
    DestroyWindow(window);
    UnregisterClassW(className, g_module);
    return ok;
}
}

BOOL WINAPI FrameForgeInstallPresentHook(HWND targetWindow) {
    if (!IsWindow(targetWindow)) return FALSE;
    if (g_installed.load()) return g_targetWindow == targetWindow;

    {
        const auto model = ResolveModelPath();
        if (!model.empty()) {
#ifdef FRAMEFORGE_WITH_ONNXRUNTIME
            g_rife = new (std::nothrow) FrameInterpolationEngine();
            std::wstring error;
            g_rifeStarted = g_rife && g_rife->Start(model, true, error);
            if (!g_rifeStarted && g_rife) {
                const std::wstring cudaError = error;
                std::wstring cpuError;
                g_rifeStarted = g_rife->Start(model, false, cpuError);
                if (g_rifeStarted) {
                    WriteLog(L"CUDA RIFE unavailable: " + cudaError +
                        L". CPU RIFE fallback started; expect substantially lower throughput.");
                } else {
                    error = L"CUDA: " + cudaError + L" | CPU: " + cpuError;
                }
            }
            if (g_rifeStarted) {
                WriteLog(L"RIFE engine started in target process; ordered midpoint insertion is gated to compatible D3D11 DISCARD swapchains.");
            } else {
                WriteLog(L"RIFE unavailable: " + error);
                delete g_rife;
                g_rife = nullptr;
            }
#else
            WriteLog(L"RIFE unavailable: hook DLL was built without ONNX Runtime.");
#endif
        } else {
            WriteLog(L"RIFE model not found beside the hook DLL. Set FRAMEFORGE_RIFE_MODEL to the full model path.");
        }
    }

    void** slot = nullptr;
    if (!FindPresentSlot(&slot) || !slot) {
        if (g_rife) { g_rife->Stop(); delete g_rife; g_rife = nullptr; }
        g_rifeStarted = false;
        return FALSE;
    }

    DWORD oldProtect = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        if (g_rife) { g_rife->Stop(); delete g_rife; g_rife = nullptr; }
        g_rifeStarted = false;
        return FALSE;
    }

    g_presentSlot = slot;
    g_originalPresent = reinterpret_cast<PresentFn>(
        InterlockedExchangePointer(reinterpret_cast<void* volatile*>(slot),
            reinterpret_cast<void*>(&HookPresent)));

    DWORD ignored = 0;
    VirtualProtect(slot, sizeof(void*), oldProtect, &ignored);
    if (!g_originalPresent) {
        g_presentSlot = nullptr;
        if (g_rife) { g_rife->Stop(); delete g_rife; g_rife = nullptr; }
        g_rifeStarted = false;
        return FALSE;
    }

    DWORD targetPid = 0;
    GetWindowThreadProcessId(targetWindow, &targetPid);
    wchar_t targetMessage[256]{};
    swprintf_s(targetMessage, L"Hook attached to selected HWND 0x%p (PID %lu). Waiting for compatible D3D11 Presents.",
        targetWindow, targetPid);
    WriteLog(targetMessage);

    g_targetWindow = targetWindow;
    g_presentCount.store(0);
    g_windowStart = std::chrono::steady_clock::now();
    g_installed.store(true);
    WriteLog(L"DXGI Present hook installed. Ordered async RIFE midpoint insertion is enabled by default for compatible D3D11 DISCARD swapchains.");
    return TRUE;
}

void WINAPI FrameForgeUninstallPresentHook() {
    if (!g_installed.exchange(false)) return;
    std::lock_guard<std::mutex> lock(g_presentMutex);

    bool restored = false;
    if (g_presentSlot && g_originalPresent) {
        DWORD oldProtect = 0;
        if (VirtualProtect(g_presentSlot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect)) {
            auto* slot = reinterpret_cast<void* volatile*>(g_presentSlot);
            const bool stillOurs = (*slot == reinterpret_cast<void*>(&HookPresent));
            if (stillOurs) {
                InterlockedExchangePointer(slot, reinterpret_cast<void*>(g_originalPresent));
            }
            DWORD ignored = 0;
            const bool protectionRestored = VirtualProtect(g_presentSlot, sizeof(void*), oldProtect, &ignored) != FALSE;
            restored = stillOurs && protectionRestored;
        }
    } else {
        restored = true;
    }

    if (g_rife) { g_rife->Stop(); delete g_rife; g_rife = nullptr; }
    g_rifeStarted = false;
    g_haveRifePair = false;
    g_loggedUnsupported = false;
    g_lastFrameWidth = g_lastFrameHeight = 0;
    if (g_staging) { g_staging->Release(); g_staging = nullptr; }
    ResetAsyncReadbackRing();
    g_asyncSourceFrames.clear();
    g_asyncGeneratedFrames.clear();
    g_asyncLastDisplayedSource = 0;
    g_asyncSequence = 0;
    g_asyncDropped = 0;
    g_asyncCompleted = 0;

    if (!restored) {
        // Leave the original function pointer alive. The hook is now pass-through
        // because g_installed is false, so a failed vtable restore cannot break Present.
        WriteLog(L"Could not restore the DXGI vtable page protection; hook left in safe pass-through mode.");
        return;
    }

    g_presentSlot = nullptr;
    g_originalPresent = nullptr;
    g_targetWindow = nullptr;
    WriteLog(L"DXGI Present hook removed.");
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}
