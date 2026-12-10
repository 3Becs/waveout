// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (c) 2026 3Becs
// Enviador: recibe el audio del hilo del DAW y lo saca por un dispositivo de
// Windows (el cable virtual) desde su propio hilo, sin frenar nunca al DAW.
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
