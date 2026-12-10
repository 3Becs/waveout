# SPDX-License-Identifier: GPL-2.0-or-later
# Prueba de «WaveOut» sin DAW: Python hace de anfitrión VST3.
# Carga el plugin, le pasa un tono a ritmo de tiempo real y lee el medidor de
# Windows del cable para comprobar que el audio llega. Al final imprime lo que
# el plugin dejó en su registro (cortes, colchón, ajuste de reloj).
#
# Uso:  python probar.py [bloque=256] [segundos=20] [desvio_ppm=150] [frecuencia=48000]
import ctypes
import math
import os
import sys
import time
from ctypes import (POINTER, Structure, WINFUNCTYPE, byref, c_char, c_double, c_float, c_int32, c_ubyte,
                    c_uint8, c_uint16, c_uint32, c_uint64, c_void_p, c_wchar_p, cast)

RAIZ = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PLUGIN = os.path.join(RAIZ, "build", "WaveOut.vst3", "Contents", "x86_64-win", "WaveOut.vst3")
args = sys.argv[1:]
BLOQUE = int(args[0]) if len(args) > 0 else 256
SEGUNDOS = float(args[1]) if len(args) > 1 else 20.0
PPM = float(args[2]) if len(args) > 2 else 150.0
FREC = float(args[3]) if len(args) > 3 else 48000.0
if len(args) > 4:
    PLUGIN = args[4]


def metodo(obj, indice, restype, *argtypes):
    tabla = cast(c_void_p(obj), POINTER(POINTER(c_void_p)))[0]
    return WINFUNCTYPE(restype, c_void_p, *argtypes)(tabla[indice])


def llamar(obj, indice, restype, argtypes, *valores):
    return metodo(obj, indice, restype, *argtypes)(obj, *valores)


def tuid(l1, l2, l3, l4):
    b = l1.to_bytes(4, "little") + (l2 >> 16).to_bytes(2, "little") + (l2 & 0xFFFF).to_bytes(2, "little")
    b += l3.to_bytes(4, "big") + l4.to_bytes(4, "big")
    return (c_ubyte * 16)(*b)


class PFactoryInfo(Structure):
    _fields_ = [("vendor", c_char * 64), ("url", c_char * 256), ("email", c_char * 128), ("flags", c_int32)]


class PClassInfo(Structure):
    _fields_ = [("cid", c_ubyte * 16), ("cardinality", c_int32), ("category", c_char * 32), ("name", c_char * 64)]


class ProcessSetup(Structure):
    _fields_ = [("processMode", c_int32), ("symbolicSampleSize", c_int32), ("maxSamplesPerBlock", c_int32),
                ("sampleRate", c_double)]


class AudioBusBuffers(Structure):
    _fields_ = [("numChannels", c_int32), ("silenceFlags", c_uint64), ("channelBuffers32", POINTER(POINTER(c_float)))]


class ProcessData(Structure):
    _fields_ = [("processMode", c_int32), ("symbolicSampleSize", c_int32), ("numSamples", c_int32),
                ("numInputs", c_int32), ("numOutputs", c_int32), ("inputs", POINTER(AudioBusBuffers)),
                ("outputs", POINTER(AudioBusBuffers)), ("inputParameterChanges", c_void_p),
                ("outputParameterChanges", c_void_p), ("inputEvents", c_void_p), ("outputEvents", c_void_p),
                ("processContext", c_void_p)]


# ---------------------------------------------------------------- medidor de Windows
class GUID(Structure):
    _fields_ = [("d1", c_uint32), ("d2", c_uint16), ("d3", c_uint16), ("d4", c_ubyte * 8)]

    def __init__(self, texto):
        super().__init__()
        ctypes.oledll.ole32.CLSIDFromString(c_wchar_p(texto), byref(self))


class PROPERTYKEY(Structure):
    _fields_ = [("fmtid", GUID), ("pid", c_uint32)]


class PROPVARIANT(Structure):
    _fields_ = [("vt", c_uint16), ("r1", c_uint16), ("r2", c_uint16), ("r3", c_uint16), ("valor", c_void_p),
                ("extra", c_void_p)]


def medidores():
    """Devuelve {nombre: objeto IAudioMeterInformation} de las puntas del cable."""
    ole32 = ctypes.oledll.ole32
    ole32.CoInitializeEx(None, 0)
    enumerador = c_void_p()
    ole32.CoCreateInstance(byref(GUID("{BCDE0395-E52F-467C-8E3D-C4579291692E}")), None, 23,
                           byref(GUID("{A95664D2-9614-4F35-A746-DE8DB63617E6}")), byref(enumerador))
    clave = PROPERTYKEY(GUID("{a45c254e-df1c-4efd-8020-67d146a850e0}"), 14)
    iid_medidor = GUID("{C02216F6-8C67-4B5B-9D00-D008E73E0064}")
    encontrados = {}
    for flujo in (0, 1):  # 0 = salida (CABLE Input), 1 = entrada (CABLE Output)
        coleccion = c_void_p()
        llamar(enumerador.value, 3, c_int32, (c_int32, c_uint32, POINTER(c_void_p)), flujo, 1, byref(coleccion))
        cuenta = c_uint32()
        llamar(coleccion.value, 3, c_int32, (POINTER(c_uint32),), byref(cuenta))
        for i in range(cuenta.value):
            disp = c_void_p()
            llamar(coleccion.value, 4, c_int32, (c_uint32, POINTER(c_void_p)), i, byref(disp))
            almacen = c_void_p()
            llamar(disp.value, 4, c_int32, (c_uint32, POINTER(c_void_p)), 0, byref(almacen))
            pv = PROPVARIANT()
            llamar(almacen.value, 5, c_int32, (POINTER(PROPERTYKEY), POINTER(PROPVARIANT)), byref(clave), byref(pv))
            nombre = ctypes.wstring_at(pv.valor) if pv.vt == 31 and pv.valor else ""
            if nombre.startswith("CABLE Input (") or nombre.startswith("CABLE Output ("):
                medidor = c_void_p()
                llamar(disp.value, 3, c_int32, (POINTER(GUID), c_uint32, c_void_p, POINTER(c_void_p)),
                       byref(iid_medidor), 23, None, byref(medidor))
                encontrados[nombre] = medidor.value
    return encontrados


def pico(medidor):
    v = c_float()
    llamar(medidor, 3, c_int32, (POINTER(c_float),), byref(v))
    return v.value


# ---------------------------------------------------------------- anfitrión
def main():
    registro = os.path.join(os.environ["LOCALAPPDATA"], "WaveOut", "registro.txt")
    largo_previo = os.path.getsize(registro) if os.path.exists(registro) else 0

    mods = medidores()
    print("Medidores:", ", ".join(mods) or "NINGUNO (falta el cable)")

    dll = ctypes.WinDLL(PLUGIN)
    dll.InitDll.restype = ctypes.c_bool
    dll.InitDll()
    dll.GetPluginFactory.restype = c_void_p
    fabrica = dll.GetPluginFactory()

    info = PFactoryInfo()
    llamar(fabrica, 3, c_int32, (POINTER(PFactoryInfo),), byref(info))
    clases = llamar(fabrica, 4, c_int32, ())
    print(f"Fabrica: {info.vendor.decode()}, {clases} clases")

    iid_componente = tuid(0xE831FF31, 0xF2D54301, 0x928EBBEE, 0x25697802)
    iid_procesador = tuid(0x42043F99, 0xB7DA453C, 0xA569E79D, 0x9AAEC33D)
    componente = c_void_p()
    for i in range(clases):
        ci = PClassInfo()
        llamar(fabrica, 5, c_int32, (c_int32, POINTER(PClassInfo)), i, byref(ci))
        print(f"  clase {i}: «{ci.name.decode()}» ({ci.category.decode()})")
        if ci.category == b"Audio Module Class" and not componente.value:
            r = llamar(fabrica, 6, c_int32, (c_void_p, c_void_p, POINTER(c_void_p)), ci.cid, iid_componente,
                       byref(componente))
            print("    createInstance:", "ok" if r == 0 else f"FALLA {r}")
    comp = componente.value
    print("initialize:", llamar(comp, 3, c_int32, (c_void_p,), None))
    procesador = c_void_p()
    llamar(comp, 0, c_int32, (c_void_p, POINTER(c_void_p)), iid_procesador, byref(procesador))
    proc = procesador.value

    estereo = c_uint64(3)
    print("setBusArrangements estereo:",
          llamar(proc, 3, c_int32, (POINTER(c_uint64), c_int32, POINTER(c_uint64), c_int32), byref(estereo), 1,
                 byref(estereo), 1))
    llamar(comp, 10, c_int32, (c_int32, c_int32, c_int32, c_uint8), 0, 0, 0, 1)
    llamar(comp, 10, c_int32, (c_int32, c_int32, c_int32, c_uint8), 0, 1, 0, 1)
    print("latencia que declara al DAW:", llamar(proc, 6, c_uint32, ()), "muestras")

    ajuste = ProcessSetup(0, 0, BLOQUE, FREC)
    llamar(proc, 7, c_int32, (POINTER(ProcessSetup),), byref(ajuste))

    Bufer = c_float * BLOQUE
    # Tono cercano a 3 kHz con ciclos enteros por bloque, para que al repetir el
    # bloque la onda no tenga saltos (probar_canal.py busca justo esos saltos).
    tono = max(1, round(3000.0 * BLOQUE / FREC)) * FREC / BLOQUE
    print(f"Tono de prueba: {tono:.3f} Hz")
    onda = [0.25 * math.sin(2 * math.pi * tono * n / FREC) for n in range(BLOQUE)]
    eL, eR, sL, sR = Bufer(*onda), Bufer(*onda), Bufer(), Bufer()
    Canales = POINTER(c_float) * 2
    canE = Canales(cast(eL, POINTER(c_float)), cast(eR, POINTER(c_float)))
    canS = Canales(cast(sL, POINTER(c_float)), cast(sR, POINTER(c_float)))
    busE = AudioBusBuffers(2, 0, cast(canE, POINTER(POINTER(c_float))))
    busS = AudioBusBuffers(2, 0, cast(canS, POINTER(POINTER(c_float))))
    datos = ProcessData(0, 0, BLOQUE, 1, 1, ctypes.pointer(busE), ctypes.pointer(busS), None, None, None, None, None)

    print("setActive:", llamar(comp, 11, c_int32, (c_uint8,), 1))
    llamar(proc, 8, c_int32, (c_uint8,), 1)
    procesar = metodo(proc, 9, c_int32, POINTER(ProcessData))

    frec_host = FREC * (1.0 + PPM * 1e-6)
    total = int(SEGUNDOS * FREC / BLOQUE)
    pausa_en = total // 2          # a la mitad, 2 s sin llamar a process (el DAW en pausa)
    peor = 0.0
    intacto = True
    picos_in, picos_out = [], []
    m_in = next((m for n, m in mods.items() if n.startswith("CABLE Input")), None)
    m_out = next((m for n, m in mods.items() if n.startswith("CABLE Output")), None)
    proximo_pico = 1.0

    t0 = time.perf_counter()
    b = 0
    while b < total:
        debido = t0 + b * BLOQUE / frec_host
        while True:
            falta = debido - time.perf_counter()
            if falta <= 0:
                break
            if falta > 0.002:
                time.sleep(0.001)
        a = time.perf_counter()
        procesar(proc, byref(datos))
        peor = max(peor, time.perf_counter() - a)
        if b % 500 == 0 and (bytes(sL) != bytes(eL) or bytes(sR) != bytes(eR)):
            intacto = False
        b += 1

        ahora = time.perf_counter() - t0
        if ahora >= proximo_pico:
            proximo_pico += 0.5
            if m_in:
                picos_in.append(pico(m_in))
            if m_out:
                picos_out.append(pico(m_out))
        if b == pausa_en:
            print("  (pausa de 2 s sin audio, como cuando el DAW se detiene)")
            time.sleep(2.0)
            t0 += time.perf_counter() - (t0 + b * BLOQUE / frec_host)
            proximo_pico = time.perf_counter() - t0 + 1.0

    llamar(proc, 8, c_int32, (c_uint8,), 0)
    llamar(comp, 11, c_int32, (c_uint8,), 0)
    llamar(proc, 2, c_uint32, ())
    llamar(comp, 4, c_int32, ())
    llamar(comp, 2, c_uint32, ())

    print(f"\nEl audio pasa intacto por el plugin: {'si' if intacto else 'NO'}")
    print(f"Peor tiempo dentro de process(): {peor * 1000:.3f} ms")
    if picos_in:
        print(f"Pico en CABLE Input (se mando 0.250): minimo {min(picos_in):.3f}, maximo {max(picos_in):.3f}, "
              f"{len(picos_in)} lecturas")
    if picos_out:
        print(f"Pico en CABLE Output: minimo {min(picos_out):.3f}, maximo {max(picos_out):.3f} "
              "(solo marca si algun programa esta grabando de el, como OBS)")

    print("\nRegistro del plugin:")
    if os.path.exists(registro):
        with open(registro, encoding="utf-8", errors="replace") as f:
            f.seek(largo_previo if os.path.getsize(registro) >= largo_previo else 0)
            print(f.read().strip())
    else:
        print("  (no hay registro: el plugin no llego a abrir el cable)")


if __name__ == "__main__":
    main()
