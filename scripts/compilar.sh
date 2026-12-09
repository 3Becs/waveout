#!/usr/bin/env bash
# Compila «Cubase a OBS»: el plugin VST3 y la fuente de OBS.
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
SAL="$RAIZ/build/CubaseAOBS.vst3/Contents/x86_64-win"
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

echo "Enlace:"
"$CXX" -shared -static -s -o "$SAL/CubaseAOBS.vst3" "${OBJETOS[@]}"   -lole32 -luuid -lwinmm -lshell32 -lavrt -ladvapi32
ls -la "$SAL/CubaseAOBS.vst3"

# ---------------------------------------------------------------------------
# Fuente de OBS
# ---------------------------------------------------------------------------
BIN="$(dirname "$CXX")"
CC="$BIN/x86_64-w64-mingw32-clang.exe"
LIBOBS="$RAIZ/terceros/obs-studio-28/libobs"
SALOBS="$RAIZ/build/obs"
mkdir -p "$SALOBS"

# Biblioteca de enlace de obs.dll: basta generarla una vez, con cualquier OBS
# instalado (solo se usan cinco funciones que existen desde hace años).
if [ ! -f "$SALOBS/libobs.a" ]; then
  OBSDLL="${OBSDLL:-C:/Program Files/obs-studio/bin/64bit/obs.dll}"
  echo "Biblioteca de enlace de OBS (desde $OBSDLL):"
  (cd "$SALOBS" && "$BIN/gendef.exe" "$OBSDLL" &&     "$BIN/dlltool.exe" -m i386:x86-64 -d obs.def -l libobs.a -D obs.dll)
fi

echo "Fuente de OBS:"
"$CC" -std=c17 -O2 -DNDEBUG -DUNICODE -D_UNICODE -Wall -Wno-unknown-pragmas -Wno-macro-redefined   -I"$RAIZ/obs-source/compat" -I"$LIBOBS" -I"$RAIZ/shared"   -shared -static -s -o "$SALOBS/cubase-a-obs.dll" "$RAIZ/obs-source/cubase_a_obs.c"   -L"$SALOBS" -lobs -lavrt -ladvapi32
ls -la "$SALOBS/cubase-a-obs.dll"
