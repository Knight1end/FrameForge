#include "FrameInterpolation.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <array>
#include <stdexcept>
#include <string>
#include <vector>
#include <utility>
#include <windows.h>

namespace {
class PersistentRowPool {
public:
    PersistentRowPool() {
        const unsigned int reported = std::thread::hardware_concurrency();
        const unsigned int total = (std::min)(reported == 0 ? 4u : reported, 8u);
        // The calling inference thread is also a worker; keep at most seven
        // background threads alive for the lifetime of the process.
        for (unsigned int i = 1; i < total; ++i)
            workers_.emplace_back([this] { WorkerLoop(); });
    }

    ~PersistentRowPool() {
        {
            std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        workCv_.notify_all();
        for (auto& worker : workers_)
            if (worker.joinable()) worker.join();
    }

    template <typename Function>
    void Run(int rowCount, Function&& function) {
        if (rowCount <= 0) return;
        if (workers_.empty()) {
            for (int row = 0; row < rowCount; ++row) function(row);
            return;
        }

        {
            std::lock_guard lock(mutex_);
            function_ = std::forward<Function>(function);
            rowCount_ = rowCount;
            nextRow_.store(0, std::memory_order_relaxed);
            remainingWorkers_ = workers_.size();
            ++generation_;
        }
        workCv_.notify_all();

        // The inference thread participates instead of sitting idle.
        ProcessRows();
        std::unique_lock lock(mutex_);
        doneCv_.wait(lock, [this] { return remainingWorkers_ == 0; });
        function_ = {};
    }

private:
    void ProcessRows() {
        for (;;) {
            const int row = nextRow_.fetch_add(1, std::memory_order_relaxed);
            if (row >= rowCount_) break;
            function_(row);
        }
    }

    void WorkerLoop() {
        std::uint64_t seenGeneration = 0;
        for (;;) {
            {
                std::unique_lock lock(mutex_);
                workCv_.wait(lock, [this, &seenGeneration] {
                    return stopping_ || generation_ != seenGeneration;
                });
                if (stopping_) return;
                seenGeneration = generation_;
            }

            ProcessRows();

            {
                std::lock_guard lock(mutex_);
                if (--remainingWorkers_ == 0)
                    doneCv_.notify_one();
            }
        }
    }

    std::vector<std::thread> workers_;
    std::mutex mutex_;
    std::condition_variable workCv_;
    std::condition_variable doneCv_;
    std::function<void(int)> function_;
    std::atomic<int> nextRow_{0};
    int rowCount_ = 0;
    size_t remainingWorkers_ = 0;
    std::uint64_t generation_ = 0;
    bool stopping_ = false;
};

template <typename Function>
void ParallelRows(int rowCount, Function&& function) {
    static PersistentRowPool pool;
    pool.Run(rowCount, std::forward<Function>(function));
}

// ONNX Runtime loads CUDA/cuDNN DLLs lazily when the first convolution runs.
// Register their actual install directories before creating the CUDA session.
void AddRuntimeDllDirectory(const std::wstring& directory) {
    if (directory.empty() || !std::filesystem::is_directory(directory)) return;
    static std::vector< DLL_DIRECTORY_COOKIE > cookies;
    static std::vector<std::wstring> registered;
    if (std::find(registered.begin(), registered.end(), directory) != registered.end()) return;
    if (const auto cookie = AddDllDirectory(directory.c_str())) {
        cookies.push_back(cookie);
        registered.push_back(directory);
    }
    wchar_t oldPath[32767]{};
    const DWORD length = GetEnvironmentVariableW(L"PATH", oldPath, static_cast<DWORD>(std::size(oldPath)));
    std::wstring newPath = directory + L";";
    if (length && length < std::size(oldPath)) newPath += oldPath;
    SetEnvironmentVariableW(L"PATH", newPath.c_str());
}

void ConfigureCudaDllSearchPath() {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS | LOAD_LIBRARY_SEARCH_USER_DIRS);
    wchar_t value[32767]{};
    DWORD n = GetEnvironmentVariableW(L"CUDA_PATH", value, static_cast<DWORD>(std::size(value)));
    if (n && n < std::size(value)) {
        const std::filesystem::path cudaRoot(value);
        AddRuntimeDllDirectory((cudaRoot / L"bin").wstring());
        AddRuntimeDllDirectory((cudaRoot / L"bin\\x64").wstring());
    }

    n = GetEnvironmentVariableW(L"CUDNN_ROOT", value, static_cast<DWORD>(std::size(value)));
    if (n && n < std::size(value)) {
        const std::filesystem::path root(value);
        for (const auto& candidate : { root, root / L"bin\\13.5\\x64" }) {
            if (std::filesystem::exists(candidate / L"cudnn64_9.dll"))
                AddRuntimeDllDirectory(candidate.wstring());
        }
    }

    wchar_t programFiles[MAX_PATH]{};
    n = GetEnvironmentVariableW(L"ProgramFiles", programFiles, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    const std::filesystem::path cudnnRoot = std::filesystem::path(programFiles) / L"NVIDIA\\CUDNN";
    std::error_code ec;
    if (!std::filesystem::is_directory(cudnnRoot, ec)) return;
    for (const auto& version : std::filesystem::directory_iterator(cudnnRoot, ec)) {
        if (ec || !version.is_directory(ec)) continue;
        const auto bin = version.path() / L"bin";
        for (const auto& candidate : { bin / L"13.5\\x64" }) {
            if (std::filesystem::exists(candidate / L"cudnn64_9.dll"))
                AddRuntimeDllDirectory(candidate.wstring());
        }
    }
}

// Mirror ONNX Runtime's Windows preload order. In particular, cuDNN 9 is split
// across several DLLs; loading the umbrella DLL alone is not sufficient.
void PreloadDllsFromDirectory(const std::filesystem::path& directory,
                              std::initializer_list<const wchar_t*> names) {
    static std::vector<HMODULE> loadedHandles; // Keep DLLs loaded for the process lifetime.
    static std::vector<std::wstring> loadedPaths;
    if (!std::filesystem::is_directory(directory)) return;

    for (const wchar_t* name : names) {
        const auto path = (directory / name).wstring();
        if (std::find(loadedPaths.begin(), loadedPaths.end(), path) != loadedPaths.end())
            continue;
        if (!std::filesystem::exists(path)) continue;

        HMODULE module = LoadLibraryExW(
            path.c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
            LOAD_LIBRARY_SEARCH_DEFAULT_DIRS |
            LOAD_LIBRARY_SEARCH_USER_DIRS);
        if (!module) module = LoadLibraryW(path.c_str());
        if (module) {
            loadedHandles.push_back(module);
            loadedPaths.push_back(path);
        }
    }
}

void PreloadCudaAndCudnnDlls() {
    wchar_t value[32767]{};
    DWORD n = GetEnvironmentVariableW(L"CUDA_PATH", value, static_cast<DWORD>(std::size(value)));
    if (n && n < std::size(value)) {
        const std::filesystem::path root(value);
        const auto cudaBin = root / L"bin\\x64";
        const auto cudaBinFallback = root / L"bin";
        const std::initializer_list<const wchar_t*> cudaDlls = {
            L"cublasLt64_13.dll", L"cublas64_13.dll",
            L"cufft64_12.dll", L"cudart64_13.dll"
        };
        PreloadDllsFromDirectory(cudaBin, cudaDlls);
        PreloadDllsFromDirectory(cudaBinFallback, cudaDlls);
    }

    std::vector<std::filesystem::path> cudnnDirectories;
    n = GetEnvironmentVariableW(L"CUDNN_ROOT", value, static_cast<DWORD>(std::size(value)));
    if (n && n < std::size(value)) {
        const std::filesystem::path root(value);
        cudnnDirectories.insert(cudnnDirectories.end(), {
            root, root / L"bin\\13.5\\x64"
        });
    }

    wchar_t programFiles[MAX_PATH]{};
    n = GetEnvironmentVariableW(L"ProgramFiles", programFiles, MAX_PATH);
    if (n && n < MAX_PATH) {
        const auto cudnnRoot = std::filesystem::path(programFiles) / L"NVIDIA\\CUDNN";
        std::error_code ec;
        if (std::filesystem::is_directory(cudnnRoot, ec)) {
            for (const auto& version : std::filesystem::directory_iterator(cudnnRoot, ec)) {
                if (ec || !version.is_directory(ec)) continue;
                const auto bin = version.path() / L"bin";
                cudnnDirectories.insert(cudnnDirectories.end(), {
                    bin / L"13.5\\x64"
                });
            }
        }
    }

    const std::initializer_list<const wchar_t*> cudnnDlls = {
        L"cudnn_engines_runtime_compiled64_9.dll",
        L"cudnn_engines_precompiled64_9.dll",
        L"cudnn_heuristic64_9.dll",
        L"cudnn_ops64_9.dll",
        L"cudnn_adv64_9.dll",
        L"cudnn_graph64_9.dll",
        L"cudnn64_9.dll",
        L"cudnn_engines_tensor_ir64_9.dll"
    };
    for (const auto& directory : cudnnDirectories)
        PreloadDllsFromDirectory(directory, cudnnDlls);
}
}

FrameInterpolationEngine::~FrameInterpolationEngine() { Stop(); }

bool FrameInterpolationEngine::Start(const std::wstring& modelPath, bool requireCuda,
                                     std::wstring& error) {
    Stop();
#ifndef FRAMEFORGE_WITH_ONNXRUNTIME
    (void)modelPath; (void)requireCuda;
    error = L"FrameForge was built without ONNX Runtime. Run Setup-AI.bat and rebuild.";
    std::lock_guard lock(mutex_);
    status_ = error;
    return false;
#else
    try {
        if (requireCuda) { ConfigureCudaDllSearchPath(); PreloadCudaAndCudnnDlls(); }
        if (!std::filesystem::exists(modelPath)) {
            error = L"RIFE model not found: " + modelPath + L". Run Setup-AI.bat.";
            std::lock_guard lock(mutex_); status_ = error; return false;
        }
        env_ = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "FrameForge-RIFE");
        Ort::SessionOptions options;
        options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        options.SetIntraOpNumThreads(1);
        options.SetInterOpNumThreads(1);
        if (requireCuda) {
            // Use ONNX Runtime's public C API V2 provider interface. The old
            // cuda_provider_factory.h is not shipped in the official NuGet SDK.
            const OrtApi& api = Ort::GetApi();
            OrtCUDAProviderOptionsV2* cudaOptions = nullptr;
            Ort::ThrowOnError(api.CreateCUDAProviderOptions(&cudaOptions));
            try {
                Ort::ThrowOnError(api.SessionOptionsAppendExecutionProvider_CUDA_V2(
                    static_cast<OrtSessionOptions*>(options), cudaOptions));
            } catch (...) {
                api.ReleaseCUDAProviderOptions(cudaOptions);
                throw;
            }
            api.ReleaseCUDAProviderOptions(cudaOptions);
        }
        session_ = std::make_unique<Ort::Session>(*env_, modelPath.c_str(), options);
        useCuda_ = requireCuda;

        Ort::AllocatorWithDefaultOptions allocator;
        if (session_->GetInputCount() != 3 || session_->GetOutputCount() != 1)
            throw std::runtime_error("Expected RIFE model with 3 inputs and 1 output.");
        bool img0=false, img1=false, timestep=false, output=false;
        for (size_t i=0;i<session_->GetInputCount();++i) {
            auto name=session_->GetInputNameAllocated(i,allocator);
            const std::string inputName = name.get();
            auto info=session_->GetInputTypeInfo(i).GetTensorTypeAndShapeInfo();
            if (info.GetElementType()!=ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)
                throw std::runtime_error("RIFE inputs must be float32 tensors.");
            const auto shape=info.GetShape();
            if (inputName=="img0" || inputName=="img1") {
                if (shape.size()!=4 || (shape[1]>0 && shape[1]!=3))
                    throw std::runtime_error("RIFE image inputs must have NCHW shape [1,3,H,W].");
                if (inputName=="img0") img0=true; else img1=true;
            } else if (inputName=="timestep") {
                if (shape.size()!=1)
                    throw std::runtime_error("RIFE v4.9 timestep input must be rank 1.");
                timestep=true;
            }
        }
        auto outputName=session_->GetOutputNameAllocated(0,allocator);
        const std::string outputTensorName = outputName.get();
        auto outputInfo=session_->GetOutputTypeInfo(0).GetTensorTypeAndShapeInfo();
        if (outputInfo.GetElementType()!=ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT ||
            outputInfo.GetShape().size()!=4)
            throw std::runtime_error("RIFE output must be a float32 NCHW tensor.");
        output=(outputTensorName=="output" || outputTensorName=="frame");
        if (!img0 || !img1 || !timestep || !output)
            throw std::runtime_error("Model tensor names do not match supported RIFE schema (img0, img1, timestep -> output/frame).");

        running_=true;
        ready_=true;
        {
            std::lock_guard lock(mutex_);
            pending_={}; previous_={}; latestOutput_={}; completedOutputs_.clear(); nextOutputSequence_=0; lastReadSequence_=0;
            status_=L"RIFE 4.9 loaded. CUDA selected; live resolution profile enabled.";
        }
        worker_=std::thread(&FrameInterpolationEngine::Worker,this);
        return true;
    } catch (const Ort::Exception& e) {
        const std::string message=e.what();
        error=L"ONNX Runtime: " + std::wstring(message.begin(),message.end());
    } catch (const std::exception& e) {
        const std::string message=e.what();
        error=L"RIFE model validation: " + std::wstring(message.begin(),message.end());
    }
    running_=false;
    session_.reset(); env_.reset();
    useCuda_ = false;
    { std::lock_guard lock(mutex_); status_=error; }
    ready_=false;
    return false;
#endif
}

void FrameInterpolationEngine::Stop() {
    running_=false;
    cv_.notify_all();
    if(worker_.joinable()) worker_.join();
    ready_=false;
#ifdef FRAMEFORGE_WITH_ONNXRUNTIME
    session_.reset(); env_.reset();
    useCuda_ = false;
#endif
    std::lock_guard lock(mutex_);
    pending_={}; previous_={}; latestOutput_={}; completedOutputs_.clear(); nextOutputSequence_=0; lastReadSequence_=0;
    latestInferenceMs_ = 0.0f;
    latestMetrics_ = {};
    droppedPendingFrames_ = 0;
}

void FrameInterpolationEngine::Submit(const CaptureFrame& frame) {
    if(!ready_ || frame.bgra.empty()) return;
    {
        std::lock_guard lock(mutex_);
        // Latest-frame-wins queue: drop stale work rather than accumulating latency.
        if (!pending_.bgra.empty()) ++droppedPendingFrames_;
        pending_=frame;
    }
    // Both the inference worker and presentation thread wait on this condition
    // variable; notify_all prevents waking only the consumer while the worker sleeps.
    cv_.notify_all();
}

bool FrameInterpolationEngine::GetLatestFrame(CaptureFrame& frame,float& inferenceMs) {
    std::lock_guard lock(mutex_);
    if(latestOutput_.bgra.empty() || latestOutput_.sequence==lastReadSequence_) return false;
    frame=std::move(latestOutput_);
    inferenceMs=latestInferenceMs_;
    lastReadSequence_=latestOutput_.sequence;
    return true;
}

bool FrameInterpolationEngine::GetNextGeneratedFrame(CaptureFrame& frame, float& inferenceMs) {
    std::lock_guard lock(mutex_);
    if (completedOutputs_.empty()) return false;
    frame = std::move(completedOutputs_.front());
    completedOutputs_.pop_front();
    inferenceMs = latestInferenceMs_;
    return true;
}

bool FrameInterpolationEngine::WaitForLatestFrame(CaptureFrame& frame,float& inferenceMs,
                                                    std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    const bool ready = cv_.wait_for(lock, timeout, [&] {
        return !running_ || (!latestOutput_.bgra.empty() &&
            latestOutput_.sequence != lastReadSequence_);
    });
    if (!ready || latestOutput_.bgra.empty() ||
        latestOutput_.sequence == lastReadSequence_) return false;
    frame = std::move(latestOutput_);
    inferenceMs = latestInferenceMs_;
    lastReadSequence_ = latestOutput_.sequence;
    return true;
}

std::wstring FrameInterpolationEngine::GetStatus() {
    std::lock_guard lock(mutex_);
    return status_;
}

FrameInterpolationMetrics FrameInterpolationEngine::GetMetrics() {
    std::lock_guard lock(mutex_);
    FrameInterpolationMetrics metrics = latestMetrics_;
    metrics.droppedPendingFrames = droppedPendingFrames_;
    return metrics;
}

void FrameInterpolationEngine::Worker() {
    while(running_) {
        CaptureFrame current;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock,[&]{return !running_ || !pending_.bgra.empty();});
            if(!running_) break;
            current=std::move(pending_);
            pending_={};
        }
        if(!previous_.bgra.empty() && previous_.width==current.width &&
           previous_.height==current.height && current.sequence==previous_.sequence+1) {
            CaptureFrame generated;
            float ms=0.0f;
            FrameInterpolationMetrics metrics{};
            std::wstring error;
#ifdef FRAMEFORGE_WITH_ONNXRUNTIME
            if(RunRife(previous_,current,generated,ms,metrics,error)) {
                std::lock_guard lock(mutex_);
                generated.sequence=++nextOutputSequence_;
                generated.captureTimestampNs=current.captureTimestampNs;
                generated.sourceFirstSequence=previous_.sequence;
                generated.sourceSecondSequence=current.sequence;
                latestOutput_=generated;
                completedOutputs_.push_back(std::move(generated));
                // Bound memory if inference outpaces the presentation thread.
                // The scheduler will skip a missing pair rather than display
                // stale midpoints out of temporal order.
                while (completedOutputs_.size() > 4) completedOutputs_.pop_front();
                latestInferenceMs_=ms;
                metrics.totalMs = ms;
                metrics.droppedPendingFrames = droppedPendingFrames_;
                latestMetrics_ = metrics;
                status_=L"RIFE interpolation active; stage timings available.";
                cv_.notify_all();
            } else if(!error.empty()) {
                std::lock_guard lock(mutex_); status_=error;
            }
#endif
        }
        previous_=std::move(current);
    }
}

#ifdef FRAMEFORGE_WITH_ONNXRUNTIME
bool FrameInterpolationEngine::RunRife(const CaptureFrame& a,const CaptureFrame& b,
                                        CaptureFrame& out,float& elapsedMs,
                                        FrameInterpolationMetrics& metrics,std::wstring& error) {
    using clock=std::chrono::steady_clock;
    const auto started=clock::now();
    try {
        // Performance mode runs at quarter linear resolution by default, then
        // reconstructs the midpoint at the captured output dimensions.
        const int width=a.width,height=a.height;
        if (width<=0 || height<=0 ||
            a.bgra.size()<static_cast<size_t>(width)*height*4 ||
            b.bgra.size()<static_cast<size_t>(width)*height*4)
            throw std::runtime_error("Input frame dimensions or pixel buffers are invalid.");

        // The UI can change this between inferences without restarting the engine:
        // 4 = maximum performance (1/16 pixels), 3 = balanced (1/9 pixels),
        // 2 = quality (1/4 pixels). Values are clamped to supported profiles.
        int scale = 4;
        bool autoScale = false;
        wchar_t scaleValue[16]{};
        const DWORD scaleLength = GetEnvironmentVariableW(
            L"FRAMEFORGE_RIFE_SCALE", scaleValue, ARRAYSIZE(scaleValue));
        if (scaleLength == 1 && scaleValue[0] == L'0') {
            autoScale = true;
            scale = adaptiveScale_;
        } else if (scaleLength == 1 && scaleValue[0] >= L'2' && scaleValue[0] <= L'4') {
            scale = scaleValue[0] - L'0';
        }
        const int inferenceW=(width+scale-1)/scale;
        const int inferenceH=(height+scale-1)/scale;
        const int paddedW=(inferenceW+63)&~63;
        const int paddedH=(inferenceH+63)&~63;
        const size_t plane=static_cast<size_t>(paddedW)*paddedH;
        input0Scratch_.resize(plane*3);
        input1Scratch_.resize(plane*3);
        auto& input0=input0Scratch_;
        auto& input1=input1Scratch_;

        // Area-average each source footprint. This reduces aliasing while
        // keeping the larger downsample modes inexpensive and deterministic.
        const float sampleWeight=1.0f/static_cast<float>(scale*scale);
        auto packScaled=[&](const CaptureFrame& src,std::vector<float>& dst) {
            // Rows are independent: spread CPU-side BGRA -> planar NCHW
            // conversion across the available cores instead of serializing it
            // on the inference worker. Cap at 8 to avoid oversubscribing CPUs.
            ParallelRows(paddedH, [&](int y) {
                const int iy=(std::min)(y,inferenceH-1);
                for(int x=0;x<paddedW;++x) {
                    const int ix=(std::min)(x,inferenceW-1);
                    float r=0.0f,g=0.0f,bl=0.0f;
                    for(int oy=0;oy<scale;++oy) for(int ox=0;ox<scale;++ox) {
                        const int sx=(std::min)(ix*scale+ox,width-1);
                        const int sy=(std::min)(iy*scale+oy,height-1);
                        const auto* px=src.bgra.data()+(static_cast<size_t>(sy)*width+sx)*4;
                        r+=px[2]; g+=px[1]; bl+=px[0];
                    }
                    const size_t i=static_cast<size_t>(y)*paddedW+x;
                    dst[i]=(r*sampleWeight)/255.0f;
                    dst[plane+i]=(g*sampleWeight)/255.0f;
                    dst[plane*2+i]=(bl*sampleWeight)/255.0f;
                }
            });
        };
        packScaled(a,input0); packScaled(b,input1);
        const auto preprocessFinished = clock::now();
        metrics.preprocessMs = std::chrono::duration<float,std::milli>(
            preprocessFinished - started).count();

        const std::array<int64_t,4> imageShape{1,3,paddedH,paddedW};
        const std::array<int64_t,1> timeShape{1};
        float timestep=0.5f;
        auto memory=Ort::MemoryInfo::CreateCpu(OrtArenaAllocator,OrtMemTypeDefault);
        std::vector<Ort::Value> inputs;
        inputs.emplace_back(Ort::Value::CreateTensor<float>(memory,input0.data(),input0.size(),imageShape.data(),imageShape.size()));
        inputs.emplace_back(Ort::Value::CreateTensor<float>(memory,input1.data(),input1.size(),imageShape.data(),imageShape.size()));
        inputs.emplace_back(Ort::Value::CreateTensor<float>(memory,&timestep,1,timeShape.data(),timeShape.size()));
        const char* names[]={"img0","img1","timestep"};
        Ort::AllocatorWithDefaultOptions allocator;
        auto outName=session_->GetOutputNameAllocated(0,allocator);
        const char* outputs[]={outName.get()};
        const auto ortStarted = clock::now();
        std::vector<Ort::Value> result;
        if (useCuda_) {
            // Bind the model output to CUDA memory explicitly. Input tensors are
            // still CPU-backed in this stage; ONNX Runtime transfers them to the
            // CUDA provider. CopyOutputsToCpu performs the explicit output copy
            // needed by the current CPU BGRA reconstruction path.
            Ort::IoBinding binding(*session_);
            binding.BindInput(names[0], inputs[0]);
            binding.BindInput(names[1], inputs[1]);
            binding.BindInput(names[2], inputs[2]);
            Ort::MemoryInfo cudaOutputMemory(
                "Cuda", OrtAllocatorType::OrtDeviceAllocator, 0, OrtMemTypeDefault);
            binding.BindOutput(outputs[0], cudaOutputMemory);
            session_->Run(Ort::RunOptions{nullptr}, binding);
            binding.SynchronizeOutputs();
            result = binding.CopyOutputsToCpu();
        } else {
            result = session_->Run(Ort::RunOptions{nullptr}, names,
                inputs.data(), inputs.size(), outputs, 1);
        }
        const auto ortFinished = clock::now();
        metrics.ortRunMs = std::chrono::duration<float,std::milli>(
            ortFinished - ortStarted).count();
        auto info=result[0].GetTensorTypeAndShapeInfo();
        auto shape=info.GetShape();
        if(shape.size()!=4 || shape[0]!=1 || shape[1]!=3 ||
           shape[2]<inferenceH || shape[3]<inferenceW)
            throw std::runtime_error("RIFE returned an unexpected output tensor shape.");

        const float* data=result[0].GetTensorData<float>();
        const size_t outPlane=static_cast<size_t>(shape[2])*shape[3];
        out.width=width; out.height=height;
        out.bgra.resize(static_cast<size_t>(width)*height*4);

        const auto reconstructStarted = clock::now();
        // Bilinearly upscale the generated midpoint back to the captured
        // window's original dimensions so the preview/presenter sees 1080p.
        auto sample=[&](int channel,float fx,float fy) {
            fx=std::clamp(fx,0.0f,static_cast<float>(inferenceW-1));
            fy=std::clamp(fy,0.0f,static_cast<float>(inferenceH-1));
            const int x0=static_cast<int>(fx), y0=static_cast<int>(fy);
            const int x1=(std::min)(x0+1,inferenceW-1);
            const int y1=(std::min)(y0+1,inferenceH-1);
            const float tx=fx-x0, ty=fy-y0;
            const size_t base=static_cast<size_t>(channel)*outPlane;
            const float p00=data[base+static_cast<size_t>(y0)*shape[3]+x0];
            const float p10=data[base+static_cast<size_t>(y0)*shape[3]+x1];
            const float p01=data[base+static_cast<size_t>(y1)*shape[3]+x0];
            const float p11=data[base+static_cast<size_t>(y1)*shape[3]+x1];
            const float top=p00+(p10-p00)*tx;
            const float bottom=p01+(p11-p01)*tx;
            return top+(bottom-top)*ty;
        };

        // Upscaling is also embarrassingly parallel. Each worker writes
        // distinct output rows, so no locks or synchronization are needed.
        ParallelRows(height, [&](int y) {
            const float fy=((static_cast<float>(y)+0.5f)*inferenceH/height)-0.5f;
            for(int x=0;x<width;++x) {
                const float fx=((static_cast<float>(x)+0.5f)*inferenceW/width)-0.5f;
                auto* px=out.bgra.data()+(static_cast<size_t>(y)*width+x)*4;
                px[0]=static_cast<uint8_t>(std::clamp(sample(2,fx,fy),0.0f,1.0f)*255.0f+0.5f);
                px[1]=static_cast<uint8_t>(std::clamp(sample(1,fx,fy),0.0f,1.0f)*255.0f+0.5f);
                px[2]=static_cast<uint8_t>(std::clamp(sample(0,fx,fy),0.0f,1.0f)*255.0f+0.5f);
                px[3]=255;
            }
        });
        const auto finished = clock::now();
        metrics.reconstructMs = std::chrono::duration<float,std::milli>(
            finished - reconstructStarted).count();
        elapsedMs=std::chrono::duration<float,std::milli>(finished-started).count();
        metrics.totalMs = elapsedMs;
        if (autoScale) {
            // Hysteresis avoids profile oscillation. Move toward more detail
            // only with clear headroom; move toward performance as soon as the
            // complete CPU + ONNX + reconstruction path exceeds the 60 FPS budget.
            if (elapsedMs > 18.0f && adaptiveScale_ < 4)
                ++adaptiveScale_;
            else if (elapsedMs < 11.0f && adaptiveScale_ > 2)
                --adaptiveScale_;
        }
        return true;
    } catch(const Ort::Exception& e) {
        const std::string m=e.what(); error=L"Inference failed: "+std::wstring(m.begin(),m.end());
    } catch(const std::exception& e) {
        const std::string m=e.what(); error=L"Inference failed: "+std::wstring(m.begin(),m.end());
    }
    return false;
}
#endif
