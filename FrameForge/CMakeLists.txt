cmake_minimum_required(VERSION 3.24)
project(FrameForge VERSION 0.3.0 LANGUAGES CXX)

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
    src/PerformanceOverlay.h
    src/PerformanceOverlay.cpp
)

target_compile_features(FrameForge PRIVATE cxx_std_20)
target_compile_definitions(FrameForge PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00)
target_link_libraries(FrameForge PRIVATE user32 gdi32 dwmapi d3d11 dxgi xinput9_1_0)
