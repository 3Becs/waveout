// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (c) 2026 3Becs
// «WaveOut»: efecto VST3 sin interfaz. Deja pasar el audio intacto y manda
// una copia a OBS: por memoria compartida a la fuente «WaveOut» de OBS y,
// si está instalado, también al cable virtual (CABLE Input).
#include "public.sdk/source/main/pluginfactory.h"
#include "public.sdk/source/vst/vstaudioeffect.h"
#include "public.sdk/source/vst/vsteditcontroller.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"

#include "enviador.h"

#include <cstring>

using namespace Steinberg;
using namespace Steinberg::Vst;

static const FUID kProcesadorUID (0x3BEC5A0B, 0x5C0B4A5E, 0x9D1E7A11, 0xC0BA5E01);
static const FUID kControladorUID (0x3BEC5A0B, 0x5C0B4A5E, 0x9D1E7A11, 0xC0BA5E02);

class Procesador : public AudioEffect
{
public:
	Procesador () { setControllerClass (kControladorUID); }

	static FUnknown* createInstance (void*) { return static_cast<IAudioProcessor*> (new Procesador); }

	tresult PLUGIN_API initialize (FUnknown* contexto) override
	{
		tresult r = AudioEffect::initialize (contexto);
		if (r != kResultOk)
			return r;
		addAudioInput (STR16 ("Entrada"), SpeakerArr::kStereo);
		addAudioOutput (STR16 ("Salida"), SpeakerArr::kStereo);
		return kResultOk;
	}

	tresult PLUGIN_API setBusArrangements (SpeakerArrangement* entradas, int32 numEntradas,
	                                       SpeakerArrangement* salidas, int32 numSalidas) override
	{
		if (numEntradas == 1 && numSalidas == 1 && entradas[0] == SpeakerArr::kStereo &&
		    salidas[0] == SpeakerArr::kStereo)
			return AudioEffect::setBusArrangements (entradas, numEntradas, salidas, numSalidas);
		return kResultFalse;
	}

	tresult PLUGIN_API setActive (TBool estado) override
	{
		if (estado)
		{
			// En una exportación (fuera de tiempo real) no se manda nada.
			if (processSetup.processMode != kOffline)
				enviador.iniciar (processSetup.sampleRate);
		}
		else
			enviador.detener ();
		return AudioEffect::setActive (estado);
	}

	tresult PLUGIN_API process (ProcessData& datos) override
	{
		if (datos.numSamples <= 0 || datos.numInputs < 1 || datos.numOutputs < 1)
			return kResultOk;
		if (datos.symbolicSampleSize != kSample32)
			return kResultOk;

		AudioBusBuffers& entrada = datos.inputs[0];
		AudioBusBuffers& salida = datos.outputs[0];
		if (!entrada.channelBuffers32 || !salida.channelBuffers32 || entrada.numChannels < 1)
			return kResultOk;

		const size_t bytes = sizeof (float) * static_cast<size_t> (datos.numSamples);

		// El audio del DAW pasa tal cual.
		for (int32 c = 0; c < salida.numChannels; ++c)
		{
			float* destino = salida.channelBuffers32[c];
			if (!destino)
				continue;
			if (c < entrada.numChannels && entrada.channelBuffers32[c])
			{
				if (destino != entrada.channelBuffers32[c])
					std::memcpy (destino, entrada.channelBuffers32[c], bytes);
			}
			else
				std::memset (destino, 0, bytes);
		}
		salida.silenceFlags = entrada.silenceFlags;

		// Y una copia sale hacia OBS.
		const float* izquierda = entrada.channelBuffers32[0];
		const float* derecha =
		    (entrada.numChannels > 1 && entrada.channelBuffers32[1]) ? entrada.channelBuffers32[1] : izquierda;
		if (izquierda)
			enviador.escribir (izquierda, derecha, datos.numSamples);

		return kResultOk;
	}

	tresult PLUGIN_API setState (IBStream*) override { return kResultOk; }
	tresult PLUGIN_API getState (IBStream*) override { return kResultOk; }

private:
	Enviador enviador;
};

class Controlador : public EditController
{
public:
	static FUnknown* createInstance (void*) { return static_cast<IEditController*> (new Controlador); }
};

BEGIN_FACTORY_DEF ("3Becs", "", "")

DEF_CLASS2 (INLINE_UID_FROM_FUID (kProcesadorUID), PClassInfo::kManyInstances, kVstAudioEffectClass,
            "WaveOut", Vst::kDistributable, Vst::PlugType::kFxTools, "1.3.0", kVstVersionString,
            Procesador::createInstance)

DEF_CLASS2 (INLINE_UID_FROM_FUID (kControladorUID), PClassInfo::kManyInstances,
            kVstComponentControllerClass, "WaveOut (control)", 0, "", "1.3.0", kVstVersionString,
            Controlador::createInstance)

END_FACTORY
