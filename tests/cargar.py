# SPDX-License-Identifier: GPL-2.0-or-later
# Prueba mínima: carga el VST3 compilado y lista las clases de su fábrica.
# Uso:  python -I tests/cargar.py   (no necesita dispositivos de audio)
import ctypes, os, sys
from ctypes import POINTER, Structure, WINFUNCTYPE, byref, c_char, c_int32, c_ubyte, c_void_p, cast

RAIZ = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PLUGIN = os.path.join(RAIZ, "build", "WaveOut.vst3", "Contents", "x86_64-win", "WaveOut.vst3")


class PClassInfo(Structure):
    _fields_ = [("cid", c_ubyte * 16), ("cardinality", c_int32), ("category", c_char * 32), ("name", c_char * 64)]


def llamar(obj, indice, restype, argtypes, *valores):
    tabla = cast(c_void_p(obj), POINTER(POINTER(c_void_p)))[0]
    return WINFUNCTYPE(restype, c_void_p, *argtypes)(tabla[indice])(obj, *valores)


dll = ctypes.WinDLL(PLUGIN)
dll.InitDll.restype = ctypes.c_bool
dll.InitDll()
dll.GetPluginFactory.restype = c_void_p
fabrica = dll.GetPluginFactory()
nombres = []
for i in range(llamar(fabrica, 4, c_int32, ())):
    ci = PClassInfo()
    llamar(fabrica, 5, c_int32, (c_int32, POINTER(PClassInfo)), i, byref(ci))
    nombres.append(ci.name.decode())
    print(f"clase {i}: {ci.name.decode()} ({ci.category.decode()})")
if "WaveOut" not in nombres:
    sys.exit("FALLA: la fabrica no tiene la clase WaveOut")
print("ok")
