// Enviador: recibe el audio del hilo de Cubase y lo saca por un dispositivo de
// Windows (el cable virtual) desde su propio hilo, sin frenar nunca a Cubase.
#pragma once

class Enviador
{
public:
	Enviador ();
	~Enviador ();

	// Hilo de control (nunca el de audio). Abre el cable a esa frecuencia.
	bool iniciar (double frecuencia);
	void detener ();

	// Hilo de audio del host. No reserva memoria ni espera a nadie.
	void escribir (const float* izquierda, const float* derecha, int cuadros);

	struct Impl;

private:
	Impl* p;
};
