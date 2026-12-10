#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Arma el paquete para compartir «WaveOut» a partir de lo compilado en build/.
# Uso, desde Git Bash:  bash scripts/empaquetar.sh [carpeta de destino]
# Sin argumento lo deja en la carpeta Descargas del usuario.
set -euo pipefail

RAIZ="$(cd "$(dirname "$0")/.." && pwd)"
DESTINO="${1:-$USERPROFILE/Downloads}"
P="$DESTINO/WaveOut"
F="$P/Codigo fuente"

rm -rf "$P"
mkdir -p "$P/WaveOut.vst3/Contents/x86_64-win" "$P/OBS" "$F"
cp "$RAIZ/build/WaveOut.vst3/Contents/x86_64-win/WaveOut.vst3" "$P/WaveOut.vst3/Contents/x86_64-win/"
cp "$RAIZ/build/obs/waveout.dll" "$P/OBS/"
cp "$RAIZ/installer/Instalar.bat" "$RAIZ/installer/Desinstalar.bat" "$P/"
# El Bloc de notas necesita la marca de UTF-8 para mostrar bien el texto.
printf '\xEF\xBB\xBF' > "$P/LEEME.txt"; cat "$RAIZ/installer/LEEME.txt" >> "$P/LEEME.txt"
# Todo el código va en el paquete (la GPL pide entregarlo o decir dónde está).
cp -r "$RAIZ/vst3" "$RAIZ/shared" "$RAIZ/obs-source" "$RAIZ/scripts" "$F/"
cp "$RAIZ/installer/COMPILAR.txt" "$RAIZ/README.md" "$RAIZ/NOTICE.md" "$F/"
cp "$RAIZ/LICENSE" "$P/LICENSE.txt"
# Los .bat y los .txt, con finales de línea de Windows.
for f in "$P/Instalar.bat" "$P/Desinstalar.bat" "$P/LEEME.txt" "$P/LICENSE.txt" "$F/COMPILAR.txt"; do
  sed -i 's/\r$//; s/$/\r/' "$f"
done

rm -f "$DESTINO/WaveOut.zip"
(cd "$DESTINO" && powershell -NoProfile -Command "Compress-Archive -Path 'WaveOut' -DestinationPath 'WaveOut.zip'")
echo "Paquete: $P"
ls -la "$DESTINO/WaveOut.zip"
