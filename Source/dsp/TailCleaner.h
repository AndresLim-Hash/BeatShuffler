#pragma once

#include "dsp/ContinuousSeparator.h"
#include <map>

namespace bs
{

/**
    Limpia la cola de cada stem de los restos del ataque de otros instrumentos.

    Ni la red ni las mascaras separan del todo un ataque: en la cola de un kick queda un chasquido del hat
    que entra despues, y al escuchar ese golpe suelto o su carril en solo se oye. Donde ataca otro instrumento
    y este no, lo que sube por encima de como sonaba justo antes no es suyo: se quita de su stem y se pasa al
    del instrumento que ha atacado. Los stems siguen sumando exactamente lo mismo.
*/
namespace TailCleaner
{
    using Stems = std::map<DrumClass, juce::AudioBuffer<float>>;

    void clean (Stems& stems, const std::vector<ContinuousSeparator::Hit>& hits, double sampleRate);
}

} // namespace bs
