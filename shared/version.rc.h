// SPDX-License-Identifier: GPL-2.0-or-later
// Datos de versión que Windows muestra en Propiedades > Detalles de cada binario.
// Los incluyen vst3/version.rc y obs-source/version.rc, que definen ARCHIVO y DESCRIPCION.
// Al cambiar de versión: aquí, en vst3/plugin.cpp y en obs-source/waveout.c.
#include <winver.h>

#define VERSION_NUM 1,2,0,0
#define VERSION_TXT "1.2.0"

VS_VERSION_INFO VERSIONINFO
FILEVERSION VERSION_NUM
PRODUCTVERSION VERSION_NUM
FILEFLAGSMASK 0x3fL
FILEFLAGS 0x0L
FILEOS VOS_NT_WINDOWS32
FILETYPE VFT_DLL
FILESUBTYPE VFT2_UNKNOWN
BEGIN
    BLOCK "StringFileInfo"
    BEGIN
        BLOCK "040904B0"
        BEGIN
            VALUE "CompanyName", "3Becs"
            VALUE "FileDescription", DESCRIPCION
            VALUE "FileVersion", VERSION_TXT
            VALUE "InternalName", ARCHIVO
            VALUE "LegalCopyright", "(c) 2026 3Becs. GPL-2.0-or-later."
            VALUE "OriginalFilename", ARCHIVO
            VALUE "ProductName", "WaveOut"
            VALUE "ProductVersion", VERSION_TXT
        END
    END
    BLOCK "VarFileInfo"
    BEGIN
        VALUE "Translation", 0x409, 1200
    END
END
