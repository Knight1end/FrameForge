#include "GameWindow.h"
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <iterator>
#include <psapi.h>
#include <cwctype>

#pragma comment(lib, "psapi.lib")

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

std::wstring DetectGraphicsRuntime(DWORD processId) {
    HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, processId);
    if (!process) return L"Runtime access denied";

    BOOL targetWow64 = FALSE;
    BOOL currentWow64 = FALSE;
    const bool targetArchKnown = IsWow64Process(process, &targetWow64) != FALSE;
    const bool currentArchKnown = IsWow64Process(GetCurrentProcess(), &currentWow64) != FALSE;
    DWORD moduleFilter = LIST_MODULES_ALL;
    if (targetArchKnown && currentArchKnown) {
        // A 64-bit FrameForge process can inspect either architecture. Use the
        // target's actual module bitness rather than always asking for x64 DLLs.
        moduleFilter = targetWow64 ? LIST_MODULES_32BIT : LIST_MODULES_64BIT;
    }
    HMODULE modules[1024]{};
    DWORD needed = 0;
    std::vector<std::wstring> names;
    if (EnumProcessModulesEx(process, modules, sizeof(modules), &needed, moduleFilter)) {
        const size_t count = (std::min)(static_cast<size_t>(needed / sizeof(HMODULE)), std::size(modules));
        for (size_t i = 0; i < count; ++i) {
            wchar_t path[MAX_PATH]{};
            if (!GetModuleBaseNameW(process, modules[i], path, ARRAYSIZE(path))) continue;
            std::wstring name(path);
            std::transform(name.begin(), name.end(), name.begin(), towlower);
            names.push_back(std::move(name));
        }
    }
    CloseHandle(process);

    auto has = [&](const wchar_t* module) {
        return std::find(names.begin(), names.end(), module) != names.end();
    };
    // These are loaded runtime modules, not proof of which API owns the active
    // swapchain. Vulkan is reported first because some launchers also load DXGI.
    const bool vulkan = has(L"vulkan-1.dll");
    const bool d3d12 = has(L"d3d12.dll");
    const bool d3d11 = has(L"d3d11.dll");
    if (vulkan && d3d12) return L"Vulkan + D3D12 modules loaded";
    if (vulkan && d3d11) return L"Vulkan + D3D11 modules loaded";
    if (vulkan) return L"Vulkan runtime loaded";
    if (d3d12) return L"D3D12 runtime loaded";
    if (d3d11) return L"D3D11 runtime loaded";
    if (has(L"opengl32.dll")) return L"OpenGL runtime loaded";
    return L"Graphics API unknown";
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

    windows->push_back({ hwnd, title, processName, DetectGraphicsRuntime(processId) });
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
