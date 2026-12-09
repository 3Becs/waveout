@echo off
setlocal
title Instalar WaveOut
net session >nul 2>&1
if %errorlevel% neq 0 (
  echo Pidiendo permiso de administrador...
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)

set "VST_ORIGEN=%~dp0WaveOut.vst3"
set "VST_DESTINO=%CommonProgramFiles%\VST3\WaveOut.vst3"
set "OBS_ORIGEN=%~dp0OBS\waveout.dll"
set "OBS_DESTINO=%ProgramData%\obs-studio\plugins\waveout\bin\64bit"

if not exist "%VST_ORIGEN%\Contents\x86_64-win\WaveOut.vst3" goto incompleto
if not exist "%OBS_ORIGEN%" goto incompleto

tasklist /FI "IMAGENAME eq obs64.exe" 2>nul | find /I "obs64.exe" >nul
if %errorlevel% equ 0 (
  echo OBS esta abierto. Cierralo y vuelve a ejecutar este instalador.
  pause
  exit /b 1
)

rem Quita la version con el nombre anterior ("Cubase a OBS"), si esta.
if exist "%CommonProgramFiles%\VST3\CubaseAOBS.vst3" rmdir /S /Q "%CommonProgramFiles%\VST3\CubaseAOBS.vst3"
if exist "%ProgramData%\obs-studio\plugins\cubase-a-obs" rmdir /S /Q "%ProgramData%\obs-studio\plugins\cubase-a-obs"

echo Instalando el plugin del DAW (VST3)...
xcopy "%VST_ORIGEN%" "%VST_DESTINO%\" /E /I /Y /Q >nul
if %errorlevel% neq 0 (
  echo Fallo la copia del plugin VST3. Cierra el DAW y vuelve a intentarlo.
  pause
  exit /b 1
)

echo Instalando la fuente de OBS...
if not exist "%OBS_DESTINO%" mkdir "%OBS_DESTINO%"
copy /Y "%OBS_ORIGEN%" "%OBS_DESTINO%\" >nul
if %errorlevel% neq 0 (
  echo Fallo la copia de la fuente de OBS.
  pause
  exit /b 1
)

echo.
echo Listo.
echo   Plugin del DAW:  %VST_DESTINO%
echo   Fuente de OBS:   %OBS_DESTINO%
echo.
echo Siguiente paso:
echo   1. En tu DAW, agrega "WaveOut" como ultimo insert del Master.
echo   2. En OBS, Fuentes -^> + -^> "WaveOut".
echo Los detalles estan en LEEME.txt.
echo.
pause
exit /b 0

:incompleto
echo Faltan archivos junto a este instalador.
echo Descomprime el .zip completo antes de instalar.
pause
exit /b 1
