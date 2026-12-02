#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

#pragma comment(lib, "psapi.lib")

namespace {
struct WindowChoice { HWND hwnd{}; std::wstring title; };
BOOL CALLBACK EnumTargetWindows(HWND hwnd, LPARAM parameter) {
    auto* choices = reinterpret_cast<std::vector<WindowChoice>*>(parameter);
    DWORD processId = 0;
    GetWindowThreadProcessId(hwnd, &processId);
    if (processId != GetCurrentProcessId() && IsWindowVisible(hwnd)) {
        wchar_t title[512]{};
        GetWindowTextW(hwnd, title, ARRAYSIZE(title));
        if (title[0]) choices->push_back({hwnd, title});
    }
    return TRUE;
}

std::wstring GetProcessName(HANDLE process) {
    wchar_t path[MAX_PATH]{};
    if (!GetModuleFileNameExW(process, nullptr, path, ARRAYSIZE(path))) return L"unknown";
    const wchar_t* name = wcsrchr(path, L'\\');
    return name ? name + 1 : path;
}

bool IsBlockedProcess(const std::wstring& name) {
    std::wstring lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), towlower);
    for (const wchar_t* marker : {L"easyanticheat", L"battleye", L"vgc", L"faceit", L"xigncode", L"anticheat"})
        if (lower.find(marker) != std::wstring::npos) return true;
    return false;
}

DWORD FindRemoteModule(DWORD pid, const std::wstring& moduleName) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    DWORD_PTR base = 0;
    if (Module32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szModule, moduleName.c_str()) == 0) {
                base = reinterpret_cast<DWORD_PTR>(entry.modBaseAddr);
                break;
            }
        } while (Module32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return static_cast<DWORD>(base);
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 3 || (_wcsicmp(argv[1], L"install") != 0 && _wcsicmp(argv[1], L"uninstall") != 0)) {
        std::wcerr << L"Usage:\n  FrameForgeHookLoader install <PID> <full-path-to-DLL>\n  FrameForgeHookLoader uninstall <PID> <full-path-to-DLL>\n";
        return 2;
    }
    const bool install = _wcsicmp(argv[1], L"install") == 0;
    const DWORD pid = wcstoul(argv[2], nullptr, 10);
    if (!pid) {
        std::wcerr << L"Invalid PID.\n";
        return 2;
    }
    // DLL path is supplied as the third command-line argument.
    if (argc != 4) {
        std::wcerr << L"Missing DLL path.\n";
        return 2;
    }
    const std::wstring dllPath = argv[3];
    const auto slash = dllPath.find_last_of(L"\\/");
    const std::wstring dllName = slash == std::wstring::npos ? dllPath : dllPath.substr(slash + 1);

    HANDLE process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
        PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);
    if (!process) {
        std::wcerr << L"Could not open target process. Try running both applications at the same privilege level.\n";
        return 1;
    }

    const std::wstring processName = GetProcessName(process);
    if (IsBlockedProcess(processName)) {
        std::wcerr << L"Refusing to attach to a process whose name indicates anti-cheat protection: "
            << processName << L"\n";
        CloseHandle(process);
        return 1;
    }

    std::vector<WindowChoice> windows;
    EnumWindows(EnumTargetWindows, reinterpret_cast<LPARAM>(&windows));
    // EnumWindows above runs in this process; enumerate target HWNDs with a PID filter.
    windows.clear();
    struct EnumContext { DWORD pid; std::vector<WindowChoice>* choices; } context{pid, &windows};
    EnumWindows([](HWND hwnd, LPARAM parameter) -> BOOL {
        auto* ctx = reinterpret_cast<EnumContext*>(parameter);
        DWORD owner = 0;
        GetWindowThreadProcessId(hwnd, &owner);
        if (owner == ctx->pid && IsWindowVisible(hwnd)) {
            wchar_t title[512]{};
            GetWindowTextW(hwnd, title, ARRAYSIZE(title));
            if (title[0]) ctx->choices->push_back({hwnd, title});
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&context));

    if (windows.empty()) {
        std::wcerr << L"No visible top-level window found for " << processName << L".\n";
        CloseHandle(process);
        return 1;
    }
    if (windows.size() > 1) {
        std::wcout << L"Target windows:\n";
        for (size_t i = 0; i < windows.size(); ++i)
            std::wcout << L"  " << i << L": " << windows[i].title
                << L" (HWND 0x" << std::hex << reinterpret_cast<std::uintptr_t>(windows[i].hwnd)
                << std::dec << L")\n";
        std::wcout << L"Select window index: ";
        size_t selected = 0;
        std::wcin >> selected;
        if (selected >= windows.size()) {
            std::wcerr << L"Invalid window selection.\n";
            CloseHandle(process);
            return 2;
        }
        std::rotate(windows.begin(), windows.begin() + selected, windows.begin() + selected + 1);
    }

    std::wcout << L"Target: " << processName << L" — " << windows.front().title << L"\n";
    if (install) {
        std::wcout << L"This loads an experimental DXGI telemetry DLL into the selected process.\n"
            << L"Continue only for an offline single-player application with no anti-cheat active.\n"
            << L"Type OFFLINE to confirm: ";
        std::wstring confirmation;
        std::wcin >> confirmation;
        if (confirmation != L"OFFLINE") {
            std::wcout << L"Cancelled.\n";
            CloseHandle(process);
            return 0;
        }

        const SIZE_T bytes = (dllPath.size() + 1) * sizeof(wchar_t);
        void* remotePath = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!remotePath || !WriteProcessMemory(process, remotePath, dllPath.c_str(), bytes, nullptr)) {
            std::wcerr << L"Could not transfer DLL path to target process.\n";
            if (remotePath) VirtualFreeEx(process, remotePath, 0, MEM_RELEASE);
            CloseHandle(process);
            return 1;
        }
        HANDLE loadThread = CreateRemoteThread(process, nullptr, 0,
            reinterpret_cast<LPTHREAD_START_ROUTINE>(LoadLibraryW), remotePath, 0, nullptr);
        if (!loadThread) {
            std::wcerr << L"Could not start DLL load in target process.\n";
            VirtualFreeEx(process, remotePath, 0, MEM_RELEASE);
            CloseHandle(process);
            return 1;
        }
        WaitForSingleObject(loadThread, INFINITE);
        CloseHandle(loadThread);
        VirtualFreeEx(process, remotePath, 0, MEM_RELEASE);

        // Wait briefly for the target loader to publish its module list.
        DWORD remoteBase = 0;
        for (int attempt = 0; attempt < 20 && !remoteBase; ++attempt) {
            Sleep(50);
            remoteBase = FindRemoteModule(pid, dllName);
        }
        HMODULE localModule = LoadLibraryW(dllPath.c_str());
        FARPROC localInstall = localModule ? GetProcAddress(localModule, "FrameForgeInstallPresentHook") : nullptr;
        if (!remoteBase || !localInstall) {
            std::wcerr << L"DLL loaded, but the exported install function could not be resolved.\n";
            if (localModule) FreeLibrary(localModule);
            CloseHandle(process);
            return 1;
        }
        const auto offset = reinterpret_cast<std::uintptr_t>(localInstall) -
            reinterpret_cast<std::uintptr_t>(localModule);
        auto remoteInstall = reinterpret_cast<LPTHREAD_START_ROUTINE>(
            static_cast<std::uintptr_t>(remoteBase) + offset);
        HANDLE installThread = CreateRemoteThread(process, nullptr, 0, remoteInstall,
            windows.front().hwnd, 0, nullptr);
        if (!installThread) {
            std::wcerr << L"DLL loaded, but hook installation could not be started.\n";
            FreeLibrary(localModule);
            CloseHandle(process);
            return 1;
        }
        WaitForSingleObject(installThread, INFINITE);
        DWORD installed = 0;
        GetExitCodeThread(installThread, &installed);
        CloseHandle(installThread);
        FreeLibrary(localModule);
        if (!installed) {
            std::wcerr << L"Present hook installation failed.\n";
            CloseHandle(process);
            return 1;
        }
        std::wcout << L"Present telemetry hook installed. Log: %TEMP%\\FrameForge-Present-"
            << pid << L".log\n";
    } else {
        const DWORD remoteBase = FindRemoteModule(pid, dllName);
        HMODULE localModule = LoadLibraryW(dllPath.c_str());
        FARPROC localUninstall = localModule ? GetProcAddress(localModule, "FrameForgeUninstallPresentHook") : nullptr;
        if (!remoteBase || !localUninstall) {
            std::wcerr << L"Could not locate the loaded hook DLL or uninstall export.\n";
            if (localModule) FreeLibrary(localModule);
            CloseHandle(process);
            return 1;
        }
        const auto offset = reinterpret_cast<std::uintptr_t>(localUninstall) -
            reinterpret_cast<std::uintptr_t>(localModule);
        auto remoteUninstall = reinterpret_cast<LPTHREAD_START_ROUTINE>(
            static_cast<std::uintptr_t>(remoteBase) + offset);
        HANDLE uninstallThread = CreateRemoteThread(process, nullptr, 0, remoteUninstall, nullptr, 0, nullptr);
        if (!uninstallThread) {
            std::wcerr << L"Could not start hook removal.\n";
            FreeLibrary(localModule);
            CloseHandle(process);
            return 1;
        }
        WaitForSingleObject(uninstallThread, INFINITE);
        CloseHandle(uninstallThread);
        FreeLibrary(localModule);
        std::wcout << L"Hook removal requested. The DLL remains loaded until the target exits.\n";
    }

    CloseHandle(process);
    return 0;
}
