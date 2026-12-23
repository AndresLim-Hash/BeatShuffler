#pragma once

#include "dsp/StemSeparator.h"
#include <vector>

namespace bs
{

/**
    Golpes simultaneos en las pistas de la red. Cuando un hat cae a la vez que una caja, la mitad se va
    a la pista de la caja; y la caja, a la del kick cuando coincide con el.

    Se sabe que deberia haber un golpe por el ritmo (el pulso sigue a los dos lados) o porque el segundo
    oido (HitListener) lo oye en la mezcla, y que ahi suena algo en su banda. Se busca el golpe limpio de la
    misma grabacion con el acento de ese momento: el que cae en ese mismo sitio de otros compases, y si no el
    de los vecinos de su misma parte del pulso.
    Si es el mismo sonido (caja de ritmos), lo sustituye y lo resta de la otra pista. Si no (bateria
    tocada), restar anadiria ruido: la pista no se toca y el golpe del carril suena con ese golpe limpio.
    Siempre lo avisa para que el analisis cree ese golpe en su carril.

    Solo mueve audio entre dos pistas: su suma no cambia, y los stems siguen sumando la grabacion.
*/
namespace CoincidenceRepair
{
    struct Hit
    {
        juce::int64 at = 0;     // muestra del ataque
        int stem = 0;           // pista que ha recibido el golpe
        float level = 0.0f;     // nivel de pico del golpe en su banda
        juce::int64 cleanAt = -1;       // >= 0: la pista no lo tiene; ese golpe limpio suena en su lugar
        juce::int64 cleanLength = 0;    // lo que dura antes del siguiente golpe de su pista
    };

    /** Lo que oye el segundo oido: muestras donde empieza una caja y donde empieza un hat, en orden. */
    struct Heard
    {
        std::vector<juce::int64> snares, hats;
    };

    /** Las pistas arregladas (copias: las de entrada no se tocan). bpm <= 0: sin compas conocido.
        heard: nullptr sin segundo oido (solo cuenta el ritmo). */
    StemSeparator::Stems repaired (const StemSeparator::Stems&, double sampleRate, double bpm, double quartersPerBar,
                                   std::vector<Hit>* found = nullptr, const Heard* heard = nullptr);
}

} // namespace bs
