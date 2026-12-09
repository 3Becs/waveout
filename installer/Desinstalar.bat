@echo off
setlocal
title Desinstalar WaveOut
net session >nul 2>&1
if %errorlevel% neq 0 (
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)
if exist "%CommonProgramFiles%\VST3\WaveOut.vst3" rmdir /S /Q "%CommonProgramFiles%\VST3\WaveOut.vst3"
if exist "%ProgramData%\obs-studio\plugins\waveout" rmdir /S /Q "%ProgramData%\obs-studio\plugins\waveout"
echo WaveOut desinstalado. Si el DAW u OBS estaban abiertos, cierralos y repite.
pause
