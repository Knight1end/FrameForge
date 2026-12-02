@echo off
setlocal
title FrameForge - Automatic game detection
echo.
echo FRAMEFORGE GAME DETECTION
echo Select an offline single-player application from the detected window list.
echo Multiplayer, protected, and anti-cheat-enabled games are not supported.
echo.
if not exist "%~dp0FrameForgeHookLoader.exe" (
  echo ERROR: FrameForgeHookLoader.exe is missing.
  pause
  exit /b 1
)
if not exist "%~dp0FrameForgePresentHook.dll" (
  echo ERROR: FrameForgePresentHook.dll is missing.
  pause
  exit /b 1
)
"%~dp0FrameForgeHookLoader.exe" install --select "%~dp0FrameForgePresentHook.dll"
set "RESULT=%ERRORLEVEL%"
echo.
if not "%RESULT%"=="0" echo FrameForge could not attach. Read the error above.
if "%RESULT%"=="0" echo Loader completed. Verify hook and generated-frame counters in the PID-specific log.
pause
exit /b %RESULT%
