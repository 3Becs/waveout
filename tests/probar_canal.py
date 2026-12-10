# SPDX-License-Identifier: GPL-2.0-or-later
# Lee el canal de «WaveOut» igual que lo hace la fuente de OBS y dice si el
# audio llega completo y a tiempo. Sirve para probar el plugin VST3 sin abrir OBS.
#
# Uso:  python probar_canal.py [segundos=20] [tono_hz=3000]
# (en otra terminal, al mismo tiempo:  python probar.py)
import ctypes, mmap, struct, sys, time
import numpy as np

SEG = float(sys.argv[1]) if len(sys.argv) > 1 else 20.0
TONO = float(sys.argv[2]) if len(sys.argv) > 2 else 3000.0
CUADROS = 65536
CAB = 128
TAM = CAB + CUADROS * 2 * 4

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
qf = ctypes.c_int64(); k32.QueryPerformanceFrequency(ctypes.byref(qf)); QF = qf.value
def qpc():
    v = ctypes.c_int64(); k32.QueryPerformanceCounter(ctypes.byref(v)); return v.value

m = mmap.mmap(-1, TAM, tagname=r"Local\WaveOut_canal_v1")
datos = np.frombuffer(m, dtype=np.float32, count=CUADROS * 2, offset=CAB).reshape(CUADROS, 2)

def foto():
    for _ in range(64):
        marca, ver, cap, can, duenio, epoca, frec, sec, _r, escritos, ancla_c, ancla_q, latido = \
            struct.unpack_from("<IIIIQIIIIQQqq", m, 0)
        if sec & 1:
            continue
        if struct.unpack_from("<I", m, 32)[0] == sec:
            return dict(marca=marca, duenio=duenio, epoca=epoca, frec=frec, escritos=escritos,
                        ancla_c=ancla_c, ancla_q=ancla_q, latido=latido)
    return None

print("Esperando al plugin...")
fin_espera = time.perf_counter() + 30
f = None
while time.perf_counter() < fin_espera:
    f = foto()
    if f and f["duenio"] and f["frec"] >= 8000 and qpc() - f["latido"] < QF:
        break
    time.sleep(0.01)
else:
    sys.exit("No hay ningun plugin enviando por el canal.")

frec = f["frec"]; epoca = f["epoca"]; leidos = f["escritos"]
print(f"Plugin enviando a {frec} Hz (epoca {epoca}). Leyendo {SEG:.0f} s...")
trozos = []; atrasos = []; resinc = 0; pausas = 0; ts_prev_fin = None; saltos_ts = 0; anclas = set()
t_fin = time.perf_counter() + SEG
while time.perf_counter() < t_fin:
    time.sleep(0.002)
    f = foto()
    if not f:
        continue
    ahora = qpc()
    if not f["duenio"] or ahora - f["latido"] >= QF:
        pausas += 1
        break
    if f["epoca"] != epoca:
        epoca = f["epoca"]; leidos = f["escritos"]; resinc += 1; continue
    nuevos = f["escritos"] - leidos
    if nuevos <= 0:
        continue
    if nuevos > CUADROS // 2:
        leidos = f["escritos"]; resinc += 1; continue
    idx = (leidos + np.arange(nuevos)) & (CUADROS - 1)
    trozos.append(datos[idx].copy())
    q_ini = f["ancla_q"] + (leidos - f["ancla_c"]) * QF // frec
    q_fin = q_ini + nuevos * QF // frec
    anclas.add((f["ancla_c"], f["ancla_q"]))
    if ts_prev_fin is not None and abs(q_ini - ts_prev_fin) > QF // 10000:   # > 0.1 ms
        saltos_ts += 1
    ts_prev_fin = q_fin
    atrasos.append((qpc() - q_fin) * 1000.0 / QF)
    leidos += nuevos

x = np.concatenate(trozos) if trozos else np.zeros((0, 2), np.float32)
n = len(x)
print(f"Cuadros leidos: {n} ({n / frec:.2f} s)   resincronias del lector: {resinc}")
print(f"Anclas de tiempo distintas: {len(anclas)}   saltos en la hora de los bloques: {saltos_ts}")
if atrasos:
    a = np.array(atrasos)
    print(f"Atraso de entrega (hora de llegada - hora del audio): medio {a.mean():.2f} ms, "
          f"p99 {np.percentile(a, 99):.2f} ms, maximo {a.max():.2f} ms, minimo {a.min():.2f} ms")
if n > 1000:
    izq = x[:, 0].astype(np.float64)
    print(f"Pico: {np.abs(x).max():.4f}   canales iguales: {bool(np.allclose(x[:, 0], x[:, 1], atol=1e-6))}")
    # Un seno puro cumple x[n+1] + x[n-1] = 2 cos(w) x[n]; donde no se cumple hay un corte.
    w = 2 * np.pi * TONO / frec
    resid = np.abs(izq[2:] + izq[:-2] - 2 * np.cos(w) * izq[1:-1])
    malos = np.flatnonzero(resid > 0.01)
    grupos = 0 if len(malos) == 0 else 1 + int(np.sum(np.diff(malos) > frec // 100))
    silencio = np.abs(izq) < 1e-5
    print(f"Discontinuidades del tono: {grupos} tramo(s), {len(malos)} cuadros fuera de la onda "
          f"(residuo tipico {np.median(resid):.5f})")
    print(f"Cuadros en silencio: {int(silencio.sum())} ({silencio.sum() / frec * 1000:.0f} ms)")
    for g in (np.split(malos, np.flatnonzero(np.diff(malos) > frec // 100) + 1) if len(malos) else []):
        print(f"   tramo en t={g[0] / frec:.3f} s, dura {(g[-1] - g[0]) / frec * 1000:.1f} ms")
