#pragma once

// Installs Windows-level and C/C++ fatal-error handlers.
// Logs are written beside FrameForge.exe as crash.log.
void InstallCrashLogging();
void WriteLog(const char* message);
