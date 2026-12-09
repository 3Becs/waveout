#!/usr/bin/env bash
# Arma el paquete para compartir «Cubase a OBS» a partir de lo compilado en build/.
# Uso, desde Git Bash:  bash scripts/empaquetar.sh [carpeta de destino]
# Sin argumento lo deja en la carpeta Descargas del usuario.
set -euo pipefail

RAIZ="$(cd "$(dirname "$0")/.." && pwd)"
DESTINO="${1:-$USERPROFILE/Downloads}"
P="$DESTINO/Cubase a OBS"
F="$P/Codigo fuente de la fuente de OBS"

rm -rf "$P"
mkdir -p "$P/CubaseAOBS.vst3/Contents/x86_64-win" "$P/OBS" "$F"
cp "$RAIZ/build/CubaseAOBS.vst3/Contents/x86_64-win/CubaseAOBS.vst3" "$P/CubaseAOBS.vst3/Contents/x86_64-win/"
cp "$RAIZ/build/obs/cubase-a-obs.dll" "$P/OBS/"
cp "$RAIZ/installer/Instalar.bat" "$RAIZ/installer/Desinstalar.bat" "$P/"
# El Bloc de notas necesita la marca de UTF-8 para mostrar bien el texto.
printf '\xEF\xBB\xBF' > "$P/LEEME.txt"; cat "$RAIZ/installer/LEEME.txt" >> "$P/LEEME.txt"
cp "$RAIZ/obs-source/cubase_a_obs.c" "$RAIZ/shared/canal.h" "$RAIZ/obs-source/compat/obsconfig.h" "$F/"
cp "$RAIZ/installer/COMPILAR.txt" "$F/"
cp "$RAIZ/obs-source/COPYING" "$F/COPYING"
# Los .bat y los .txt, con finales de línea de Windows.
for f in "$P/Instalar.bat" "$P/Desinstalar.bat" "$P/LEEME.txt" "$F/COMPILAR.txt"; do
  sed -i 's/\r$//; s/$/\r/' "$f"
done

rm -f "$DESTINO/Cubase a OBS.zip"
(cd "$DESTINO" && powershell -NoProfile -Command "Compress-Archive -Path 'Cubase a OBS' -DestinationPath 'Cubase a OBS.zip'")
echo "Paquete: $P"
ls -la "$DESTINO/Cubase a OBS.zip"
