#pragma once
#include <windows.h>
#include <string>
#include <vector>

struct GameWindow {
    HWND handle{};
    std::wstring title;
    std::wstring process;
    std::wstring graphicsRuntime;
};

std::vector<GameWindow> FindGameWindows();
std::wstring GetProcessName(DWORD processId);
