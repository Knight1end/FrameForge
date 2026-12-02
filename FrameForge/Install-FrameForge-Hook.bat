@echo off
setlocal
title FrameForge - Install in-game RIFE
echo.
echo FRAMEFORGE IN-GAME RIFE INSTALLER
echo Use only with offline single-player software.
echo Do not use with multiplayer, protected, or anti-cheat-enabled games.
echo.
set /p TARGET_PID=Enter the game's process ID (PID): 
if "%TARGET_PID%"=="" (
  echo No PID entered.
  pause
  exit /b 2
)
if not exist "%~dp0FrameForgeHookLoader.exe" (
  echo FrameForgeHookLoader.exe is missing.
  pause
  exit /b 1
)
if not exist "%~dp0FrameForgePresentHook.dll" (
  echo FrameForgePresentHook.dll is missing.
  pause
  exit /b 1
)
"%~dp0FrameForgeHookLoader.exe" install "%TARGET_PID%" "%~dp0FrameForgePresentHook.dll"
echo.
echo Check %%TEMP%%\FrameForge-Present-%TARGET_PID%.log for RIFE startup and inserted-frame counts.
pause
