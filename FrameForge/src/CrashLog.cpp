#include "CrashLog.h"

#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <string>
#include <sstream>
#include <iomanip>

namespace {
std::string LogPath() {
    wchar_t exePath[MAX_PATH]{};
    DWORD length = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (length == 0 || length >= MAX_PATH)
        return "crash.log";

    std::wstring path(exePath, length);
    const size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos)
        path.resize(slash + 1);
    else
        path.clear();

    path += L"crash.log";

    int needed = WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1,
                                     nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return "crash.log";
    std::string utf8(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1,
                        utf8.data(), needed, nullptr, nullptr);
    utf8.resize(static_cast<size_t>(needed - 1));
    return utf8;
}

void Append(const std::string& line) {
    const std::string path = LogPath();
    HANDLE file = CreateFileA(path.c_str(), FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;

    DWORD written = 0;
    WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    CloseHandle(file);
}

std::string Timestamp() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buffer[64]{};
    std::snprintf(buffer, sizeof(buffer),
        "%04u-%02u-%02u %02u:%02u:%02u.%03u",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
        st.wSecond, st.wMilliseconds);
    return buffer;
}

LONG WINAPI CrashExceptionFilter(EXCEPTION_POINTERS* info) {
    std::ostringstream out;
    out << "[" << Timestamp() << "] FATAL Windows exception\n";
    if (info && info->ExceptionRecord) {
        out << "Exception code: 0x" << std::hex
            << info->ExceptionRecord->ExceptionCode << "\n";
        out << "Exception address: 0x" << std::hex
            << reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress)
            << "\n";
        out << "Exception flags: 0x" << std::hex
            << info->ExceptionRecord->ExceptionFlags << "\n";
    }
    out << "Thread ID: " << std::dec << GetCurrentThreadId() << "\n\n";
    Append(out.str());
    return EXCEPTION_EXECUTE_HANDLER;
}

void TerminateHandler() {
    Append("[" + Timestamp() + "] FATAL: std::terminate called\n\n");
    std::abort();
}

void InvalidParameterHandler(const wchar_t*, const wchar_t*,
                             const wchar_t*, unsigned int, uintptr_t) {
    Append("[" + Timestamp() + "] FATAL: invalid CRT parameter\n\n");
    std::abort();
}

void PureCallHandler() {
    Append("[" + Timestamp() + "] FATAL: pure virtual function call\n\n");
    std::abort();
}
}

void WriteLog(const char* message) {
    if (!message) return;
    Append("[" + Timestamp() + "] " + message + "\n");
}

void InstallCrashLogging() {
    SetUnhandledExceptionFilter(CrashExceptionFilter);
    std::set_terminate(TerminateHandler);
    _set_invalid_parameter_handler(InvalidParameterHandler);
    _set_purecall_handler(PureCallHandler);
    WriteLog("FrameForge started. Crash logging installed.");
}
