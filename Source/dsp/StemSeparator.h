#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <functional>
#include <memory>

namespace bs
{

/**
    Separacion de alta calidad (modo HQ): divide la grabacion en 5 pistas
    (kick, caja, toms, hi-hat y platos) con LarsNet, una red neuronal de
    separacion de bateria (Mezza et al., Politecnico de Milan, 2023; pesos con
    licencia CC BY-NC 4.0: solo uso no comercial).

    La red esta implementada aqui en C++ (STFT, convoluciones y mascaras de
    Wiener): no necesita Python, ni GPU, ni conexion. Los pesos se leen del
    archivo larsnet.bsnn (convertido con tools/convert_larsnet.py), que va
    dentro del plugin (Contents/Resources) o en %APPDATA%/BeatShuffler/models.

    Las 5 pistas suman exactamente la mezcla original.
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

    static const char* getStemName (Stem s);

    /** Prueba interna: compara las convoluciones rapidas con una version directa.
        Devuelve el error maximo encontrado. */
    static float selfTest();
};

} // namespace bs
