#pragma once

#include "dsp/NeuralClassifier.h"

namespace bs
{

/**
    Biblioteca de referencias: la "huella" (ultima capa oculta de la red) de cada
    sample etiquetado de la coleccion de cajas de ritmos y sintetizadores con la
    que se entreno la IA (models/references.bsref, generado por
    tools/TrainClassifier.cpp).

    Para cada golpe grabado busca el sample mas parecido ("se parece a: Roland
    TR-909, BD 1") y, si el entrenamiento demostro que ayuda, su voto se suma a
    la decision de la red.
*/
class ReferenceLibrary
{
public:
    struct Entry
    {
        DrumClass family = DrumClass::Perc;
        DrumVariant variant = DrumVariant::None;
        float electronic = 0.5f;
        int machine = -1;
        juce::String name;
    };

    /** La biblioteca que va con el plugin (se carga la primera vez). */
    static const ReferenceLibrary& get();

    bool load (const juce::File& file);
    bool isLoaded() const noexcept                      { return dims > 0 && ! entries.empty(); }
    int size() const noexcept                           { return (int) entries.size(); }

    /** Indice del sample mas parecido (de esa familia, o de cualquiera con Count). -1 si no hay. */
    int nearest (const std::vector<float>& embedding, DrumClass family = DrumClass::Count, float* similarity = nullptr) const;

    /** Voto de los 5 samples mas parecidos (suma 1). */
    NeuralClassifier::Scores vote (const std::vector<float>& embedding) const;

    const Entry& entry (int index) const                { return entries[(size_t) juce::jlimit (0, (int) entries.size() - 1, index)]; }
    juce::String getMachine (int index) const;
    /** "Roland TR-909 - BD 1" */
    juce::String describe (int index) const;

private:
    std::vector<float> normalise (const std::vector<float>& embedding) const;

    int dims = 0;
    std::vector<Entry> entries;
    std::vector<juce::int8> data;   // entries * dims, huellas normalizadas * 127
    juce::StringArray machines;
};

} // namespace bs
