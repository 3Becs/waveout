#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Compila «WaveOut»: el plugin VST3 y la fuente de OBS.
# Uso, desde Git Bash:  bash scripts/compilar.sh
#
# La fuente de OBS se compila contra los encabezados de OBS 28 a propósito:
# OBS rechaza los plugins hechos con una versión más nueva que la suya, y así
# carga en OBS 28 y en todos los posteriores.
set -euo pipefail

RAIZ="$(cd "$(dirname "$0")/.." && pwd)"
SDK="$RAIZ/terceros/vst3sdk"
MA="$RAIZ/terceros/miniaudio"
CXX="$(ls "$RAIZ"/terceros/llvm-mingw-2025/llvm-mingw-*/bin/x86_64-w64-mingw32-clang++.exe | head -1)"
OBJ="$RAIZ/build/obj"
SAL="$RAIZ/build/WaveOut.vst3/Contents/x86_64-win"
mkdir -p "$OBJ" "$SAL"

BANDERAS=(-std=c++17 -O2 -DRELEASE=1 -DNDEBUG -DUNICODE -D_UNICODE -DNOMINMAX
          -I"$SDK" -I"$MA" -I"$RAIZ/vst3" -I"$RAIZ/shared" -Wno-multichar -Wno-pragma-pack)

FUENTES_SDK=(
  pluginterfaces/base/funknown.cpp
  pluginterfaces/base/ustring.cpp
  pluginterfaces/base/coreiids.cpp
  base/source/baseiids.cpp
  base/source/fbuffer.cpp
  base/source/fdebug.cpp
  base/source/fobject.cpp
  base/source/fstreamer.cpp
  base/source/fstring.cpp
  base/source/updatehandler.cpp
  base/thread/source/flock.cpp
  public.sdk/source/common/commoniids.cpp
  public.sdk/source/common/pluginview.cpp
  public.sdk/source/main/dllmain.cpp
  public.sdk/source/main/moduleinit.cpp
  public.sdk/source/main/pluginfactory.cpp
  public.sdk/source/vst/vstaudioeffect.cpp
  public.sdk/source/vst/vstbus.cpp
  public.sdk/source/vst/vstcomponent.cpp
  public.sdk/source/vst/vstcomponentbase.cpp
  public.sdk/source/vst/vsteditcontroller.cpp
  public.sdk/source/vst/vstinitiids.cpp
  public.sdk/source/vst/vstparameters.cpp
)

OBJETOS=()
compila() { # fuente, objeto
  if [ ! -f "$2" ] || [ "$1" -nt "$2" ]; then
    echo "  $(basename "$1")"
    "$CXX" "${BANDERAS[@]}" -c "$1" -o "$2"
  fi
  OBJETOS+=("$2")
}

echo "SDK de VST3:"
for f in "${FUENTES_SDK[@]}"; do
  compila "$SDK/$f" "$OBJ/sdk_$(basename "${f%.cpp}").o"
done

echo "Plugin:"
# Los fuentes propios se recompilan siempre (dependen de enviador.h y canal.h).
rm -f "$OBJ/enviador.o" "$OBJ/plugin.o"
compila "$RAIZ/vst3/enviador.cpp" "$OBJ/enviador.o"
compila "$RAIZ/vst3/plugin.cpp" "$OBJ/plugin.o"

# Datos de versión (nombre del producto y versión) dentro del binario.
WINDRES="$(dirname "$CXX")/x86_64-w64-mingw32-windres.exe"
"$WINDRES" -I "$RAIZ/shared" -O coff -i "$RAIZ/vst3/version.rc" -o "$OBJ/version_vst3.o"

echo "Enlace:"
"$CXX" -shared -static -s -o "$SAL/WaveOut.vst3" "${OBJETOS[@]}" "$OBJ/version_vst3.o"   -lole32 -luuid -lwinmm -lshell32 -lavrt -ladvapi32
ls -la "$SAL/WaveOut.vst3"

# ---------------------------------------------------------------------------
# Fuente de OBS
# ---------------------------------------------------------------------------
BIN="$(dirname "$CXX")"
CC="$BIN/x86_64-w64-mingw32-clang.exe"
LIBOBS="$RAIZ/terceros/obs-studio-28/libobs"
SALOBS="$RAIZ/build/obs"
mkdir -p "$SALOBS"

# Biblioteca de enlace de obs.dll, a partir de la lista de funciones que usa la
# fuente (obs-source/obs.def). No hace falta tener OBS instalado para compilar.
"$BIN/dlltool.exe" -m i386:x86-64 -d "$RAIZ/obs-source/obs.def" -l "$SALOBS/libobs.a" -D obs.dll

"$WINDRES" -I "$RAIZ/shared" -O coff -i "$RAIZ/obs-source/version.rc" -o "$OBJ/version_obs.o"

echo "Fuente de OBS:"
"$CC" -std=c17 -O2 -DNDEBUG -DUNICODE -D_UNICODE -Wall -Wno-unknown-pragmas -Wno-macro-redefined   -I"$RAIZ/obs-source/compat" -I"$LIBOBS" -I"$RAIZ/shared"   -shared -static -s -o "$SALOBS/waveout.dll" "$RAIZ/obs-source/waveout.c" "$OBJ/version_obs.o"   -L"$SALOBS" -lobs -lavrt -ladvapi32
ls -la "$SALOBS/waveout.dll"

# Deja a la vista los recursos de versión que quedaron dentro de cada binario.
"$BIN/llvm-readobj.exe" --coff-resources "$SAL/WaveOut.vst3" "$SALOBS/waveout.dll" | grep -E "^File:|Type:|Name:|Total" || true
