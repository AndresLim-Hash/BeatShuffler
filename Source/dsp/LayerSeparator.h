#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include "model/DrumTypes.h"
#include <map>

namespace bs
{

/**
    Separacion rapida (modo FAST) de golpes que suenan a la vez (kick + hat,
    caja + crash...).

    Aprende de la propia grabacion: el espectro de cada tipo de sonido sale de
    sus golpes limpios (los que suenan solos). Un golpe con capas se explica
    como suma de esas plantillas con un volumen por trama (NMF con plantillas
    fijas) y cada capa se recupera con una mascara de Wiener. Las capas suman
    exactamente el golpe original.
*/
class LayerSeparator
{
public:
    LayerSeparator (const juce::AudioBuffer<float>& audio, double sampleRate);

    /** Un golpe limpio de ese tipo (se promedian hasta 8 por tipo). */
    void addTemplate (DrumClass cls, juce::int64 start, juce::int64 length);
    bool hasTemplate (DrumClass cls) const;

    struct Layer
    {
        DrumClass cls;
        juce::AudioBuffer<float> audio;   // mismos canales que la grabacion, 'length' muestras
    };

    /** Separa [start, start + length) en los tipos dados (todos con plantilla).
        source: audio del que se saca (por defecto, la grabacion). alignOffset: muestras
        desde start hasta el punto que corresponde al inicio de las plantillas (el margen
        antes del ataque). */
    std::vector<Layer> separate (juce::int64 start, juce::int64 length, const std::vector<DrumClass>& classes,
                                 const juce::AudioBuffer<float>* source = nullptr, int alignOffset = 0) const;

    /** Cuanto suena cada tipo al principio de un golpe (los primeros ~25 ms): su volumen
        al explicar el golpe con las plantillas dadas, frente al de sus golpes limpios
        (1 = como un golpe limpio tipico, 0 = no esta). Todos con plantilla. */
    std::vector<float> presence (juce::int64 start, juce::int64 length, const std::vector<DrumClass>& classes) const;

    /** Golpes limpios que forman la plantilla de un tipo. */
    int templateCount (DrumClass cls) const;

    /** Un sonido agudo (hat, shaker, plato) encima de uno grave (kick, tom): se mide
        solo en los agudos (5-16 kHz) y a partir de ~10 ms, donde el grave casi no
        suena, sin usar la plantilla del grave (en muchos loops todos los kicks llevan
        un hat encima y su plantilla ya lo contiene). level: volumen frente a sus
        golpes limpios; match: parecido del espectro con su plantilla (0..1). */
    struct HighPresence { float level = 0.0f, match = 0.0f; };
    HighPresence highPresence (juce::int64 start, DrumClass cls) const;


private:
    struct Template
    {
        std::vector<float> mag;   // [frame * bins + bin]
        int frames = 0;
        int count = 0;
        double level = 0.0;       // suma de la energia media (raiz) de sus golpes
    };

    std::vector<float> magnitudes (const juce::AudioBuffer<float>& src, juce::int64 start, int frames) const;
    HighPresence bandPresence (juce::int64 start, DrumClass cls, double loHz, double hiHz, int firstFrame, int lastFrame) const;

    const juce::AudioBuffer<float>& audio;
    double sampleRate;
    int fftOrder, n, hop, bins, templateFrames;
    std::vector<float> window;
    std::map<int, Template> templates;
};

} // namespace bs
