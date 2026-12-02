cmake_minimum_required(VERSION 3.24)
project(FrameForge VERSION 0.4.0 LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "FrameForge currently targets Windows 10/11 only.")
endif()

add_executable(FrameForge WIN32
    src/main.cpp
    src/CrashLog.cpp
    src/GameWindow.h
    src/GameWindow.cpp
    src/Capture.h
    src/Capture.cpp
    src/FrameInterpolation.h
    src/FrameInterpolation.cpp
    src/PerformanceOverlay.h
    src/PerformanceOverlay.cpp
)

target_compile_features(FrameForge PRIVATE cxx_std_20)
target_compile_definitions(FrameForge PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00)
target_link_libraries(FrameForge PRIVATE user32 gdi32 dwmapi d3d11 dxgi xinput9_1_0)

# Separate opt-in in-process DXGI Present/RIFE prototype. This DLL is not
# linked into the main application and is inert until its exported install
# function is explicitly called inside the selected target process.
option(FRAMEFORGE_BUILD_PRESENT_HOOK "Build the experimental DXGI Present hook DLL" ON)
if(FRAMEFORGE_BUILD_PRESENT_HOOK)
    add_library(FrameForgePresentHook SHARED
        src/PresentHook/PresentHook.cpp
        src/PresentHook/FrameForgePresentHook.h
    )
    target_compile_features(FrameForgePresentHook PRIVATE cxx_std_20)
    target_compile_definitions(FrameForgePresentHook PRIVATE
        FRAMEFORGE_PRESENT_HOOK_EXPORTS UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
        WINVER=0x0A00 _WIN32_WINNT=0x0A00
    )
    target_link_libraries(FrameForgePresentHook PRIVATE d3d11 dxgi user32)

    set_target_properties(FrameForgePresentHook PROPERTIES
        OUTPUT_NAME "FrameForgePresentHook"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/PresentHook"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/PresentHook"
    )
    # Offline D3D11 flip-discard test target for validating the in-process
    # Present hook against a known, deterministic swapchain implementation.
    add_executable(FrameForgeD3D11TestApp WIN32 src/PresentHook/D3D11FlipTestApp.cpp)
    target_compile_features(FrameForgeD3D11TestApp PRIVATE cxx_std_20)
    target_compile_definitions(FrameForgeD3D11TestApp PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00)
    target_link_libraries(FrameForgeD3D11TestApp PRIVATE user32 d3d11 dxgi)

    add_executable(FrameForgeHookLoader src/PresentHook/HookLoader.cpp)
    target_compile_features(FrameForgeHookLoader PRIVATE cxx_std_20)
    target_compile_definitions(FrameForgeHookLoader PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(FrameForgeHookLoader PRIVATE user32 psapi)
    set_target_properties(FrameForgeHookLoader PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/PresentHook"
    )
endif()

# Optional native ONNX Runtime CUDA integration. Setup-AI.ps1 downloads the
# official GPU package; builds without it remain capture-only and say so clearly.
set(FRAMEFORGE_ORT_ROOT "$ENV{ORT_ROOT}" CACHE PATH "ONNX Runtime GPU package root")
if(NOT FRAMEFORGE_ORT_ROOT)
    set(FRAMEFORGE_ORT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/onnxruntime-gpu")
endif()
find_path(ORT_INCLUDE_DIR onnxruntime_cxx_api.h
    PATHS "${FRAMEFORGE_ORT_ROOT}/include" NO_DEFAULT_PATH)
find_library(ORT_LIBRARY onnxruntime
    PATHS "${FRAMEFORGE_ORT_ROOT}/lib" NO_DEFAULT_PATH)
if(ORT_INCLUDE_DIR AND ORT_LIBRARY)
    target_include_directories(FrameForge PRIVATE "${ORT_INCLUDE_DIR}" "${ORT_INCLUDE_DIR}/onnxruntime")
    target_link_libraries(FrameForge PRIVATE "${ORT_LIBRARY}")
    target_compile_definitions(FrameForge PRIVATE FRAMEFORGE_WITH_ONNXRUNTIME=1)
    file(GLOB ORT_RUNTIME_DLLS "${FRAMEFORGE_ORT_ROOT}/lib/*.dll")
    if(ORT_RUNTIME_DLLS)
        add_custom_command(TARGET FrameForge POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${ORT_RUNTIME_DLLS} $<TARGET_FILE_DIR:FrameForge>)
    endif()
    foreach(ORT_NOTICE LICENSE ThirdPartyNotices.txt)
        if(EXISTS "${FRAMEFORGE_ORT_ROOT}/${ORT_NOTICE}")
            add_custom_command(TARGET FrameForge POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${FRAMEFORGE_ORT_ROOT}/${ORT_NOTICE}" "$<TARGET_FILE_DIR:FrameForge>/${ORT_NOTICE}")
        endif()
    endforeach()
    # A tiny CPU smoke test validates the downloaded model and output tensor
    # without requiring an NVIDIA GPU on CI runners.
    add_executable(FrameForgeInferenceSmokeTest
        src/FrameInterpolationSmokeTest.cpp
        src/FrameInterpolation.cpp
    )
    target_compile_features(FrameForgeInferenceSmokeTest PRIVATE cxx_std_20)
    target_compile_definitions(FrameForgeInferenceSmokeTest PRIVATE FRAMEFORGE_WITH_ONNXRUNTIME=1 UNICODE _UNICODE NOMINMAX)
    target_include_directories(FrameForgeInferenceSmokeTest PRIVATE "${ORT_INCLUDE_DIR}" "${ORT_INCLUDE_DIR}/onnxruntime")
    target_link_libraries(FrameForgeInferenceSmokeTest PRIVATE "${ORT_LIBRARY}")
    if(ORT_RUNTIME_DLLS)
        add_custom_command(TARGET FrameForgeInferenceSmokeTest POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${ORT_RUNTIME_DLLS} $<TARGET_FILE_DIR:FrameForgeInferenceSmokeTest>)
    endif()
    message(STATUS "FrameForge: ONNX Runtime found; RIFE CUDA inference enabled")
else()
    message(WARNING "ONNX Runtime GPU package not found. FrameForge will build in capture-only mode. Run Setup-AI.ps1 and reconfigure.")
endif()

# The hook target is declared above, but ONNX Runtime is discovered below it.
# Attach the same RIFE implementation only after the SDK paths are known.
if(TARGET FrameForgePresentHook)
    # Always compile the engine wrapper so telemetry-only builds also link cleanly.
    target_sources(FrameForgePresentHook PRIVATE src/FrameInterpolation.cpp src/Capture.h src/FrameInterpolation.h)
    target_include_directories(FrameForgePresentHook PRIVATE src)
endif()

if(TARGET FrameForgePresentHook AND ORT_INCLUDE_DIR AND ORT_LIBRARY)
    target_include_directories(FrameForgePresentHook PRIVATE "${ORT_INCLUDE_DIR}" "${ORT_INCLUDE_DIR}/onnxruntime")
    target_link_libraries(FrameForgePresentHook PRIVATE "${ORT_LIBRARY}")
    target_compile_definitions(FrameForgePresentHook PRIVATE FRAMEFORGE_WITH_ONNXRUNTIME=1)
    if(ORT_RUNTIME_DLLS)
        add_custom_command(TARGET FrameForgePresentHook POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${ORT_RUNTIME_DLLS} $<TARGET_FILE_DIR:FrameForgePresentHook>)
    endif()
endif()

# Place the separately downloaded RIFE model beside the executable when present.
set(FRAMEFORGE_RIFE_MODEL "${CMAKE_CURRENT_SOURCE_DIR}/models/rife49.onnx")
if(EXISTS "${FRAMEFORGE_RIFE_MODEL}")
    add_custom_command(TARGET FrameForge POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:FrameForge>/models"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${FRAMEFORGE_RIFE_MODEL}" "$<TARGET_FILE_DIR:FrameForge>/models/rife49.onnx"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/models/RIFE-LICENSE.txt" "$<TARGET_FILE_DIR:FrameForge>/models/RIFE-LICENSE.txt")
endif()

if(TARGET FrameForgePresentHook AND ORT_INCLUDE_DIR AND ORT_LIBRARY AND EXISTS "${FRAMEFORGE_RIFE_MODEL}")
    add_custom_command(TARGET FrameForgePresentHook POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:FrameForgePresentHook>/models"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${FRAMEFORGE_RIFE_MODEL}" "$<TARGET_FILE_DIR:FrameForgePresentHook>/models/rife49.onnx"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/models/RIFE-LICENSE.txt" "$<TARGET_FILE_DIR:FrameForgePresentHook>/models/RIFE-LICENSE.txt")
endif()
