#pragma once
#include <windows.h>
#include <string>
#include <vector>

struct GameWindow {
    HWND handle{};
    std::wstring title;
    std::wstring process;
};

std::vector<GameWindow> FindGameWindows();
std::wstring GetProcessName(DWORD processId);
