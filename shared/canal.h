// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (c) 2026 3Becs
// Canal de «WaveOut»: memoria compartida entre el plugin VST3 (escribe) y la
// fuente de OBS (lee). Un solo escritor, un solo lector, sin candados.
//
// Formato (versión 1):
//   [CanalCabecera, 128 bytes][float32 intercalado, CANAL_CUADROS * CANAL_CANALES]
//
// El escritor entrega el audio ya acompasado al reloj del sistema (QPC): el cuadro
// `ancla_cuadro` suena en el instante `ancla_qpc`, y cada cuadro siguiente 1/frecuencia
// después. Con eso el lector puede sellar cada bloque sin adivinar.
//
// Sirve igual en C y en C++.
#ifndef WAVEOUT_CANAL_H
#define WAVEOUT_CANAL_H

#include <windows.h>
#include <sddl.h>
#include <stdint.h>
#include <string.h>

#define CANAL_NOMBRE L"Local\\WaveOut_canal_v1"
#define CANAL_EVENTO L"Local\\WaveOut_evento_v1"
#define CANAL_MARCA 0x4F324143u /* "CA2O" */
#define CANAL_VERSION 1u
#define CANAL_CUADROS 65536u /* potencia de dos */
#define CANAL_MASCARA (CANAL_CUADROS - 1u)
#define CANAL_CANALES 2u

typedef struct CanalCabecera {
	uint32_t marca;
	uint32_t version;
	uint32_t capacidad; /* cuadros */
	uint32_t canales;
	uint64_t duenio;       /* identificador del escritor; 0 = nadie */
	uint32_t epoca;        /* sube cada vez que un escritor arranca */
	uint32_t frecuencia;   /* Hz del audio que se escribe */
	uint32_t secuencia;    /* impar mientras el escritor actualiza lo de abajo */
	uint32_t relleno;
	uint64_t escritos;     /* cuadros escritos en total */
	uint64_t ancla_cuadro; /* cuadro que corresponde a ancla_qpc */
	int64_t ancla_qpc;     /* QueryPerformanceCounter de ese cuadro */
	int64_t latido_qpc;    /* última vez que el escritor publicó */
	uint8_t reserva[56];
} CanalCabecera;

typedef struct Canal {
	HANDLE mapeo;
	HANDLE evento;
	CanalCabecera *cab;
	float *datos;
} Canal;

/* Lo que el lector necesita, tomado de una sola vez y coherente. */
typedef struct CanalFoto {
	uint64_t duenio;
	uint32_t epoca;
	uint32_t frecuencia;
	uint64_t escritos;
	uint64_t ancla_cuadro;
	int64_t ancla_qpc;
	int64_t latido_qpc;
} CanalFoto;

#define CANAL_BYTES (sizeof(CanalCabecera) + sizeof(float) * CANAL_CUADROS * CANAL_CANALES)

static inline void canal_cerrar(Canal *c)
{
	if (c->cab)
		UnmapViewOfFile(c->cab);
	if (c->mapeo)
		CloseHandle(c->mapeo);
	if (c->evento)
		CloseHandle(c->evento);
	memset(c, 0, sizeof(*c));
}

/* Abre el canal, o lo crea si todavía no existe. Devuelve 1 si quedó listo. */
static inline int canal_abrir(Canal *c)
{
	SECURITY_ATTRIBUTES sa;
	PSECURITY_DESCRIPTOR sd = NULL;
	int creado;

	memset(c, 0, sizeof(*c));

	/* Acceso para el usuario de la sesión aunque uno de los dos programas corra
	 * como administrador y el otro no. */
	sa.nLength = sizeof(sa);
	sa.bInheritHandle = FALSE;
	sa.lpSecurityDescriptor = NULL;
	if (ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;IU)(A;;GA;;;SY)(A;;GA;;;BA)", SDDL_REVISION_1,
								 &sd, NULL))
		sa.lpSecurityDescriptor = sd;

	c->mapeo = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, (DWORD)CANAL_BYTES, CANAL_NOMBRE);
	creado = (c->mapeo != NULL) && (GetLastError() != ERROR_ALREADY_EXISTS);
	if (c->mapeo)
		c->evento = CreateEventW(&sa, FALSE, FALSE, CANAL_EVENTO);
	if (sd)
		LocalFree(sd);

	if (!c->mapeo || !c->evento) {
		canal_cerrar(c);
		return 0;
	}

	c->cab = (CanalCabecera *)MapViewOfFile(c->mapeo, FILE_MAP_ALL_ACCESS, 0, 0, CANAL_BYTES);
	if (!c->cab) {
		canal_cerrar(c);
		return 0;
	}
	c->datos = (float *)(c->cab + 1);

	(void)creado;
	if (__atomic_load_n(&c->cab->marca, __ATOMIC_ACQUIRE) != CANAL_MARCA) {
		/* Memoria recién creada (llega en ceros), por nosotros o por el otro
		 * lado un instante antes: se identifica. Los dos lados escribirían
		 * exactamente lo mismo, así que no importa quién llegue primero. */
		if (c->cab->marca != 0) {
			canal_cerrar(c); /* hay otra cosa con ese nombre */
			return 0;
		}
		c->cab->version = CANAL_VERSION;
		c->cab->capacidad = CANAL_CUADROS;
		c->cab->canales = CANAL_CANALES;
		__atomic_store_n(&c->cab->marca, CANAL_MARCA, __ATOMIC_RELEASE);
	}
	if (c->cab->version != CANAL_VERSION || c->cab->capacidad != CANAL_CUADROS || c->cab->canales != CANAL_CANALES) {
		canal_cerrar(c);
		return 0;
	}
	return 1;
}

/* Lector: toma una foto coherente de la cabecera. Devuelve 0 si no lo logró. */
static inline int canal_foto(const Canal *c, CanalFoto *f)
{
	int intento;
	for (intento = 0; intento < 64; ++intento) {
		const uint32_t s1 = __atomic_load_n(&c->cab->secuencia, __ATOMIC_ACQUIRE);
		if (s1 & 1u) {
			YieldProcessor();
			continue;
		}
		f->duenio = __atomic_load_n(&c->cab->duenio, __ATOMIC_RELAXED);
		f->epoca = __atomic_load_n(&c->cab->epoca, __ATOMIC_RELAXED);
		f->frecuencia = __atomic_load_n(&c->cab->frecuencia, __ATOMIC_RELAXED);
		f->escritos = __atomic_load_n(&c->cab->escritos, __ATOMIC_RELAXED);
		f->ancla_cuadro = __atomic_load_n(&c->cab->ancla_cuadro, __ATOMIC_RELAXED);
		f->ancla_qpc = __atomic_load_n(&c->cab->ancla_qpc, __ATOMIC_RELAXED);
		f->latido_qpc = __atomic_load_n(&c->cab->latido_qpc, __ATOMIC_RELAXED);
		if (__atomic_load_n(&c->cab->secuencia, __ATOMIC_ACQUIRE) == s1)
			return 1;
	}
	return 0;
}

/* Escritor: se anuncia al tomar el canal (época nueva, frecuencia y ancla). */
static inline void canal_arrancar(Canal *c, uint32_t frecuencia, uint64_t escritos, int64_t ancla_qpc, int64_t ahora_qpc)
{
	const uint32_t s = __atomic_load_n(&c->cab->secuencia, __ATOMIC_RELAXED) | 1u;
	__atomic_store_n(&c->cab->secuencia, s, __ATOMIC_SEQ_CST);
	__atomic_store_n(&c->cab->epoca, c->cab->epoca + 1u, __ATOMIC_RELAXED);
	__atomic_store_n(&c->cab->frecuencia, frecuencia, __ATOMIC_RELAXED);
	__atomic_store_n(&c->cab->escritos, escritos, __ATOMIC_RELAXED);
	__atomic_store_n(&c->cab->ancla_cuadro, escritos, __ATOMIC_RELAXED);
	__atomic_store_n(&c->cab->ancla_qpc, ancla_qpc, __ATOMIC_RELAXED);
	__atomic_store_n(&c->cab->latido_qpc, ahora_qpc, __ATOMIC_RELAXED);
	__atomic_store_n(&c->cab->secuencia, s + 1u, __ATOMIC_SEQ_CST);
	SetEvent(c->evento);
}

/* Escritor: publica lo que ya copió al anillo. */
static inline void canal_publicar(Canal *c, uint64_t escritos, uint64_t ancla_cuadro, int64_t ancla_qpc,
				  int64_t ahora_qpc)
{
	const uint32_t s = __atomic_load_n(&c->cab->secuencia, __ATOMIC_RELAXED) | 1u;
	__atomic_store_n(&c->cab->secuencia, s, __ATOMIC_SEQ_CST);
	__atomic_store_n(&c->cab->escritos, escritos, __ATOMIC_RELAXED);
	__atomic_store_n(&c->cab->ancla_cuadro, ancla_cuadro, __ATOMIC_RELAXED);
	__atomic_store_n(&c->cab->ancla_qpc, ancla_qpc, __ATOMIC_RELAXED);
	__atomic_store_n(&c->cab->latido_qpc, ahora_qpc, __ATOMIC_RELAXED);
	__atomic_store_n(&c->cab->secuencia, s + 1u, __ATOMIC_SEQ_CST);
	SetEvent(c->evento);
}

#endif
