# WaveOut

Lleva el audio del Master de un DAW a OBS sin cable virtual ni driver. Antes se llamaba
«Cubase a OBS»; solo está probado en Cubase, pero es un VST3 estándar. Es software libre y
gratuito (GPL-2.0-or-later), para Windows 10 y 11 de 64 bits y OBS Studio 28 o posterior.
Son dos piezas:

- **Plugin VST3**: va de último insert en el Master del DAW. Deja
  pasar el audio intacto y manda una copia a OBS por memoria compartida. Si VB-Cable está
  instalado, también la manda a `CABLE Input`, como la versión 1.0.
- **Fuente de OBS**: aparece en OBS como «WaveOut» y entrega
  a OBS lo que llega por la memoria compartida.

## Dónde queda instalado

| Pieza | Ruta |
|---|---|
| Plugin VST3 | `C:\Program Files\Common Files\VST3\WaveOut.vst3` |
| Fuente de OBS | `C:\ProgramData\obs-studio\plugins\waveout\bin\64bit\waveout.dll` |
| Registro del plugin | `%LOCALAPPDATA%\WaveOut\registro.txt` |
| Registro de la fuente | `%LOCALAPPDATA%\WaveOut\registro_obs.txt` |

Para mandar al cable por otro dispositivo de salida: `%USERPROFILE%\WaveOut.txt` con un
trozo del nombre del dispositivo en la primera línea.

## Cómo funciona

```
DAW (hilo de audio) ────► anillo interno ──┬─► hilo del canal ──► memoria compartida ──► fuente de OBS
                                            └─► WASAPI (miniaudio) ──► CABLE Input (si existe)
```

- El reloj de la interfaz de audio no va igual que el del sistema. Cada salida remuestrea
  unas partes por millón (`Lector::entregar` en `vst3/enviador.cpp`) para que su colchón ni
  se vacíe ni se llene.
- El hilo del canal va al paso del reloj del sistema (QPC, el mismo que usa OBS): en cada
  vuelta produce los cuadros que tocan según la hora. Así cada cuadro tiene una hora exacta
  y la fuente de OBS solo copia y sella; OBS nunca ve saltos de tiempo.
- El formato del canal está en `shared/canal.h`: un escritor, un lector, sin candados.
- Con dos instancias del plugin, solo una escribe al canal; la otra espera y toma el relevo.

## Compilar

```bash
bash scripts/obtener_dependencias.sh   # solo la primera vez: SDK, miniaudio, encabezados de OBS, compilador
bash scripts/compilar.sh
```

Usa el compilador que baja `obtener_dependencias.sh` a `terceros/llvm-mingw-2025` (versión 20251216). Las versiones más
nuevas las bloquea Smart App Control en esta PC.

La fuente de OBS se compila contra los encabezados de **OBS 28** (`terceros/obs-studio-28`)
a propósito: OBS rechaza los plugins hechos con una versión más nueva que la suya, y así
carga en OBS 28 y en todos los posteriores (probado en 33.0.1). 

## Probar sin DAW

```bash
PYTHONIOENCODING=utf-8 python -I tests/probar.py 256 20 150 48000
PYTHONIOENCODING=utf-8 python -I tests/probar_canal.py 16 3000        # en otra terminal, a la vez
```

- `tests/probar.py`: Python hace de anfitrión VST3, pasa un tono en tiempo real y lee el medidor
  de Windows del cable. Argumentos: bloque, segundos, desvío de reloj en ppm, frecuencia.
  Imprime el tono que usa (ciclos enteros por bloque).
- `tests/probar_canal.py`: lee el canal igual que la fuente de OBS y dice si el tono llega
  completo, sin saltos y a tiempo. Argumentos: segundos, tono en Hz.
- Con OBS abierto y la fuente agregada, `registro_obs.txt` muestra lo que recibió OBS.

## Armar el paquete para compartir

```bash
bash scripts/empaquetar.sh
```

Deja `WaveOut\` y `WaveOut.zip` en Descargas, con instalador, desinstalador,
LEEME, la licencia y el código fuente completo. Los textos del paquete están en `installer/`.
Para desinstalar: `Desinstalar.bat`, incluido en el paquete.

## Estructura del repositorio

```
vst3/        plugin VST3 (plugin.cpp, enviador.cpp)
shared/      canal.h: formato de la memoria compartida
obs-source/  fuente de OBS
installer/   instalador, desinstalador y textos del paquete
scripts/     compilar, empaquetar, obtener dependencias
tests/       pruebas con Python como anfitrión
```

## Licencia

GPL-2.0-or-later; ver `LICENSE` y `NOTICE.md`.

## Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io), certificate by
[SignPath Foundation](https://signpath.org).

*Estado: solicitud por enviar; los binarios todavía no salen firmados.*

- Committers and reviewers: [3Becs](https://github.com/3Becs)
- Approvers: [3Becs](https://github.com/3Becs)

Los binarios se compilan desde este repositorio en GitHub Actions
(`.github/workflows/compilar.yml`); no se firma nada compilado fuera de ahí.

## Privacy policy

This program will not transfer any information to other networked systems unless
specifically requested by the user or the person installing or operating it.

WaveOut no usa la red: el audio pasa del DAW a OBS por memoria compartida dentro de la misma
computadora, y los registros se quedan en `%LOCALAPPDATA%\WaveOut`.

## Fuentes

- `vst3/plugin.cpp`: el efecto VST3 (paso directo más copia al enviador).
- `vst3/enviador.cpp`: anillo sin candados, los dos lectores con remuestreo fino, el hilo
  del canal y la salida WASAPI al cable.
- `shared/canal.h`: memoria compartida entre el plugin y la fuente de OBS.
- `obs-source/waveout.c`: la fuente de OBS.
- `obs-source/compat/obsconfig.h`: sustituto del archivo que CMake genera al compilar OBS.
