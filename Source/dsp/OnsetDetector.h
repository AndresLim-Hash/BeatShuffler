#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>

namespace bs
{

/**
    Detecta el inicio de cada golpe (analisis offline sobre toda la grabacion).

    Flujo espectral sobre magnitudes logaritmicas, umbral adaptativo y
    seleccion de picos; luego se afina cada inicio en el dominio del tiempo
    buscando hacia atras desde el pico de energia.
*/
class OnsetDetector
{
public:
    /** sensitivity 0..1: mas alto = detecta golpes mas suaves. */
    static std::vector<juce::int64> detect (const std::vector<float>& mono, double sampleRate, float sensitivity);
};

} // namespace bs
