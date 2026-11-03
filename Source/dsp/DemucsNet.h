#pragma once

#include "dsp/NetCore.h"
#include <array>
#include <functional>
#include <string>
#include <vector>

namespace bs
{

/**
    Nuestra red HTDemucs de bateria (Hybrid Transformer Demucs, Rouard, Massa y
    Defossez, 2023), entrenada para separar 5 pistas: kick, caja, hi-hat, toms y
    platos. Entrenamiento propio (D:\BeatShufflerData\train) con StemGMD
    (CC BY 4.0), ritmos de GMD y EZdrummer, y la coleccion de cajas de ritmos del
    usuario.

    Aqui esta la inferencia completa en C++ (sin Python ni GPU), igual que
    model(x) y apply_model de Demucs: STFT, rama de frecuencia y rama de tiempo,
    transformer cruzado, STFT inversa y troceado en segmentos de 8 s con solape
    del 25 %. Los pesos se leen de htdemucs_drums.bsnn (convertido con
    tools/convert_htdemucs.py).
*/
class DemucsNet
{
public:
    static constexpr int numSources = 5;            // orden del entrenamiento: kick, caja, hi-hat, toms, platos
    static constexpr int sampleRate = 44100;
    static constexpr int segmentLength = 352800;    // 8 s: lo que procesa la red de una vez

    using Stereo = std::array<std::vector<float>, 2>;
    using Output = std::array<Stereo, numSources>;

    /** Para comprobar capa a capa contra PyTorch: nombre, dimensiones y datos. */
    using Trace = std::function<void (const std::string&, const std::vector<int>&, const float*)>;

    static juce::File findModelFile();

    bool load (const juce::File& file, juce::String& error);

    /** Un segmento de exactamente segmentLength muestras por canal (como model(x) en PyTorch). */
    void forward (const Stereo& mix, Output& out, const Trace& trace = {}) const;

    /** Mezcla estereo de cualquier longitud a 44,1 kHz, como apply_model (segmentos de 8 s, solape
        del 25 %, ventana triangular). Despues reparte el residuo entre las 5 pistas para que sumen
        exactamente la mezcla (como en el entrenamiento). progress recibe 0..1; false cancela. */
    bool separate (const Stereo& mix, Output& out, const std::function<bool (float)>& progress = {}) const;

private:
    netcore::NetTensors t;
    std::map<std::string, std::vector<float>> transposed;   // pesos de las ConvTranspose como [Co*k][Ci]

    const netcore::Tensor& get (const std::string& name) const;
};

} // namespace bs
