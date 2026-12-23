#pragma once

#include "dsp/OnsetNet.h"
#include "model/DrumTypes.h"
#include <functional>
#include <memory>

namespace bs
{

/**
    Segundo oido del analisis: la red ADTOF (Frame_RNN, M. Zehren et al., "High-Quality and Reproducible
    Automatic Drum Transcription from Crowdsourced Data", 2023), reescrita en C++. Escucha la mezcla entera y
    dice, cada 10 ms, si empieza un kick, una caja, un hat, un tom o un plato, varios a la vez.

    No separa ni conoce el tipo exacto (hat abierto, palmas...): solo da pruebas de que golpes hay. Oye las
    cajas que caen sobre un kick, que la separacion deja en la pista del kick. El analisis lo une a lo suyo
    (AnalysisOptions::secondEar).

    Los pesos (models/adtof_drums.bsnn) son CC BY-NC-SA 4.0: uso no comercial.
*/
class HitListener
{
public:
    static constexpr int numFamilies = OnsetNet::numFamilies;
    static constexpr double framesPerSecond = 100.0;
    static constexpr int numBands = 84;

    /** Lo que oye: probabilidad por trama y familia (orden de OnsetNet::Family). */
    struct Heard
    {
        int frames = 0;
        std::vector<float> value;   // [trama * numFamilies + familia]

        bool isValid() const   { return frames > 0; }
        float at (int frame, int family) const
        {
            return frame >= 0 && frame < frames ? value[(size_t) frame * numFamilies + (size_t) family] : 0.0f;
        }
        /** El valor mas alto a menos de 'reach' segundos de ese momento. */
        float near (double seconds, int family, double reach) const;
    };

    struct Hit
    {
        double seconds = 0.0;
        float strength = 0.0f;   // lo que sobresale de su entorno (lo que se compara con el umbral)
    };

    static bool isAvailable();
    static juce::File findModelFile();

    /** Escucha un loop, a cualquier nivel. Antes del principio oye el final y despues del final, el
        principio: un golpe en el primer instante tambien tiene un antes. Vacio si no esta la red o no
        hay audio. La trama 0 es la muestra 0. */
    static Heard listen (const float* mono, int numSamples, double sampleRate);

    /** Golpes de una familia: picos que sobresalen del entorno, como en el programa original. */
    static std::vector<Hit> pick (const Heard&, int family, float threshold);

    /** Familia que oye cada tipo de sonido (OnsetNet::Family), o -1 si la red no lo conoce. */
    static int familyOf (DrumClass);

    /** Para comprobarla frente a PyTorch: la red con el audio tal cual, y su espectro de entrada
        [trama * numBands + banda]. */
    static Heard hear (const float* mono, int numSamples, double sampleRate);
    static std::vector<float> features (const float* mono, int numSamples, double sampleRate, int& frames);
};

} // namespace bs
