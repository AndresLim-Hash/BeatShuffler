#pragma once

#include "dsp/NeuralClassifier.h"

namespace bs
{

/**
    Lo que el plugin aprende de tus correcciones (clic derecho -> tipo de sonido).

    Cada correccion guarda los rasgos del golpe y el tipo que elegiste en un
    archivo local (%APPDATA%\BeatShuffler\learned.bin, nada sale del ordenador).
    Al analizar, un golpe que se parece mucho a uno corregido toma su tipo: si
    usas los mismos kits, el plugin acierta a la primera la proxima vez.
*/
class UserLearning
{
public:
    using Input = std::array<float, NeuralClassifier::numInputs>;

    /** Archivo por defecto del usuario (se carga al crearlo). */
    static UserLearning& getDefault();

    explicit UserLearning (juce::File storage = {});

    void add (const HitFeatures& f, DrumClass cls);
    void clear();
    int size() const;

    /** Mezcla las puntuaciones con el voto de los ejemplos parecidos.
        Devuelve cuanto peso tuvo el voto (0 = ningun ejemplo cerca). */
    float adjust (const HitFeatures& f, NeuralClassifier::Scores& scores) const;

    /** Distancia por debajo de la cual dos golpes se consideran el mismo sonido.
        Medida con el entrenamiento: entre golpes del mismo sample la mediana es
        0,49; entre sonidos de tipos distintos, menos del 1 % baja de 0,70. */
    static constexpr float sameSoundDistance = 0.5f;
    static constexpr int maxExamples = 4000;

private:
    struct Example
    {
        Input x;
        DrumClass cls;
    };

    Input normalise (const HitFeatures& f) const;
    void load();
    void save() const;

    juce::File file;
    std::vector<Example> examples;
    mutable juce::CriticalSection lock;
};

} // namespace bs
