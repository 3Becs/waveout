// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (c) 2026 3Becs
// Motor de «WaveOut».
//
// El hilo de audio del DAW escribe en un anillo sin candados. De ese anillo
// leen dos salidas, cada una con su hilo:
//   - el canal de OBS: memoria compartida que lee la fuente «WaveOut» de OBS;
//   - el cable virtual (CABLE Input), solo si está instalado.
// El reloj de la interfaz del DAW no va exactamente igual que el del sistema ni
// que el del cable, así que cada salida remuestrea unas pocas partes por millón
// para que el anillo ni se vacíe ni se llene: sin eso habría un chasquido cada
// tantos minutos.
#include "enviador.h"

#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_WASAPI
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#include "canal.h"

#include <avrt.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace {

const int kTaps = 48;   // largo del filtro de remuestreo
const int kMitad = kTaps / 2;
const int kFases = 256; // posiciones fraccionarias tabuladas
const uint32_t kCapacidad = 1u << 16; // cuadros del anillo (1.3 s a 48 kHz)
const uint32_t kMascara = kCapacidad - 1;
const int kRampa = 128; // cuadros de entrada suave al arrancar
const uint32_t kTrozo = 4096; // cuadros por vuelta del hilo del canal como máximo

double besselI0 (double x)
{
	double suma = 1.0, termino = 1.0;
	for (int k = 1; k < 40; ++k)
	{
		termino *= (x / (2.0 * k)) * (x / (2.0 * k));
		suma += termino;
		if (termino < 1e-12 * suma)
			break;
	}
	return suma;
}

// Tabla de un sinc con ventana de Kaiser: interpola entre muestras sin perder agudos.
struct TablaSinc
{
	float c[kFases + 1][kTaps];

	TablaSinc ()
	{
		const double pi = 3.14159265358979323846;
		const double beta = 8.0;
		const double i0beta = besselI0 (beta);
		for (int f = 0; f <= kFases; ++f)
		{
			const double frac = static_cast<double> (f) / kFases;
			double coef[kTaps];
			double suma = 0.0;
			for (int j = 0; j < kTaps; ++j)
			{
				const double d = (j - kMitad + 1) - frac;
				const double x = d / kMitad;
				double v = 0.0;
				if (std::fabs (x) < 1.0)
				{
					const double sinc = (std::fabs (d) < 1e-9) ? 1.0 : std::sin (pi * d) / (pi * d);
					v = sinc * besselI0 (beta * std::sqrt (1.0 - x * x)) / i0beta;
				}
				coef[j] = v;
				suma += v;
			}
			for (int j = 0; j < kTaps; ++j)
				c[f][j] = static_cast<float> (coef[j] / suma);
		}
	}
};

const TablaSinc& tabla ()
{
	static TablaSinc t;
	return t;
}

std::string carpetaDeDatos ()
{
	const char* base = std::getenv ("LOCALAPPDATA");
	if (!base)
		return std::string ();
	std::string dir = std::string (base) + "\\WaveOut";
	CreateDirectoryA (dir.c_str (), nullptr);
	return dir;
}

// Registro corto para saber qué pasó sin tener interfaz.
void anotar (const char* formato, ...)
{
	std::string dir = carpetaDeDatos ();
	if (dir.empty ())
		return;
	std::string ruta = dir + "\\registro.txt";

	WIN32_FILE_ATTRIBUTE_DATA datos;
	const bool grande = GetFileAttributesExA (ruta.c_str (), GetFileExInfoStandard, &datos) &&
	                    datos.nFileSizeLow > 256 * 1024;
	FILE* f = std::fopen (ruta.c_str (), grande ? "w" : "a");
	if (!f)
		return;

	std::time_t ahora = std::time (nullptr);
	char hora[32];
	std::strftime (hora, sizeof (hora), "%Y-%m-%d %H:%M:%S", std::localtime (&ahora));
	std::fprintf (f, "%s  ", hora);

	va_list args;
	va_start (args, formato);
	std::vfprintf (f, formato, args);
	va_end (args);
	std::fputc ('\n', f);
	std::fclose (f);
}

// Si existe %USERPROFILE%\WaveOut.txt, su primera línea es un trozo del nombre
// del dispositivo de salida que se quiere usar en vez del cable.
std::string dispositivoPedido ()
{
	const char* perfil = std::getenv ("USERPROFILE");
	if (!perfil)
		return std::string ();
	std::string ruta = std::string (perfil) + "\\WaveOut.txt";
	FILE* f = std::fopen (ruta.c_str (), "r");
	if (!f)
		return std::string ();
	char linea[512] = {0};
	if (!std::fgets (linea, sizeof (linea), f))
		linea[0] = 0;
	std::fclose (f);
	std::string s (linea);
	while (!s.empty () && (s.back () == '\n' || s.back () == '\r' || s.back () == ' '))
		s.pop_back ();
	return s;
}

// Un lector del anillo: lleva su posición, su colchón y su ajuste de velocidad.
struct Lector
{
	// Solo los toca el hilo de la salida.
	uint64_t lectura = 0;
	double fraccion = 0.0;
	bool llenando = true;
	double llenadoMedio = 0.0;
	int periodo = 0;
	int periodoActual = 0;
	int periodoPrevio = 0;
	uint64_t cuadrosVentana = 0;
	int seguridad = 0;
	int seguridadMaxima = 0;
	int rampa = 0;
	uint64_t cuadrosSalida = 0;
	uint64_t cuadroDelCorte = 0;
	bool huboCorte = false;

	// Contadores para el registro.
	std::atomic<uint32_t> cortes {0};
	std::atomic<uint32_t> resincronias {0};
	std::atomic<int> ajustePpm {0};
	std::atomic<int> llenadoCuadros {0};
	std::atomic<int> objetivoCuadros {0};
	std::atomic<int> periodoVisto {0};

	void reiniciar (double frecuencia)
	{
		lectura = 0;
		fraccion = 0.0;
		llenando = true;
		llenadoMedio = 0.0;
		periodo = periodoActual = periodoPrevio = 0;
		cuadrosVentana = 0;
		seguridad = static_cast<int> (frecuencia * 0.004) + kMitad;
		seguridadMaxima = static_cast<int> (frecuencia * 0.060);
		rampa = 0;
		cuadrosSalida = cuadroDelCorte = 0;
		huboCorte = false;
		cortes.store (0);
		resincronias.store (0);
		ajustePpm.store (0);
		llenadoCuadros.store (0);
		objetivoCuadros.store (0);
		periodoVisto.store (0);
	}

	// `medir` va en falso cuando el pedido no dice nada del ritmo normal (por
	// ejemplo, con el DAW en pausa): así no infla el colchón al reanudar.
	void entregar (const float* a, uint64_t tope, int bloqueHost, double frecuencia, float* salida,
	               uint32_t cuadros, bool medir = true);
};

void Lector::entregar (const float* a, uint64_t tope, int bloqueHost, double frecuencia, float* salida,
                       uint32_t cuadros, bool medir)
{
	// Pedido más grande visto en los últimos segundos.
	if (medir && static_cast<int> (cuadros) > periodoActual)
		periodoActual = static_cast<int> (cuadros);
	cuadrosVentana += cuadros;
	if (cuadrosVentana > static_cast<uint64_t> (frecuencia * 4.0))
	{
		periodoPrevio = periodoActual;
		periodoActual = medir ? static_cast<int> (cuadros) : 0;
		cuadrosVentana = 0;
	}
	periodo = periodoActual > periodoPrevio ? periodoActual : periodoPrevio;

	const int objetivo = periodo + bloqueHost + seguridad;
	int64_t disponibles = static_cast<int64_t> (tope - lectura);
	cuadrosSalida += cuadros;

	if (llenando)
	{
		if (disponibles < objetivo)
		{
			std::memset (salida, 0, sizeof (float) * 2 * cuadros);
			return;
		}
		// Si el corte fue un tropiezo (el audio volvió enseguida), se deja más colchón.
		if (huboCorte && (cuadrosSalida - cuadroDelCorte) < static_cast<uint64_t> (frecuencia * 0.3))
		{
			seguridad += static_cast<int> (frecuencia * 0.002);
			if (seguridad > seguridadMaxima)
				seguridad = seguridadMaxima;
		}
		huboCorte = false;
		lectura = tope - static_cast<uint64_t> (objetivo);
		fraccion = 0.0;
		llenando = false;
		llenadoMedio = objetivo;
		rampa = kRampa;
		disponibles = objetivo;
	}
	else if (disponibles > objetivo + static_cast<int64_t> (frecuencia * 0.15))
	{
		// Se acumuló demasiado (la salida se detuvo un momento): se salta al presente.
		lectura = tope - static_cast<uint64_t> (objetivo);
		fraccion = 0.0;
		llenadoMedio = objetivo;
		disponibles = objetivo;
		resincronias.fetch_add (1, std::memory_order_relaxed);
	}

	// Lazo lento: si el anillo crece se lee un pelo más rápido, y al revés.
	llenadoMedio += (static_cast<double> (cuadros) / (frecuencia * 2.0)) * (disponibles - llenadoMedio);
	double ajuste = (llenadoMedio - objetivo) / (frecuencia * 8.0);
	if (ajuste > 0.003)
		ajuste = 0.003;
	if (ajuste < -0.003)
		ajuste = -0.003;
	const double razon = 1.0 + ajuste;

	const TablaSinc& t = tabla ();
	uint32_t i = 0;
	for (; i < cuadros; ++i)
	{
		if (static_cast<int64_t> (tope - lectura) <= kMitad)
			break;

		const double pf = fraccion * kFases;
		const int fi = static_cast<int> (pf);
		const float mezcla = static_cast<float> (pf - fi);
		const float* c0 = t.c[fi];
		const float* c1 = t.c[fi + 1];
		const uint64_t base = lectura - kMitad + 1;

		float izq = 0.f, der = 0.f;
		for (int j = 0; j < kTaps; ++j)
		{
			const float c = c0[j] + mezcla * (c1[j] - c0[j]);
			const uint32_t k = (static_cast<uint32_t> (base + j) & kMascara) * 2;
			izq += c * a[k];
			der += c * a[k + 1];
		}

		if (rampa > 0)
		{
			const float g = 1.f - static_cast<float> (rampa) / kRampa;
			izq *= g;
			der *= g;
			--rampa;
		}

		salida[2 * i] = izq;
		salida[2 * i + 1] = der;

		fraccion += razon;
		const int avance = static_cast<int> (fraccion);
		fraccion -= avance;
		lectura += static_cast<uint64_t> (avance);
	}

	if (i < cuadros)
	{
		// Se acabó el audio: silencio y a esperar a que vuelva a haber colchón.
		std::memset (salida + 2 * i, 0, sizeof (float) * 2 * (cuadros - i));
		llenando = true;
		huboCorte = true;
		cuadroDelCorte = cuadrosSalida;
		cortes.fetch_add (1, std::memory_order_relaxed);
	}

	ajustePpm.store (static_cast<int> (ajuste * 1e6), std::memory_order_relaxed);
	llenadoCuadros.store (static_cast<int> (llenadoMedio), std::memory_order_relaxed);
	objetivoCuadros.store (objetivo, std::memory_order_relaxed);
	periodoVisto.store (periodo, std::memory_order_relaxed);
}

std::atomic<uint32_t> gInstancias {0};

inline int64_t qpcAhora ()
{
	LARGE_INTEGER t;
	QueryPerformanceCounter (&t);
	return t.QuadPart;
}

} // namespace

struct Enviador::Impl
{
	std::vector<float> anillo; // estéreo intercalado
	std::atomic<uint64_t> escritos {0};
	std::atomic<bool> activo {false};
	double frecuencia = 48000.0;

	// Solo los toca el hilo del DAW.
	int bloqueActual = 0;
	int bloquePrevio = 0;
	int cuadrosVentana = 0;
	std::atomic<int> bloqueHost {0};

	// Salida al cable virtual (opcional).
	ma_context contexto;
	ma_device dispositivo;
	bool hayContexto = false;
	bool hayDispositivo = false;
	std::atomic<bool> hayCable {false};
	Lector cable;

	// Salida al canal de OBS.
	Canal canal {};
	bool hayCanal = false;
	HANDLE hilo = nullptr;
	HANDLE despertar = nullptr;
	std::atomic<bool> correr {false};
	std::atomic<bool> canalMio {false};
	std::atomic<uint32_t> reanclajes {0};
	uint64_t miId = 0;
	Lector obs;

	bool abrirCable ();
	void cerrarCable ();
	bool abrirCanal ();
	void cerrarCanal ();
	bool tomarCanal (int64_t ahora, int64_t qf);
	void hiloCanal ();
};

// ---------------------------------------------------------------------------
// Canal de OBS
// ---------------------------------------------------------------------------

// El canal admite un solo escritor. Se toma si está libre o si su dueño lleva
// más de dos segundos sin dar señales (se cerró de golpe).
bool Enviador::Impl::tomarCanal (int64_t ahora, int64_t qf)
{
	uint64_t actual = __atomic_load_n (&canal.cab->duenio, __ATOMIC_ACQUIRE);
	if (actual != 0 && actual != miId)
	{
		const int64_t latido = __atomic_load_n (&canal.cab->latido_qpc, __ATOMIC_ACQUIRE);
		if (ahora - latido < 2 * qf)
			return false;
	}
	return __atomic_compare_exchange_n (&canal.cab->duenio, &actual, miId, false, __ATOMIC_SEQ_CST,
	                                    __ATOMIC_SEQ_CST);
}

// Hilo que entrega al canal. Va al paso del reloj del sistema: en cada vuelta
// produce los cuadros que «tocan» según la hora, así el audio queda acompasado
// con el reloj que usa OBS y cada cuadro tiene una hora exacta.
void Enviador::Impl::hiloCanal ()
{
	DWORD tarea = 0;
	HANDLE mmcss = AvSetMmThreadCharacteristicsW (L"Pro Audio", &tarea);

	LARGE_INTEGER frecuenciaReloj;
	QueryPerformanceFrequency (&frecuenciaReloj);
	const int64_t qf = frecuenciaReloj.QuadPart;
	const int64_t fs = static_cast<int64_t> (frecuencia + 0.5);

	std::vector<float> trozo (static_cast<size_t> (kTrozo) * 2, 0.f);
	bool duenio = false;
	bool avisado = false;
	bool veniaConAudio = false;
	int64_t ultimoIntento = 0;
	int64_t t0 = 0;           // hora del cuadro ancla
	uint64_t anclaCuadro = 0; // cuadro del canal que suena en t0
	uint64_t producidos = 0;  // cuadros entregados desde el ancla
	uint64_t w = 0;           // cuadros escritos al canal en total

	while (correr.load (std::memory_order_acquire))
	{
		// Si nadie despierta al hilo es que el DAW no está mandando audio. El
		// ritmo solo se mide con el DAW andando: ni en pausa ni en la primera
		// vuelta al reanudar, que llega con el atraso de la espera.
		const bool hayAudioNuevo = WaitForSingleObject (despertar, 20) == WAIT_OBJECT_0;
		const bool ritmoNormal = hayAudioNuevo && veniaConAudio;
		veniaConAudio = hayAudioNuevo;
		if (!correr.load (std::memory_order_acquire))
			break;
		const int64_t ahora = qpcAhora ();

		if (!duenio)
		{
			if (ultimoIntento != 0 && ahora - ultimoIntento < qf / 2)
				continue;
			ultimoIntento = ahora;
			duenio = tomarCanal (ahora, qf);
			if (!duenio)
			{
				if (!avisado)
					anotar ("AVISO: otra instancia del plugin ya esta enviando a OBS; esta espera su turno");
				avisado = true;
				continue;
			}
			w = __atomic_load_n (&canal.cab->escritos, __ATOMIC_ACQUIRE);
			t0 = ahora;
			anclaCuadro = w;
			producidos = 0;
			obs.llenando = true;
			canal_arrancar (&canal, static_cast<uint32_t> (fs), w, t0, ahora);
			canalMio.store (true, std::memory_order_release);
			continue;
		}

		int64_t debidos =
		    static_cast<int64_t> ((static_cast<__int128> (ahora - t0) * fs) / qf) - static_cast<int64_t> (producidos);
		if (debidos < fs / 1000)
			continue; // menos de un milisegundo: todavía no toca

		if (debidos > fs / 4)
		{
			// El hilo se quedó parado un buen rato: se vuelve a anclar al presente
			// en vez de soltar de golpe todo lo atrasado.
			t0 = ahora;
			anclaCuadro = w;
			producidos = 0;
			obs.llenando = true;
			reanclajes.fetch_add (1, std::memory_order_relaxed);
			canal_publicar (&canal, w, anclaCuadro, t0, ahora);
			continue;
		}

		while (debidos > 0)
		{
			const uint32_t n = debidos > static_cast<int64_t> (kTrozo) ? kTrozo : static_cast<uint32_t> (debidos);
			obs.entregar (anillo.data (), escritos.load (std::memory_order_acquire),
			              bloqueHost.load (std::memory_order_relaxed), frecuencia, trozo.data (), n,
			              ritmoNormal);

			const uint32_t inicio = static_cast<uint32_t> (w) & CANAL_MASCARA;
			const uint32_t primera = (CANAL_CUADROS - inicio) < n ? (CANAL_CUADROS - inicio) : n;
			std::memcpy (canal.datos + static_cast<size_t> (inicio) * 2, trozo.data (),
			             sizeof (float) * 2 * primera);
			if (primera < n)
				std::memcpy (canal.datos, trozo.data () + static_cast<size_t> (primera) * 2,
				             sizeof (float) * 2 * (n - primera));

			w += n;
			producidos += n;
			debidos -= n;
		}
		canal_publicar (&canal, w, anclaCuadro, t0, ahora);
	}

	if (duenio)
	{
		uint64_t yo = miId;
		__atomic_compare_exchange_n (&canal.cab->duenio, &yo, static_cast<uint64_t> (0), false, __ATOMIC_SEQ_CST,
		                             __ATOMIC_SEQ_CST);
		SetEvent (canal.evento);
	}
	if (mmcss)
		AvRevertMmThreadCharacteristics (mmcss);
}

static DWORD WINAPI entradaHiloCanal (LPVOID p)
{
	static_cast<Enviador::Impl*> (p)->hiloCanal ();
	return 0;
}

bool Enviador::Impl::abrirCanal ()
{
	if (!canal_abrir (&canal))
	{
		anotar ("ERROR: no se pudo abrir el canal de OBS (memoria compartida)");
		return false;
	}
	hayCanal = true;
	miId = (static_cast<uint64_t> (GetCurrentProcessId ()) << 32) | (gInstancias.fetch_add (1) + 1u);
	obs.reiniciar (frecuencia);
	reanclajes.store (0);
	canalMio.store (false);

	despertar = CreateEventW (nullptr, FALSE, FALSE, nullptr);
	correr.store (true, std::memory_order_release);
	hilo = despertar ? CreateThread (nullptr, 0, entradaHiloCanal, this, 0, nullptr) : nullptr;
	if (!hilo)
	{
		anotar ("ERROR: no se pudo crear el hilo del canal de OBS");
		cerrarCanal ();
		return false;
	}
	anotar ("INICIO: canal de OBS abierto  DAW %u Hz", static_cast<unsigned> (frecuencia + 0.5));
	return true;
}

void Enviador::Impl::cerrarCanal ()
{
	correr.store (false, std::memory_order_release);
	if (hilo)
	{
		SetEvent (despertar);
		WaitForSingleObject (hilo, INFINITE);
		CloseHandle (hilo);
		hilo = nullptr;
	}
	if (despertar)
	{
		CloseHandle (despertar);
		despertar = nullptr;
	}
	if (hayCanal)
	{
		canal_cerrar (&canal);
		hayCanal = false;
	}
}

// ---------------------------------------------------------------------------
// Cable virtual
// ---------------------------------------------------------------------------

static void alPedirAudio (ma_device* dispositivo, void* salida, const void*, ma_uint32 cuadros)
{
	Enviador::Impl* p = static_cast<Enviador::Impl*> (dispositivo->pUserData);
	p->cable.entregar (p->anillo.data (), p->escritos.load (std::memory_order_acquire),
	                   p->bloqueHost.load (std::memory_order_relaxed), p->frecuencia, static_cast<float*> (salida),
	                   cuadros);
}

// Abre el cable virtual si existe. Que no exista ya no es un error: la salida
// principal es el canal de OBS.
bool Enviador::Impl::abrirCable ()
{
	cable.reiniciar (frecuencia);

	ma_backend motores[] = {ma_backend_wasapi};
	if (ma_context_init (motores, 1, nullptr, &contexto) != MA_SUCCESS)
	{
		anotar ("AVISO: no se pudo abrir WASAPI; no se envia al cable");
		return false;
	}
	hayContexto = true;

	ma_device_info* salidas = nullptr;
	ma_uint32 numSalidas = 0;
	if (ma_context_get_devices (&contexto, &salidas, &numSalidas, nullptr, nullptr) != MA_SUCCESS)
	{
		anotar ("AVISO: no se pudieron listar los dispositivos de salida; no se envia al cable");
		cerrarCable ();
		return false;
	}

	const std::string pedido = dispositivoPedido ();
	int elegido = -1;
	if (!pedido.empty ())
	{
		for (ma_uint32 i = 0; i < numSalidas && elegido < 0; ++i)
			if (std::strstr (salidas[i].name, pedido.c_str ()))
				elegido = static_cast<int> (i);
		if (elegido < 0)
			anotar ("AVISO: no existe el dispositivo pedido en WaveOut.txt (%s); se busca el cable",
			        pedido.c_str ());
	}
	for (ma_uint32 i = 0; i < numSalidas && elegido < 0; ++i)
		if (std::strncmp (salidas[i].name, "CABLE Input (", 13) == 0)
			elegido = static_cast<int> (i);
	for (ma_uint32 i = 0; i < numSalidas && elegido < 0; ++i)
		if (std::strstr (salidas[i].name, "CABLE Input"))
			elegido = static_cast<int> (i);

	if (elegido < 0)
	{
		anotar ("SIN CABLE: no hay CABLE Input instalado; se envia solo por el canal de OBS");
		cerrarCable ();
		return false;
	}

	const std::string nombre = salidas[elegido].name;
	ma_device_id id = salidas[elegido].id;

	ma_device_config cfg = ma_device_config_init (ma_device_type_playback);
	cfg.playback.pDeviceID = &id;
	cfg.playback.format = ma_format_f32;
	cfg.playback.channels = 2;
	cfg.sampleRate = static_cast<ma_uint32> (frecuencia + 0.5);
	cfg.periodSizeInFrames = cfg.sampleRate / 100;
	cfg.performanceProfile = ma_performance_profile_low_latency;
	cfg.dataCallback = alPedirAudio;
	cfg.pUserData = this;

	if (ma_device_init (&contexto, &cfg, &dispositivo) != MA_SUCCESS)
	{
		anotar ("AVISO: no se pudo abrir «%s»; no se envia al cable", nombre.c_str ());
		cerrarCable ();
		return false;
	}
	hayDispositivo = true;

	const unsigned frecuenciaReal = dispositivo.playback.internalSampleRate;
	const unsigned periodoReal = dispositivo.playback.internalPeriodSizeInFrames;

	if (ma_device_start (&dispositivo) != MA_SUCCESS)
	{
		anotar ("AVISO: no se pudo arrancar «%s»; no se envia al cable", nombre.c_str ());
		cerrarCable ();
		return false;
	}

	hayCable.store (true, std::memory_order_release);
	anotar ("INICIO: cable «%s»  DAW %u Hz  cable %u Hz  periodo del cable %u cuadros%s", nombre.c_str (),
	        cfg.sampleRate, frecuenciaReal, periodoReal,
	        frecuenciaReal != cfg.sampleRate ? "  (AVISO: frecuencias distintas, Windows convierte)" : "");
	return true;
}

void Enviador::Impl::cerrarCable ()
{
	hayCable.store (false, std::memory_order_release);
	if (hayDispositivo)
	{
		ma_device_uninit (&dispositivo);
		hayDispositivo = false;
	}
	if (hayContexto)
	{
		ma_context_uninit (&contexto);
		hayContexto = false;
	}
}

// ---------------------------------------------------------------------------

Enviador::Enviador () : p (new Impl)
{
	p->anillo.assign (static_cast<size_t> (kCapacidad) * 2, 0.f);
}

Enviador::~Enviador ()
{
	detener ();
	delete p;
}

bool Enviador::iniciar (double frecuencia)
{
	detener ();
	tabla ();

	p->frecuencia = frecuencia > 8000.0 ? frecuencia : 48000.0;
	std::fill (p->anillo.begin (), p->anillo.end (), 0.f);
	p->escritos.store (0);
	p->bloqueActual = p->bloquePrevio = p->cuadrosVentana = 0;
	p->bloqueHost.store (0);

	const bool conCanal = p->abrirCanal ();
	const bool conCable = p->abrirCable ();
	if (!conCanal && !conCable)
	{
		anotar ("ERROR: no quedo ninguna salida abierta");
		return false;
	}

	p->activo.store (true, std::memory_order_release);
	return true;
}

void Enviador::detener ()
{
	const bool estabaActivo = p->activo.exchange (false);
	const bool habiaCable = p->hayCable.load ();
	const bool habiaCanal = p->hayCanal;
	const bool canalFueMio = p->canalMio.load ();

	p->cerrarCable ();
	p->cerrarCanal ();

	if (!estabaActivo)
		return;

	const double ms = 1000.0 / p->frecuencia;
	if (habiaCanal)
	{
		const Lector& l = p->obs;
		if (canalFueMio)
			anotar ("FIN canal de OBS: cortes %u  resincronias %u  reanclajes %u  ajuste %d ppm  "
			        "colchon %.1f ms (objetivo %.1f ms)  bloque del DAW %d  pedido %d",
			        l.cortes.load (), l.resincronias.load (), p->reanclajes.load (), l.ajustePpm.load (),
			        l.llenadoCuadros.load () * ms, l.objetivoCuadros.load () * ms, p->bloqueHost.load (),
			        l.periodoVisto.load ());
		else
			anotar ("FIN canal de OBS: esta instancia no llego a enviar (otra tenia el canal)");
	}
	if (habiaCable)
	{
		const Lector& l = p->cable;
		anotar ("FIN cable: cortes %u  resincronias %u  ajuste %d ppm  colchon %.1f ms (objetivo %.1f ms)  "
		        "bloque del DAW %d  periodo %d",
		        l.cortes.load (), l.resincronias.load (), l.ajustePpm.load (), l.llenadoCuadros.load () * ms,
		        l.objetivoCuadros.load () * ms, p->bloqueHost.load (), l.periodoVisto.load ());
	}
}

void Enviador::escribir (const float* izquierda, const float* derecha, int cuadros)
{
	if (cuadros <= 0 || !p->activo.load (std::memory_order_relaxed))
		return;

	// Tamaño de bloque más grande visto en los últimos segundos.
	if (cuadros > p->bloqueActual)
		p->bloqueActual = cuadros;
	p->cuadrosVentana += cuadros;
	if (p->cuadrosVentana > static_cast<int> (p->frecuencia * 4.0))
	{
		p->bloquePrevio = p->bloqueActual;
		p->bloqueActual = cuadros;
		p->cuadrosVentana = 0;
	}
	p->bloqueHost.store (p->bloqueActual > p->bloquePrevio ? p->bloqueActual : p->bloquePrevio,
	                     std::memory_order_relaxed);

	// El anillo se escribe siempre; si una salida se atrasa más de la cuenta,
	// ella misma salta al presente.
	if (cuadros > static_cast<int> (kCapacidad / 4))
		cuadros = static_cast<int> (kCapacidad / 4);
	const uint64_t w = p->escritos.load (std::memory_order_relaxed);
	float* a = p->anillo.data ();
	for (int i = 0; i < cuadros; ++i)
	{
		const uint32_t k = (static_cast<uint32_t> (w + static_cast<uint64_t> (i)) & kMascara) * 2;
		a[k] = izquierda[i];
		a[k + 1] = derecha[i];
	}
	p->escritos.store (w + static_cast<uint64_t> (cuadros), std::memory_order_release);

	// Avisa al hilo del canal de que hay audio nuevo.
	if (p->despertar)
		SetEvent (p->despertar);
}
