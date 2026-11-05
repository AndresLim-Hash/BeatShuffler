#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include "model/DrumTypes.h"
#include <map>
#include <vector>

namespace bs
{

/**
    Separacion continua (stems): cada tipo de sonido en todo el loop, con su cola entera.

    Los recortes se cortan en el golpe siguiente, asi que la cola de un kick acaba en el trozo
    del hat que viene detras. Aqui cada tipo es un espectrograma plantilla de ~0,5 s que suena
    donde hay un golpe suyo, con un volumen por golpe (NMF convolutiva guiada por los golpes
    detectados, como en Dittmar y Mueller, 2016). Las plantillas empiezan con los golpes limpios
    de la propia grabacion, cortadas antes del golpe siguiente y alargadas con su caida, y se
    ajustan a todo el loop. Cada stem sale de una mascara de Wiener: los stems suman
    exactamente la grabacion. El loop se trata como circular (la cola del final suena al
    principio).
*/
namespace ContinuousSeparator
{
    struct Hit
    {
        juce::int64 attack = 0;            // muestra del ataque
        DrumClass cls = DrumClass::Kick;
        bool clean = false;                // suena solo: sirve para empezar su plantilla
        int spread = 1;                    // tramas (~6 ms) de margen alrededor del ataque
        bool confirmed = true;             // false: lo vio solo el detector y no llego a ser golpe
    };

    struct Options
    {
        int iterations = 15;               // medido: con 30 el stem del kick no mejora y el analisis tarda la mitad mas
        double templateSeconds = 0.5;
        float maskPower = 2.0f;            // 2: Wiener con potencias; 1: con magnitudes
        bool adaptTemplates = true;        // ajustar las plantillas a todo el loop
        double highCut = 200.0;            // hats y platos empiezan sin nada por debajo (Hz); 0 = no
        double snareCut = 90.0;            // cajas, palmas y aros, igual
        bool enforceHigh = true;           // y en hats y platos esa banda no vuelve a crecer al ajustarlas
        bool enforceSnare = true;          // igual en cajas, palmas y aros
        double tailT60 = 0.75;             // la cola extrapolada de una plantilla cae al menos asi (s): kicks, cajas, toms, hats
        double ringingT60 = 2.0;           // y la de hat abierto, platos y triangulo
    };

    /** Un buffer por tipo (mismos canales y longitud que audio). */
    std::map<DrumClass, juce::AudioBuffer<float>> separate (const juce::AudioBuffer<float>& audio, double sampleRate,
                                                            const std::vector<Hit>& hits, const Options& options = {});
}

} // namespace bs
