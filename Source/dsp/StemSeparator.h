#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace bs
{

/**
    Separacion de alta calidad (modo HQ): divide la grabacion en 6 pistas (kick, caja, toms,
    hi-hat, platos y percusion) con dos redes en C++: no necesita Python, ni GPU, ni conexion.
    La grande (RoformerNet, roformer_drums.bsnn) separa; la nuestra de siempre (DemucsNet,
    htdemucs_drums.bsnn) ayuda con el hi-hat, que la grande a veces manda a otra pista. Las
    pistas suman exactamente la mezcla original. Si falta la grande separa solo la nuestra, y
    entonces no hay pista de percusion.

    El modelo va dentro del plugin (Contents/Resources) o en
    %APPDATA%/BeatShuffler/models.
*/
class StemSeparator
{
public:
    enum Stem { Kick, Snare, Toms, HiHat, Cymbals, Percussion, NumStems };

    /** Percussion puede venir vacia (nullptr): ver arriba. */

    using Stems = std::array<std::shared_ptr<juce::AudioBuffer<float>>, NumStems>;

    /** Donde esta el modelo (o un File vacio si no se encuentra). */
    static juce::File findModelFile();
    static bool isModelAvailable()      { return findModelFile().existsAsFile(); }

    /** progress recibe 0..1 y devuelve false para cancelar.
        Devuelve false si se cancela o si no hay modelo. Si devuelve true y error no esta vacio, ha
        separado solo con la red pequena, y error dice por que. */
    static bool separate (const juce::AudioBuffer<float>& input, double sampleRate, Stems& out,
                          const std::function<bool (float)>& progress = {}, juce::String* error = nullptr);

    /** Une las dos redes (orden de RoformerNet: kick, caja, hi-hat, toms, platos, percusion). Todo sale
        de 'big' menos el hi-hat, que en cada momento y frecuencia es el mas fuerte de los dos, salvo
        donde la grande oye mas percusion que hi-hat oye la pequena. La diferencia se reparte entre las
        demas pistas segun lo que suena en cada una: siguen sumando la mezcla. */
    static void combine (const std::array<std::vector<float>, 2>& mix, const std::array<std::array<std::vector<float>, 2>, 5>& small,
                         std::array<std::array<std::vector<float>, 2>, 6>& big);

    /** El cambio de frecuencia de muestreo de la red (sin retardo y sin plegado). */
    static std::vector<float> resampled (const float* in, int numIn, double fromRate, double toRate);

    static const char* getStemName (Stem s);
};

} // namespace bs
