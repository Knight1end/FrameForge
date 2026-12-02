#include "GameWindow.h"
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>

std::wstring GetProcessName(DWORD processId) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return L"Unknown process";

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    std::wstring result = L"Unknown process";

    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (entry.th32ProcessID == processId) {
                result = entry.szExeFile;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return result;
}

static BOOL CALLBACK EnumWindowProc(HWND hwnd, LPARAM parameter) {
    auto* windows = reinterpret_cast<std::vector<GameWindow>*>(parameter);

    if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) != nullptr)
        return TRUE;

    wchar_t title[512]{};
    const int length = GetWindowTextW(hwnd, title, static_cast<int>(std::size(title)));
    if (length <= 0) return TRUE;

    RECT rect{};
    if (!GetWindowRect(hwnd, &rect)) return TRUE;
    if ((rect.right - rect.left) < 160 || (rect.bottom - rect.top) < 100)
        return TRUE;

    DWORD processId = 0;
    GetWindowThreadProcessId(hwnd, &processId);
    if (!processId || processId == GetCurrentProcessId())
        return TRUE;

    const std::wstring processName = GetProcessName(processId);
    if (processName == L"Unknown process")
        return TRUE;

    windows->push_back({ hwnd, title, processName });
    return TRUE;
}

std::vector<GameWindow> FindGameWindows() {
    std::vector<GameWindow> windows;
    EnumWindows(EnumWindowProc, reinterpret_cast<LPARAM>(&windows));
    std::sort(windows.begin(), windows.end(),
        [](const GameWindow& a, const GameWindow& b) {
            return a.title < b.title;
        });
    return windows;
}
