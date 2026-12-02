#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <iostream>
#include <string>
#include <vector>

#pragma comment(lib, "psapi.lib")

namespace {
struct WindowChoice {
    HWND hwnd{};
    DWORD pid{};
    std::wstring title;
    std::wstring process;
};

std::wstring GetProcessName(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!process) return L"unknown";
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameExW(process, nullptr, path, ARRAYSIZE(path));
    CloseHandle(process);
    if (!length) return L"unknown";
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

std::uintptr_t FindRemoteModule(DWORD pid, const std::wstring& moduleName) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    std::uintptr_t base = 0;
    if (Module32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szModule, moduleName.c_str()) == 0) {
                base = reinterpret_cast<DWORD_PTR>(entry.modBaseAddr);
                break;
            }
        } while (Module32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return base;
}

std::vector<WindowChoice> EnumerateVisibleWindows() {
    std::vector<WindowChoice> choices;
    EnumWindows([](HWND hwnd, LPARAM parameter) -> BOOL {
        if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) != nullptr)
            return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (!pid || pid == GetCurrentProcessId()) return TRUE;
        wchar_t title[512]{};
        if (!GetWindowTextW(hwnd, title, ARRAYSIZE(title)) || !title[0])
            return TRUE;
        const std::wstring processName = GetProcessName(pid);
        if (processName == L"unknown") return TRUE;
        auto* list = reinterpret_cast<std::vector<WindowChoice>*>(parameter);
        list->push_back({hwnd, pid, title, processName});
        return TRUE;
    }, reinterpret_cast<LPARAM>(&choices));
    return choices;
}
}

int wmain(int argc, wchar_t** argv) {
    const bool install = argc >= 2 && _wcsicmp(argv[1], L"install") == 0;
    const bool uninstall = argc >= 2 && _wcsicmp(argv[1], L"uninstall") == 0;
    const bool autoSelect = install && argc == 4 && _wcsicmp(argv[2], L"--select") == 0;
    const bool fromWindow = install && argc == 5 && _wcsicmp(argv[2], L"--window") == 0;
    const bool legacyPid = (install || uninstall) && argc == 4 && !autoSelect;
    if (!autoSelect && !fromWindow && !legacyPid) {
        std::wcerr << L"Usage:\n"
            << L"  FrameForgeHookLoader install --select <full-path-to-DLL>\n"
            << L"  FrameForgeHookLoader install --window <HWND> <full-path-to-DLL>\n"
            << L"  FrameForgeHookLoader install <PID> <full-path-to-DLL>\n"
            << L"  FrameForgeHookLoader uninstall <PID> <full-path-to-DLL>\n";
        return 2;
    }

    DWORD pid = 0;
    HWND preferredWindow = nullptr;
    if (fromWindow) {
        wchar_t* end = nullptr;
        const auto raw = _wcstoui64(argv[3], &end, 0);
        preferredWindow = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(raw));
        if (!raw || !end || *end != L'\0' || !IsWindow(preferredWindow)) {
            std::wcerr << L"Invalid or expired window handle. Refresh the game list and try again.\n";
            return 2;
        }
        GetWindowThreadProcessId(preferredWindow, &pid);
        if (!pid) {
            std::wcerr << L"Could not resolve the selected window's process.\n";
            return 1;
        }
    } else if (autoSelect) {
        auto choices = EnumerateVisibleWindows();
        if (choices.empty()) {
            std::wcerr << L"No visible application windows found. Start the offline test game first.\n";
            return 1;
        }
        std::wcout << L"Detected application windows (select the game window, not FrameForge):\n";
        for (size_t i = 0; i < choices.size(); ++i) {
            std::wcout << L"  " << i << L": " << choices[i].process << L" — " << choices[i].title
                << L" [PID " << choices[i].pid << L"]\n";
        }
        std::wcout << L"Select game window number: ";
        size_t selected = 0;
        if (!(std::wcin >> selected) || selected >= choices.size()) {
            std::wcerr << L"Invalid window selection.\n";
            return 2;
        }
        pid = choices[selected].pid;
        preferredWindow = choices[selected].hwnd;
    } else {
        wchar_t* end = nullptr;
        const unsigned long parsed = wcstoul(argv[2], &end, 10);
        if (!parsed || !end || *end != L'\0') {
            std::wcerr << L"Invalid PID.\n";
            return 2;
        }
        pid = static_cast<DWORD>(parsed);
    }

    const std::wstring dllPath = fromWindow ? argv[4] : argv[3];
    const auto slash = dllPath.find_last_of(L"\\/");
    const std::wstring dllName = slash == std::wstring::npos ? dllPath : dllPath.substr(slash + 1);

    HANDLE process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
        PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);
    if (!process) {
        std::wcerr << L"Could not open target process. Run FrameForge at the same privilege level as the target. Win32 error: "
            << GetLastError() << L"\n";
        return 1;
    }

    BOOL targetWow64 = FALSE;
    BOOL loaderWow64 = FALSE;
    if (IsWow64Process(process, &targetWow64) && IsWow64Process(GetCurrentProcess(), &loaderWow64)) {
        if (targetWow64 != loaderWow64) {
            std::wcerr << L"Architecture mismatch: FrameForgeHookLoader and the selected game must both be x64 or both be x86.\n";
            CloseHandle(process);
            return 1;
        }
    }

    const std::wstring processName = GetProcessName(pid);
    if (IsBlockedProcess(processName)) {
        std::wcerr << L"Refusing to attach to a process whose name indicates anti-cheat protection: "
            << processName << L"\n";
        CloseHandle(process);
        return 1;
    }

    std::vector<WindowChoice> windows;
    if (preferredWindow && IsWindow(preferredWindow)) {
        wchar_t title[512]{};
        GetWindowTextW(preferredWindow, title, ARRAYSIZE(title));
        windows.push_back({preferredWindow, pid, title[0] ? title : L"Selected application window", processName});
    } else {
        struct EnumContext { DWORD pid; std::vector<WindowChoice>* choices; } context{pid, &windows};
        EnumWindows([](HWND hwnd, LPARAM parameter) -> BOOL {
            auto* ctx = reinterpret_cast<EnumContext*>(parameter);
            DWORD owner = 0;
            GetWindowThreadProcessId(hwnd, &owner);
            if (owner == ctx->pid && IsWindowVisible(hwnd)) {
                wchar_t title[512]{};
                GetWindowTextW(hwnd, title, ARRAYSIZE(title));
                if (title[0]) ctx->choices->push_back({hwnd, ctx->pid, title, L""});
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&context));
    }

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
        if (!(std::wcin >> selected) || selected >= windows.size()) {
            std::wcerr << L"Invalid window selection.\n";
            CloseHandle(process);
            return 2;
        }
        std::rotate(windows.begin(), windows.begin() + selected, windows.begin() + selected + 1);
    }

    std::wcout << L"Target: " << processName << L" — " << windows.front().title
        << L" [PID " << pid << L"]\n";
    if (install) {
        std::wcout << L"This loads the experimental presentation/RIFE test DLL into the selected process.\n"
            << L"Use only with offline single-player software. Never attach to multiplayer, protected, or anti-cheat-enabled games.\n"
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
        SIZE_T written = 0;
        if (!remotePath || !WriteProcessMemory(process, remotePath, dllPath.c_str(), bytes, &written) || written != bytes) {
            std::wcerr << L"Could not transfer DLL path to target process. Win32 error: " << GetLastError() << L"\n";
            if (remotePath) VirtualFreeEx(process, remotePath, 0, MEM_RELEASE);
            CloseHandle(process);
            return 1;
        }
        // Resolve LoadLibraryW relative to the target process's own kernel32
        // mapping. Passing the local process's absolute function address is not
        // guaranteed to be valid in another process under ASLR.
        HMODULE localKernel32 = GetModuleHandleW(L"kernel32.dll");
        FARPROC localLoadLibrary = localKernel32 ? GetProcAddress(localKernel32, "LoadLibraryW") : nullptr;
        HMODULE ownerModule = nullptr;
        if (!localLoadLibrary || !GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(localLoadLibrary), &ownerModule)) {
            std::wcerr << L"Could not resolve the module that owns LoadLibraryW.\n";
            VirtualFreeEx(process, remotePath, 0, MEM_RELEASE);
            CloseHandle(process);
            return 1;
        }
        wchar_t ownerPath[MAX_PATH]{};
        if (!GetModuleFileNameW(ownerModule, ownerPath, ARRAYSIZE(ownerPath))) {
            std::wcerr << L"Could not read the local loader module name.\n";
            VirtualFreeEx(process, remotePath, 0, MEM_RELEASE);
            CloseHandle(process);
            return 1;
        }
        const wchar_t* ownerName = wcsrchr(ownerPath, L'\\');
        const std::uintptr_t remoteOwner = FindRemoteModule(pid, ownerName ? ownerName + 1 : ownerPath);
        if (!remoteOwner) {
            std::wcerr << L"Could not find the matching loader module in the target process.\n";
            VirtualFreeEx(process, remotePath, 0, MEM_RELEASE);
            CloseHandle(process);
            return 1;
        }
        const auto loadLibraryOffset = reinterpret_cast<std::uintptr_t>(localLoadLibrary) -
            reinterpret_cast<std::uintptr_t>(ownerModule);
        auto remoteLoadLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(remoteOwner + loadLibraryOffset);
        HANDLE loadThread = CreateRemoteThread(process, nullptr, 0,
            remoteLoadLibrary, remotePath, 0, nullptr);
        if (!loadThread) {
            std::wcerr << L"Could not start DLL load in target process. Win32 error: " << GetLastError() << L"\n";
            VirtualFreeEx(process, remotePath, 0, MEM_RELEASE);
            CloseHandle(process);
            return 1;
        }
        const DWORD waitResult = WaitForSingleObject(loadThread, 15000);
        DWORD loadResult = 0;
        if (waitResult == WAIT_OBJECT_0) GetExitCodeThread(loadThread, &loadResult);
        CloseHandle(loadThread);
        VirtualFreeEx(process, remotePath, 0, MEM_RELEASE);
        if (waitResult != WAIT_OBJECT_0 || loadResult == 0) {
            std::wcerr << L"DLL load failed or timed out. Wait result: " << waitResult
                << L", loader result: " << loadResult << L", Win32 error: " << GetLastError() << L"\n";
            CloseHandle(process);
            return 1;
        }

        std::uintptr_t remoteBase = 0;
        for (int attempt = 0; attempt < 30 && !remoteBase; ++attempt) {
            Sleep(50);
            remoteBase = FindRemoteModule(pid, dllName);
        }
        if (!remoteBase) {
            std::wcerr << L"LoadLibrary returned, but " << dllName << L" was not found in the target module list.\n";
            CloseHandle(process);
            return 1;
        }

        HMODULE localModule = LoadLibraryW(dllPath.c_str());
        FARPROC localInstall = localModule ? GetProcAddress(localModule, "FrameForgeInstallPresentHook") : nullptr;
        if (!remoteBase || !localInstall) {
            std::wcerr << L"DLL loaded, but the exported install function could not be resolved locally.\n";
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
            std::wcerr << L"DLL loaded, but hook installation could not be started. Win32 error: " << GetLastError() << L"\n";
            FreeLibrary(localModule);
            CloseHandle(process);
            return 1;
        }
        const DWORD installWait = WaitForSingleObject(installThread, 15000);
        DWORD installed = 0;
        if (installWait == WAIT_OBJECT_0) GetExitCodeThread(installThread, &installed);
        CloseHandle(installThread);
        FreeLibrary(localModule);
        if (installWait != WAIT_OBJECT_0 || installed == 0) {
            std::wcerr << L"Present hook installation failed or timed out. Wait result: " << installWait
                << L", export result: " << installed << L"\n";
            CloseHandle(process);
            return 1;
        }
        std::wcout << L"Present hook installed. Check %TEMP%\\FrameForge-Present-" << pid
            << L".log for actual RIFE startup and inserted-frame counts.\n";
    } else {
        const std::uintptr_t remoteBase = FindRemoteModule(pid, dllName);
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
            std::wcerr << L"Could not start hook removal. Win32 error: " << GetLastError() << L"\n";
            FreeLibrary(localModule);
            CloseHandle(process);
            return 1;
        }
        WaitForSingleObject(uninstallThread, 15000);
        CloseHandle(uninstallThread);
        FreeLibrary(localModule);
        std::wcout << L"Hook removal requested. The DLL remains loaded until the target exits.\n";
    }

    CloseHandle(process);
    return 0;
}
