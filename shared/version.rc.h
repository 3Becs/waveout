// SPDX-License-Identifier: GPL-2.0-or-later
// Datos de versión que Windows muestra en Propiedades > Detalles de cada binario.
// Los incluyen vst3/version.rc y obs-source/version.rc, que definen ARCHIVO y DESCRIPCION.
// Al cambiar de versión: aquí, en vst3/plugin.cpp y en obs-source/waveout.c.
// Sin encabezados de Windows: los valores van en número para no depender de ellos.
#define VERSION_NUM 1,2,0,0
#define VERSION_TXT "1.2.0"

1 VERSIONINFO
FILEVERSION VERSION_NUM
PRODUCTVERSION VERSION_NUM
FILEFLAGSMASK 0x3fL
FILEFLAGS 0x0L
FILEOS 0x40004L
FILETYPE 0x2L
FILESUBTYPE 0x0L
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
