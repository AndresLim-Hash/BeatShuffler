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
    (kick, caja, toms, hi-hat y platos) con una red neuronal, implementada aqui
    en C++: no necesita Python, ni GPU, ni conexion. Dos motores:

    - Nuestra red HTDemucs de bateria (DemucsNet, htdemucs_drums.bsnn): la que
      se usa si su modelo esta.
    - LarsNet (Mezza et al., Politecnico de Milan, 2023; pesos con licencia
      CC BY-NC 4.0: solo uso no comercial; larsnet.bsnn, convertido con
      tools/convert_larsnet.py): STFT, U-Nets y mascaras de Wiener.

    Los modelos van dentro del plugin (Contents/Resources) o en
    %APPDATA%/BeatShuffler/models. Con los dos motores las 5 pistas suman
    exactamente la mezcla original.
*/
class StemSeparator
{
public:
    enum Stem { Kick, Snare, Toms, HiHat, Cymbals, NumStems };

    using Stems = std::array<std::shared_ptr<juce::AudioBuffer<float>>, NumStems>;

    /** Auto: HTDemucs si esta su modelo, si no LarsNet. Las pruebas pueden fijar uno para comparar. */
    enum class Engine { Auto, Demucs, LarsNet };
    static void setEngine (Engine e);
    /** El motor que se usara (Auto ya resuelto; Auto si no hay ningun modelo). */
    static Engine activeEngine();
    static const char* getEngineName (Engine e);

    /** Donde esta el modelo del motor activo (o un File vacio si no se encuentra). */
    static juce::File findModelFile();
    static bool isModelAvailable()      { return findModelFile().existsAsFile(); }

    /** progress recibe 0..1 y devuelve false para cancelar.
        Devuelve false si se cancela o si no hay modelo. */
    static bool separate (const juce::AudioBuffer<float>& input, double sampleRate, Stems& out,
                          const std::function<bool (float)>& progress = {}, juce::String* error = nullptr);

    /** El cambio de frecuencia de muestreo de las redes (sin retardo y sin plegado). */
    static std::vector<float> resampled (const float* in, int numIn, double fromRate, double toRate);

    static const char* getStemName (Stem s);

    /** Prueba interna: compara las convoluciones rapidas con una version directa.
        Devuelve el error maximo encontrado. */
    static float selfTest();
};

} // namespace bs
