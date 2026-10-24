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
        source: audio del que se saca (por defecto, la grabacion). */
    std::vector<Layer> separate (juce::int64 start, juce::int64 length, const std::vector<DrumClass>& classes,
                                 const juce::AudioBuffer<float>* source = nullptr) const;

private:
    struct Template
    {
        std::vector<float> mag;   // [frame * bins + bin]
        int frames = 0;
        int count = 0;
    };

    std::vector<float> magnitudes (const juce::AudioBuffer<float>& src, juce::int64 start, int frames) const;

    const juce::AudioBuffer<float>& audio;
    double sampleRate;
    int fftOrder, n, hop, bins, templateFrames;
    std::vector<float> window;
    std::map<int, Template> templates;
};

} // namespace bs
