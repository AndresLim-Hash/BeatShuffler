#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <vector>

namespace bs
{

/**
    Detector de golpes por instrumento (red aprendida). Trama a trama (100 por segundo)
    dice si ahi empieza un kick, una caja, un hat, un tom o un plato, varios a la vez.

    Mira el espectro (48 bandas; ventana de ~46 ms en los graves y de ~12 ms en los agudos,
    para que un clic no parezca un hat) de ~20 ms antes a ~70 ms despues y, sobre todo, la
    energia nueva de cada banda (lo que sube respecto a la trama anterior): un hat debajo
    de un kick, o una caja suave detras de un hat, suben en sus bandas aunque el golpe
    fuerte domine el trozo. Es lo que el clasificador por trozos no ve (ver
    docs/DIAGNOSTICO_RONDA5.md, causas A1 y B1).

    Se entrena fuera del plugin (tools/TrainDetector.cpp); los pesos van compilados.
*/
class OnsetNet
{
public:
    enum Family { Kick, Snare, Hat, Tom, Cymbal, numFamilies };

    static constexpr int numBands = 48;
    static constexpr int before = 2, after = 7;            // tramas de espectro alrededor
    static constexpr int diffBefore = 1, diffAfter = 2;    // tramas de energia nueva
    static constexpr int numInputs = numBands * (before + 1 + after) + numBands * (diffBefore + 1 + diffAfter);
    static constexpr double framesPerSecond = 100.0;

    /** Espectro de toda la grabacion en bandas (logaritmico). */
    struct Features
    {
        double sampleRate = 44100.0;
        int hop = 441, frames = 0;
        std::vector<float> bands;   // [trama * numBands + banda]

        juce::int64 sampleOfFrame (int f) const   { return (juce::int64) f * hop; }
    };
    static Features analyse (const float* mono, int numSamples, double sampleRate);

    /** Entrada de la red para una trama (sin normalizar). */
    static void makeInput (const Features& f, int frame, float* out);

    struct Model
    {
        std::vector<int> sizes;                    // entradas, ocultas..., salidas
        std::vector<std::vector<float>> weights;   // [capa][salida * entradas + entrada]
        std::vector<std::vector<float>> biases;
        std::vector<float> mean, scale;            // normalizacion de la entrada
        std::array<float, numFamilies> thresholds { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };

        bool isValid() const   { return sizes.size() >= 2 && sizes.front() == numInputs && sizes.back() == numFamilies; }
    };

    /** La red integrada en el plugin (vacia si no se ha entrenado). */
    static const Model& builtIn();
    static bool isAvailable()   { return builtIn().isValid(); }

    /** Probabilidad de que empiece cada familia en cada trama: [trama * numFamilies + familia]. */
    static std::vector<float> activations (const Model& model, const Features& f);

    struct Onset
    {
        juce::int64 sample = 0;    // inicio de la trama del pico
        int family = Kick;
        float probability = 0.0f;
    };
    /** Picos de activacion de cada familia: maximo local en +-30 ms y por encima de su umbral. */
    static std::vector<Onset> pick (const std::vector<float>& activations, const Features& f,
                                    const std::array<float, numFamilies>& thresholds);

    /** Todo junto con la red integrada (vacio si no hay red). */
    static std::vector<Onset> detect (const float* mono, int numSamples, double sampleRate);
};

} // namespace bs
