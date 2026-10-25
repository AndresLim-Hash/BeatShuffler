#pragma once

#include "model/SessionState.h"
#include "dsp/NeuralClassifier.h"
#include <functional>

namespace bs
{

class UserLearning;

/** Separacion de golpes que suenan a la vez (kick + hat...). */
enum class SeparationMode : int
{
    Off,    // cada golpe tal cual
    Fast,   // plantillas de la propia grabacion (NMF): rapido
    HQ,     // red LarsNet (kick, caja, toms, hats, platos) + plantillas: lento, mas limpio
    Stem,   // la grabacion es un solo instrumento (stem de caja, de toms...): sin capas y
            // todos los golpes de la misma familia
    Count
};

juce::String getSeparationName (SeparationMode m);

struct AnalysisOptions
{
    float sensitivity = 0.5f;
    SeparationMode separation = SeparationMode::Off;
    bool neural = true;                                  // red neuronal (si esta entrenada)
    const NeuralClassifier::Model* model = nullptr;      // nullptr: la integrada
    const UserLearning* learning = nullptr;              // correcciones del usuario
    /** Con la red: el detector trabaja mas sensible (+0,2) y la red descarta los golpes
        falsos con probabilidad >= 0,7. Medido con BeatShufflerValidate en maquinas no
        vistas: los mismos golpes reales que antes y un 40 % menos de golpes falsos. */
    float notHitThreshold = 0.7f;                        // >= 1: nunca descartar
    bool boostDetection = true;
    /** Con separacion: otro sonido de la grabacion (con golpes limpios) cuenta como capa
        de un golpe si, al explicar el golpe con las plantillas, suena al menos con esta
        fraccion del volumen de sus golpes limpios (el hat debajo de un kick...).
        >= 10: solo las probabilidades de la red. */
    float layerPresence = 0.35f;
    /** Agudo sobre grave (hat sobre kick): parecido minimo del espectro agudo con el
        de sus golpes limpios. */
    float layerMatch = 0.8f;
    /** Notas fantasma: golpes suaves con el timbre de una caja (o palmas, aro) de la
        grabacion se cuentan como esa caja, y se buscan las que el detector no vio.
        ghostDistance: distancia de timbre maxima a su grupo (la de agrupar es 6). */
    bool ghostNotes = true;
    float ghostDistance = 7.0f;
    /** Avance 0..1 y que se esta haciendo; devolver false cancela. */
    std::function<bool (float, const juce::String&)> progress;
};

struct AnalysisResult
{
    std::vector<Slice> slices;
    std::shared_ptr<juce::AudioBuffer<float>> layers;   // audio de las capas separadas
    int separatedHits = 0;
    int falseHitsRemoved = 0;                          // golpes falsos del detector descartados por la IA
    int ghostsAdded = 0;                               // notas fantasma que el detector no habia visto
    int ghostsRelabelled = 0;                          // golpes suaves que pasan a ser la caja (no otro instrumento)
    bool cancelled = false;
    juce::String note;                                  // aviso para la interfaz (p. ej. HQ no disponible)
};

/** Recorta la grabacion en golpes, los clasifica y (si se pide) separa las capas. */
class DrumAnalyzer
{
public:
    static AnalysisResult analyze (const Recording& recording, const AnalysisOptions& options);

    /** Sin separacion (pruebas y analisis rapido). */
    static std::vector<Slice> analyze (const Recording& recording, float sensitivity)
    {
        AnalysisOptions o;
        o.sensitivity = sensitivity;
        return analyze (recording, o).slices;
    }
};

} // namespace bs
