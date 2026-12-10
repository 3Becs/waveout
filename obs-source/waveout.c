// SPDX-License-Identifier: GPL-2.0-or-later
//
// Fuente de audio «WaveOut» para OBS Studio.
//
// Lee el audio que el plugin VST3 «WaveOut» deja en memoria compartida
// (formato en ../shared/canal.h) y lo entrega a OBS. El audio ya llega acompasado
// al reloj del sistema, así que aquí solo se copia y se sella con su hora.
#include <obs-module.h>

#include "canal.h"

#include <avrt.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

OBS_DECLARE_MODULE()

#define VERSION_FUENTE "1.3.0"
#define TROZO 1024u               /* cuadros por entrega a OBS como máximo */
#define SEGUNDOS_ENTRE_INFORMES 30 /* cada cuánto se anota el estado */

MODULE_EXPORT const char *obs_module_name(void)
{
	return "WaveOut";
}

MODULE_EXPORT const char *obs_module_description(void)
{
	return "Recibe el audio del plugin VST3 «WaveOut» sin cable virtual.";
}

/* Lo que se ve en la ventana de propiedades de la fuente. */
enum { ESTADO_SIN_PLUGIN = 0, ESTADO_SILENCIO = 1, ESTADO_SONANDO = 2 };
#define UMBRAL_SONIDO 0.0001f /* unos -80 dBFS: por debajo se cuenta como silencio */

struct fuente {
	obs_source_t *source;
	HANDLE hilo;
	HANDLE parar;
	volatile LONG estado;
	volatile LONG frecuencia;
};

/* Lo llama el hilo lector. Si el estado cambia, OBS vuelve a pintar la ventana
 * de propiedades (si está abierta). */
static void poner_estado(struct fuente *f, LONG estado, uint32_t frecuencia)
{
	InterlockedExchange(&f->frecuencia, (LONG)frecuencia);
	if (InterlockedExchange(&f->estado, estado) != estado)
		obs_source_update_properties(f->source);
}

/* Registro corto en %LOCALAPPDATA%\WaveOut\registro_obs.txt. */
static void anotar(const char *formato, ...)
{
	char ruta[MAX_PATH];
	char dir[MAX_PATH];
	WIN32_FILE_ATTRIBUTE_DATA datos;
	const char *base = getenv("LOCALAPPDATA");
	FILE *f;
	time_t ahora;
	char hora[32];
	va_list args;
	int grande;

	if (!base)
		return;
	snprintf(dir, sizeof(dir), "%s\\WaveOut", base);
	CreateDirectoryA(dir, NULL);
	snprintf(ruta, sizeof(ruta), "%s\\registro_obs.txt", dir);

	grande = GetFileAttributesExA(ruta, GetFileExInfoStandard, &datos) && datos.nFileSizeLow > 256 * 1024;
	f = fopen(ruta, grande ? "w" : "a");
	if (!f)
		return;

	ahora = time(NULL);
	strftime(hora, sizeof(hora), "%Y-%m-%d %H:%M:%S", localtime(&ahora));
	fprintf(f, "%s  ", hora);
	va_start(args, formato);
	vfprintf(f, formato, args);
	va_end(args);
	fputc('\n', f);
	fclose(f);
}

static inline int64_t qpc_ahora(void)
{
	LARGE_INTEGER t;
	QueryPerformanceCounter(&t);
	return t.QuadPart;
}

static DWORD WINAPI hilo_lector(LPVOID parametro)
{
	struct fuente *f = parametro;
	Canal canal;
	int abierto = 0;
	int enganchado = 0;
	uint32_t epoca = 0;
	uint64_t leidos = 0;
	LARGE_INTEGER qf;
	DWORD tarea = 0;
	HANDLE mmcss;
	float *trozo = bmalloc(sizeof(float) * TROZO * CANAL_CANALES);
	float *plano_izq = bmalloc(sizeof(float) * TROZO);
	float *plano_der = bmalloc(sizeof(float) * TROZO);

	/* Cuentas para el informe. */
	uint64_t cuadros = 0;
	uint32_t bloques = 0, resincronias = 0;
	float pico = 0.f;
	double atraso_suma = 0.0, atraso_max = 0.0;
	int64_t informe_qpc;
	int64_t sonido_qpc = 0; /* última vez que llegó algo audible */

	memset(&canal, 0, sizeof(canal));
	QueryPerformanceFrequency(&qf);
	informe_qpc = qpc_ahora();
	mmcss = AvSetMmThreadCharacteristicsW(L"Audio", &tarea);

	for (;;) {
		HANDLE esperas[2];
		CanalFoto foto;
		int64_t ahora;
		uint64_t nuevos;
		int vivo;

		if (!abierto) {
			abierto = canal_abrir(&canal);
			if (!abierto) {
				if (WaitForSingleObject(f->parar, 500) != WAIT_TIMEOUT)
					break;
				continue;
			}
		}

		esperas[0] = f->parar;
		esperas[1] = canal.evento;
		if (WaitForMultipleObjects(2, esperas, FALSE, 50) == WAIT_OBJECT_0)
			break;

		if (!canal_foto(&canal, &foto)) {
			poner_estado(f, ESTADO_SIN_PLUGIN, 0);
			continue;
		}

		ahora = qpc_ahora();
		vivo = foto.duenio != 0 && foto.frecuencia >= 8000 && (ahora - foto.latido_qpc) < qf.QuadPart;
		if (!vivo) {
			poner_estado(f, ESTADO_SIN_PLUGIN, 0);
			if (enganchado) {
				enganchado = 0;
				anotar("PAUSA: el plugin del DAW dejo de enviar");
				blog(LOG_INFO, "[waveout] el plugin del DAW dejo de enviar");
			}
			continue;
		}

		if (!enganchado || foto.epoca != epoca) {
			/* Escritor nuevo: se empieza desde el presente. */
			enganchado = 1;
			epoca = foto.epoca;
			leidos = foto.escritos;
			cuadros = 0;
			bloques = resincronias = 0;
			pico = 0.f;
			atraso_suma = atraso_max = 0.0;
			informe_qpc = ahora;
			sonido_qpc = 0;
			anotar("INICIO: recibiendo del DAW a %u Hz", foto.frecuencia);
			blog(LOG_INFO, "[waveout] recibiendo del DAW a %u Hz", foto.frecuencia);
			continue;
		}

		nuevos = foto.escritos - leidos;
		if (nuevos > CANAL_CUADROS / 2) {
			/* Nos atrasamos demasiado: al presente, sin mandar audio viejo. */
			leidos = foto.escritos;
			++resincronias;
			continue;
		}

		while (nuevos > 0) {
			struct obs_source_audio audio;
			const uint32_t n = nuevos > TROZO ? TROZO : (uint32_t)nuevos;
			const uint32_t inicio = (uint32_t)leidos & CANAL_MASCARA;
			const uint32_t primera = (CANAL_CUADROS - inicio) < n ? (CANAL_CUADROS - inicio) : n;
			int64_t q, fin;
			double atraso;
			uint32_t i;

			memcpy(trozo, canal.datos + (size_t)inicio * CANAL_CANALES,
			       sizeof(float) * primera * CANAL_CANALES);
			if (primera < n)
				memcpy(trozo + (size_t)primera * CANAL_CANALES, canal.datos,
				       sizeof(float) * (n - primera) * CANAL_CANALES);

			/* Si el escritor nos alcanzó mientras copiábamos, lo copiado no sirve. */
			if (__atomic_load_n(&canal.cab->escritos, __ATOMIC_ACQUIRE) - leidos > CANAL_CUADROS - 64u) {
				leidos = __atomic_load_n(&canal.cab->escritos, __ATOMIC_ACQUIRE);
				++resincronias;
				break;
			}

			/* Hora del primer cuadro del trozo, en el mismo reloj que usa OBS. */
			q = foto.ancla_qpc + (int64_t)(((__int128)((int64_t)(leidos - foto.ancla_cuadro)) * qf.QuadPart) /
						       (int64_t)foto.frecuencia);
			fin = q + (int64_t)(((__int128)n * qf.QuadPart) / (int64_t)foto.frecuencia);

			/* OBS mezcla en flotante por planos: dárselo así evita una conversión. */
			for (i = 0; i < n; ++i) {
				const float izq = trozo[2 * i];
				const float der = trozo[2 * i + 1];
				plano_izq[i] = izq;
				plano_der[i] = der;
				if (fabsf(izq) > pico)
					pico = fabsf(izq);
				if (fabsf(der) > pico)
					pico = fabsf(der);
				if (fabsf(izq) > UMBRAL_SONIDO || fabsf(der) > UMBRAL_SONIDO)
					sonido_qpc = ahora;
			}

			memset(&audio, 0, sizeof(audio));
			audio.data[0] = (const uint8_t *)plano_izq;
			audio.data[1] = (const uint8_t *)plano_der;
			audio.frames = n;
			audio.speakers = SPEAKERS_STEREO;
			audio.format = AUDIO_FORMAT_FLOAT_PLANAR;
			audio.samples_per_sec = foto.frecuencia;
			audio.timestamp = (uint64_t)(((__int128)q * 1000000000) / qf.QuadPart);
			obs_source_output_audio(f->source, &audio);
			atraso = (double)(qpc_ahora() - fin) * 1000.0 / (double)qf.QuadPart;
			atraso_suma += atraso;
			if (atraso > atraso_max)
				atraso_max = atraso;
			++bloques;
			cuadros += n;

			leidos += n;
			nuevos -= n;
		}

		/* Medio segundo sin nada audible ya cuenta como silencio. */
		poner_estado(f, (sonido_qpc && ahora - sonido_qpc < qf.QuadPart / 2) ? ESTADO_SONANDO : ESTADO_SILENCIO,
			     foto.frecuencia);

		if (ahora - informe_qpc > qf.QuadPart * SEGUNDOS_ENTRE_INFORMES) {
			anotar("ESTADO: %u bloques  %.1f s de audio  pico %.3f  atraso medio %.2f ms  maximo %.2f ms  "
			       "resincronias %u",
			       bloques, (double)cuadros / foto.frecuencia, pico, bloques ? atraso_suma / bloques : 0.0,
			       atraso_max, resincronias);
			cuadros = 0;
			bloques = resincronias = 0;
			pico = 0.f;
			atraso_suma = atraso_max = 0.0;
			informe_qpc = ahora;
		}
	}

	if (enganchado)
		anotar("FIN: %u bloques  %.1f s de audio  pico %.3f  atraso medio %.2f ms  maximo %.2f ms  resincronias %u",
		       bloques, cuadros / 48000.0, pico, bloques ? atraso_suma / bloques : 0.0, atraso_max,
		       resincronias);

	if (mmcss)
		AvRevertMmThreadCharacteristics(mmcss);
	if (abierto)
		canal_cerrar(&canal);
	bfree(trozo);
	bfree(plano_izq);
	bfree(plano_der);
	return 0;
}

static const char *fuente_nombre(void *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	return "WaveOut";
}

static void fuente_destruir(void *datos)
{
	struct fuente *f = datos;
	if (f->hilo) {
		SetEvent(f->parar);
		WaitForSingleObject(f->hilo, INFINITE);
		CloseHandle(f->hilo);
	}
	if (f->parar)
		CloseHandle(f->parar);
	bfree(f);
}

static void *fuente_crear(obs_data_t *ajustes, obs_source_t *source)
{
	struct fuente *f = bzalloc(sizeof(*f));
	UNUSED_PARAMETER(ajustes);

	f->source = source;
	f->parar = CreateEventW(NULL, TRUE, FALSE, NULL);
	f->hilo = f->parar ? CreateThread(NULL, 0, hilo_lector, f, 0, NULL) : NULL;
	if (!f->hilo) {
		blog(LOG_ERROR, "[waveout] no se pudo crear el hilo lector");
		fuente_destruir(f);
		return NULL;
	}
	return f;
}

static bool boton_actualizar(obs_properties_t *props, obs_property_t *boton, void *datos)
{
	struct fuente *f = datos;
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(boton);
	obs_source_update_properties(f->source);
	return false;
}

/* Ventana de propiedades: un aviso grande y de color con el estado. Se vuelve a
 * pintar sola cuando el estado cambia; el botón es por si acaso. */
static obs_properties_t *fuente_propiedades(void *datos)
{
	struct fuente *f = datos;
	obs_properties_t *props = obs_properties_create();
	const LONG estado = f ? f->estado : ESTADO_SIN_PLUGIN;
	char titulo[256], detalle[256];
	obs_property_t *p;

	if (estado == ESTADO_SONANDO) {
		snprintf(titulo, sizeof(titulo),
			 "<span style='font-size:18pt; font-weight:bold; color:#2ecc40;'>● RECIBIENDO AUDIO</span>");
		snprintf(detalle, sizeof(detalle), "El DAW está enviando sonido a %ld Hz.", (long)f->frecuencia);
	} else if (estado == ESTADO_SILENCIO) {
		snprintf(titulo, sizeof(titulo),
			 "<span style='font-size:18pt; font-weight:bold; color:#f0b400;'>● CONECTADO, EN SILENCIO</span>");
		snprintf(detalle, sizeof(detalle),
			 "El plugin está activo (%ld Hz) pero no llega sonido: dale reproducir en el DAW.",
			 (long)f->frecuencia);
	} else {
		snprintf(titulo, sizeof(titulo),
			 "<span style='font-size:18pt; font-weight:bold; color:#e03131;'>● SIN CONEXIÓN</span>");
		snprintf(detalle, sizeof(detalle),
			 "No se encuentra el plugin: abre tu DAW y pon WaveOut como último insert del Master.");
	}

	p = obs_properties_add_text(props, "estado", titulo, OBS_TEXT_INFO);
	p = obs_properties_add_text(props, "detalle", detalle, OBS_TEXT_INFO);
	obs_property_text_set_info_type(p, estado == ESTADO_SONANDO  ? OBS_TEXT_INFO_NORMAL
					   : estado == ESTADO_SILENCIO ? OBS_TEXT_INFO_WARNING
								       : OBS_TEXT_INFO_ERROR);
	obs_properties_add_button(props, "actualizar", "Actualizar", boton_actualizar);
	obs_properties_add_text(props, "version", "WaveOut " VERSION_FUENTE, OBS_TEXT_INFO);
	return props;
}

static struct obs_source_info fuente_info = {
	.id = "waveout",
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE,
	.get_name = fuente_nombre,
	.create = fuente_crear,
	.destroy = fuente_destruir,
	.get_properties = fuente_propiedades,
	.icon_type = OBS_ICON_TYPE_AUDIO_INPUT,
};

bool obs_module_load(void)
{
	obs_register_source(&fuente_info);
	blog(LOG_INFO, "[waveout] fuente «WaveOut» %s lista", VERSION_FUENTE);
	return true;
}
