#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace bs
{

/**
    Separacion de alta calidad (modo HQ): divide la grabacion en 5 pistas
    (kick, caja, toms, hi-hat y platos) con nuestra red HTDemucs de bateria
    (DemucsNet, htdemucs_drums.bsnn), implementada en C++: no necesita Python,
    ni GPU, ni conexion. Las 5 pistas suman exactamente la mezcla original.

    El modelo va dentro del plugin (Contents/Resources) o en
    %APPDATA%/BeatShuffler/models.
*/
class StemSeparator
{
public:
    enum Stem { Kick, Snare, Toms, HiHat, Cymbals, NumStems };

    using Stems = std::array<std::shared_ptr<juce::AudioBuffer<float>>, NumStems>;

    /** Donde esta el modelo (o un File vacio si no se encuentra). */
    static juce::File findModelFile();
    static bool isModelAvailable()      { return findModelFile().existsAsFile(); }

    /** progress recibe 0..1 y devuelve false para cancelar.
        Devuelve false si se cancela o si no hay modelo. */
    static bool separate (const juce::AudioBuffer<float>& input, double sampleRate, Stems& out,
                          const std::function<bool (float)>& progress = {}, juce::String* error = nullptr);

    /** El cambio de frecuencia de muestreo de la red (sin retardo y sin plegado). */
    static std::vector<float> resampled (const float* in, int numIn, double fromRate, double toRate);

    static const char* getStemName (Stem s);
};

} // namespace bs
