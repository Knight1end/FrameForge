@echo off
setlocal
title FrameForge - Remove in-game RIFE
echo.
set /p TARGET_PID=Enter the game's process ID (PID): 
if "%TARGET_PID%"=="" (
  echo No PID entered.
  pause
  exit /b 2
)
"%~dp0FrameForgeHookLoader.exe" uninstall "%TARGET_PID%" "%~dp0FrameForgePresentHook.dll"
pause
