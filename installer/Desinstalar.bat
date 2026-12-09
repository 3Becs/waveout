@echo off
setlocal
title Desinstalar Cubase a OBS
net session >nul 2>&1
if %errorlevel% neq 0 (
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)
if exist "%CommonProgramFiles%\VST3\CubaseAOBS.vst3" rmdir /S /Q "%CommonProgramFiles%\VST3\CubaseAOBS.vst3"
if exist "%ProgramData%\obs-studio\plugins\cubase-a-obs" rmdir /S /Q "%ProgramData%\obs-studio\plugins\cubase-a-obs"
echo Cubase a OBS desinstalado. Si Cubase u OBS estaban abiertos, cierralos y repite.
pause
