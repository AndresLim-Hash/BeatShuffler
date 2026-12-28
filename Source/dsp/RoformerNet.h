#pragma once

#include "dsp/NetCore.h"
#include <array>
#include <functional>
#include <string>
#include <vector>

namespace bs
{

/**
    La red grande de separacion: HT-RoFormer de 6 pistas (kick, caja, hi-hat, toms, platos y
    percusion). Parte de los pesos publicos de Sucial/drumsep-ht-roformer y esta afinada con las
    mezclas del proyecto (StemGMD, cajas de ritmos, baterias acusticas libres y percusion).

    Aqui esta la inferencia completa en C++, igual que el modelo de PyTorch: el espectro se parte
    en 62 bandas y pasa por 12 capas de atencion a lo largo del tiempo y de las bandas; a la vez, una
    red convolucional trabaja sobre la onda, y cuatro puentes intercambian informacion entre las
    dos. Los pesos se leen de roformer_drums.bsnn (convertido con tools/convert_roformer.py).
*/
class RoformerNet
{
public:
    static constexpr int numSources = 6;            // kick, caja, hi-hat, toms, platos, percusion
    static constexpr int segmentLength = 266240;    // 6,04 s a 44,1 kHz: lo que procesa la red de una vez

    using Stereo = std::array<std::vector<float>, 2>;
    using Output = std::array<Stereo, numSources>;

    /** Para comprobar por partes contra PyTorch: nombre, datos y cuantos. */
    using Trace = std::function<void (const std::string&, const float*, size_t)>;

    static juce::File findModelFile();

    bool load (const juce::File& file, juce::String& error);

    /** Un segmento de exactamente segmentLength muestras por canal. */
    void forward (const Stereo& mix, Output& out, const Trace& trace = {}) const;

    /** Mezcla estereo de cualquier longitud a 44,1 kHz: segmentos solapados a la mitad y fundidos,
        como inference.py. Las pistas salen tal como las da la red: no suman exactamente la mezcla.
        progress recibe 0..1; false cancela. */
    bool separate (const Stereo& mix, Output& out, const std::function<bool (float)>& progress = {}) const;

private:
    /** Capa lineal con los pesos en columnas de 16, como los lee el producto de matrices. */
    struct Linear
    {
        int in = 0, out = 0;
        std::vector<float> packed, bias;

        void setWeight (int numOut, int numIn, const float* w);
        void apply (const float* x, int rows, float* y) const;    // y[rows][out] = x[rows][in] * W' + b
    };

    /** Atencion con giro de posicion y capa densa: x += atencion(x); x += densa(x). */
    struct Block
    {
        std::vector<float> norm, normFf;
        Linear qkv, gates, project, ff1, ff2;
    };

    struct Cross
    {
        std::vector<float> norm, normContext, scale;
        Linear q, kv, project;
    };

    struct Bridge
    {
        Block self;
        std::vector<float> normContext;
        Linear contextProject;
        Cross time, freq;
    };

    /** Las mascaras son el 80 % de los pesos: se quedan en float16 y se desempaquetan al usarlas. */
    struct MaskHead
    {
        std::vector<juce::uint16> w1, w2;
        std::vector<float> b1, b2;
    };

    std::array<std::array<Block, 2>, 12> layers;       // [capa][a lo largo del tiempo, de las bandas]
    std::array<Bridge, 4> bridges;
    std::vector<std::vector<float>> bandNorm;
    std::vector<Linear> bandProject;
    std::vector<float> finalNorm;
    std::vector<MaskHead> masks;                       // [pista * 62 + banda]
    netcore::NetTensors time;                          // la red convolucional
    std::map<std::string, std::vector<float>> transposed;

    static void runBlock (const Block& b, float* x, int n);
    static void runCross (const Cross& c, float* x, int n, const float* keys, const float* values, int nk);
    static void crossContext (const Cross& c, const float* context, int n, std::vector<float>& keys, std::vector<float>& values);
};

} // namespace bs
