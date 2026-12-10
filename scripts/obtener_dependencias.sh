#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Descarga a terceros/ lo que hace falta para compilar (nada de esto va en el repositorio).
# Uso, desde Git Bash:  bash scripts/obtener_dependencias.sh
set -euo pipefail
RAIZ="$(cd "$(dirname "$0")/.." && pwd)"
T="$RAIZ/terceros"
mkdir -p "$T"

# SDK de VST3 (MIT), con sus submódulos.
if [ ! -d "$T/vst3sdk/public.sdk" ]; then
  echo "SDK de VST3 v3.8.1_build_84"
  git clone --depth 1 --branch v3.8.1_build_84 --recurse-submodules --shallow-submodules \
      https://github.com/steinbergmedia/vst3sdk "$T/vst3sdk"
fi

# miniaudio (dominio público o MIT-0): un solo archivo.
if [ ! -f "$T/miniaudio/miniaudio.h" ]; then
  echo "miniaudio 0.11.26"
  mkdir -p "$T/miniaudio"
  curl -fL --retry 3 --connect-timeout 20 --max-time 300 -o "$T/miniaudio/miniaudio.h" \
      https://raw.githubusercontent.com/mackron/miniaudio/0.11.26/miniaudio.h
fi

# Encabezados de libobs 28.0.0 (GPL): solo la carpeta libobs y la licencia.
if [ ! -d "$T/obs-studio-28/libobs" ]; then
  echo "Encabezados de libobs 28.0.0"
  git clone --depth 1 --branch 28.0.0 --filter=blob:none --sparse \
      https://github.com/obsproject/obs-studio "$T/obs-studio-28"
  git -C "$T/obs-studio-28" sparse-checkout set libobs
  git -C "$T/obs-studio-28" checkout 28.0.0 -- COPYING 2>/dev/null || true
fi

# Compilador: llvm-mingw 20251216 (las versiones más nuevas las bloquea Smart App Control en la PC de 3Becs).
if ! ls "$T"/llvm-mingw-2025/llvm-mingw-*/bin/x86_64-w64-mingw32-clang++.exe >/dev/null 2>&1; then
  echo "llvm-mingw 20251216 (ucrt, x86_64)"
  mkdir -p "$T/llvm-mingw-2025"
  curl -fL --retry 3 --connect-timeout 20 --max-time 300 -o "$T/llvm-mingw-2025/llvm.zip" \
      https://github.com/mstorsjo/llvm-mingw/releases/download/20251216/llvm-mingw-20251216-ucrt-x86_64.zip
  powershell -NoProfile -Command "Expand-Archive -Force '$(cygpath -w "$T/llvm-mingw-2025/llvm.zip")' '$(cygpath -w "$T/llvm-mingw-2025")'"
  rm -f "$T/llvm-mingw-2025/llvm.zip"
fi
echo "Dependencias listas en $T"
