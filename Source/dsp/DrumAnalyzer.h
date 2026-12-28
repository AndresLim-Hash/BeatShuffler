#pragma once

#include "dsp/ContinuousSeparator.h"
#include "dsp/StemSeparator.h"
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
    HQ,     // nuestra red (kick, caja, toms, hats, platos): lento, mas limpio
    Stem,   // la grabacion es un solo instrumento (stem de caja, de toms...): sin capas y
            // todos los golpes de la misma familia
    Count
};

juce::String getSeparationName (SeparationMode m);

/** Lo que paso con cada golpe en cada etapa del analisis (para diagnosticar errores de
    reconocimiento y separacion; el plugin no lo usa). */
struct SliceTrace
{
    juce::int64 start = 0;                 // inicio del recorte (antes de partirlo en capas)
    int attack = 0;
    float peak = 0.0f;
    NeuralClassifier::Scores net {};       // la red sola
    NeuralClassifier::Scores scores {};    // red + reglas + biblioteca, como quedan al final
    DrumClass own = DrumClass::Count;      // lo que diria el golpe por si solo
    int cluster = -1, clusterSize = 0;     // grupo de golpes parecidos
    DrumClass clusterDecision = DrumClass::Count;
    DrumClass cls = DrumClass::Count;      // tipo final (del golpe principal)
    juce::String why;                      // por que tiene ese tipo
    struct Layer { DrumClass cls; juce::String why; float value = 0.0f, match = 0.0f; bool added = false; };
    std::vector<Layer> layers;             // capas que se miraron (anadidas o no) y por que
    juce::String separation;               // como se separo (vacio: no se separo)
    float residualMatch = -1.0f;           // kick = lo que no es el hat: parecido de ese resto con el kick (-1: no se miro)
};

struct AnalysisTrace
{
    std::vector<SliceTrace> slices;
    /** Golpes suaves que el detector no vio y que la busqueda de notas fantasma miro. */
    struct Ghost { juce::int64 at = 0; float distance = 0.0f, peakRatio = 0.0f, notHit = 0.0f, netSnare = 0.0f; juce::String verdict; };
    std::vector<Ghost> ghosts;
    std::array<int, numDrumClasses> templates {};   // golpes limpios de cada tipo (plantillas)
};

struct AnalysisOptions
{
    /** Si no es nullptr, se rellena con lo que paso en cada etapa (diagnostico). */
    AnalysisTrace* trace = nullptr;
    /** La perilla SENSIBILIDAD: cuan suave puede ser un golpe para contarlo (0..1).
        Mueve a la vez las tres etapas que deciden si un golpe suave existe:
          - el detector de inicios (umbrales general y de la banda aguda),
          - el descarte de golpes falsos de la red (mas sensible = descarta menos),
          - el nivel minimo de una nota fantasma (de -30 dB a -50 dB del golpe de caja).
        0,5 = el comportamiento de antes. Ver detectorSensitivity / falseHitThreshold. */
    float sensitivity = 0.5f;
    SeparationMode separation = SeparationMode::Off;
    bool neural = true;                                  // red neuronal (si esta entrenada)
    const NeuralClassifier::Model* model = nullptr;      // nullptr: la integrada
    const UserLearning* learning = nullptr;              // correcciones del usuario
    /** Pistas de la red de esta misma grabacion, de un analisis anterior (AnalysisResult::stems):
        HQ se salta la separacion, que es casi todo su tiempo. Solo se leen. */
    StemSeparator::Stems knownStems;
    /** HQ: recoloca los golpes que la red esconde en otra pista cuando suenan a la vez. */
    bool repairCoincidences = true;
    /** Si su pista no tiene el golpe (bateria tocada), suena con un golpe limpio de su mismo acento. */
    bool rebuildCoincidences = true;
    /** Quita de la cola de cada stem los restos del ataque de otros instrumentos (TailCleaner). */
    bool cleanTails = true;
    /** Descarte de golpes falsos de la red. < 0: segun la sensibilidad (0,5 a 0,9; en el
        centro 0,7, el elegido con BeatShufflerValidate). >= 1: nunca descartar. */
    float notHitThreshold = -1.0f;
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
    /** Un golpe que suena a caja solo es (o lleva) kick si su energia nueva por debajo de
        90 Hz llega a esta fraccion de la de los kicks de la grabacion. Sin ningun kick claro
        (un stem de caja), si el grave es al menos el 3 % de su energia por debajo de 2 kHz.
        Nunca se le quita el kick a un golpe que la red da como kick con 0,7 o mas. */
    float kickPresence = 0.1f;
    /** Y una caja lleva un kick debajo si ese grave nuevo llega a esta fraccion (y la red
        le da al kick al menos 0,15: una caja grave puede tener grave por debajo de 90 Hz). */
    float kickLayer = 0.4f;
    /** Detector de golpes por instrumento (OnsetNet, si esta entrenado). learnedOnsets: los
        golpes que el detector de inicios no ve (cajas fantasma, hats suaves) pasan a ser
        golpes. learnedLayers: un hat que empieza a la vez que un kick o una caja es una capa
        de ese golpe. Los dos siguen la perilla de sensibilidad. */
    bool learnedOnsets = true;
    bool learnedLayers = true;
    /** FAST y HQ: segundo oido (HitListener), una red que oye la mezcla entera. Crea los golpes que el
        analisis no vio (cajas bajo un kick...) y quita los que no oye nadie mas: lo que se cuela de un
        instrumento en la pista de otro. Sigue la perilla de sensibilidad. */
    bool secondEar = true;
    /** Familias del detector que pueden anadir golpes (bit = OnsetNet::Family): caja y hat.
        Medido en el GMD: los kicks, toms y platos nuevos no mejoraban nada y en la auditoria
        anadian trozos falsos (pistas de tom, reverb). */
    unsigned learnedOnsetFamilies = (1u << 1) | (1u << 2);
    /** FAST y HQ: cada golpe suena desde el stem continuo de su tipo (ContinuousSeparator),
        hasta el golpe siguiente de su mismo tipo, en vez de desde la mezcla hasta el golpe
        siguiente (la cola de cada instrumento iba al trozo que venia detras). */
    bool continuousStems = true;
    ContinuousSeparator::Options stemOptions;
    /** Avance 0..1 y que se esta haciendo; devolver false cancela. */
    std::function<bool (float, const juce::String&)> progress;
    /** Ya no hace falta este analisis? Se pregunta muy a menudo y desde varios hilos (ver Cancellation).
        Tras un "si" no puede volver al "no". */
    std::function<bool()> cancelled;
};

struct AnalysisResult
{
    std::vector<Slice> slices;
    std::shared_ptr<juce::AudioBuffer<float>> layers;   // audio de las capas separadas
    int separatedHits = 0;
    int falseHitsRemoved = 0;                          // golpes falsos del detector descartados por la IA
    int heardAdded = 0, heardRemoved = 0;              // golpes que anadio y quito el segundo oido (HitListener)
    int ghostsAdded = 0;                               // notas fantasma que el detector no habia visto
    int ghostsRelabelled = 0;                          // golpes suaves que pasan a ser la caja (no otro instrumento)
    int kicksRelabelled = 0;                           // "kicks" sin kick de verdad (cajas con cuerpo) que pasan a caja
    bool continuousStems = false;                      // los golpes suenan desde los stems continuos (en layers)
    bool cancelled = false;
    juce::String note;                                  // aviso para la interfaz (p. ej. HQ no disponible)
    StemSeparator::Stems stems;                         // las pistas de la red, tambien si luego se cancelo
};

/** Recorta la grabacion en golpes, los clasifica y (si se pide) separa las capas. */
class DrumAnalyzer
{
public:
    static AnalysisResult analyze (const Recording& recording, const AnalysisOptions& options);

    /** Golpes propios de cada pista de la red (muestra del ataque). */
    using StemAttacks = std::array<std::vector<juce::int64>, StemSeparator::NumStems>;

    /** Pista con la que se queda un golpe de percusion: la de percusion, si la red la da y suena en su
        ataque. Si no, la que mas suena, sin contar las que tienen un golpe suyo en ese momento (si no,
        se llevaba su audio y un kick quedaba mudo en su carril). -1 si ninguna de las libres suena de
        verdad: esa percusion no es un sonido aparte, solo lo que ya tocan los demas. */
    static int stemForPercussion (const StemSeparator::Stems& stems, const StemAttacks& own, juce::int64 attack, double sampleRate);

    /** Sensibilidad que recibe el detector de inicios. Con la red, el centro de la
        perilla (0,5) da 0,7 como antes, pero sin la zona muerta de antes (de 0,8 a 1 la
        perilla ya no hacia nada porque se sumaba 0,2 y se recortaba a 1). */
    static float detectorSensitivity (const AnalysisOptions& options);

    /** Probabilidad de "no es un golpe" a partir de la que se descarta un golpe. */
    static float falseHitThreshold (const AnalysisOptions& options);

    /** Sin separacion (pruebas y analisis rapido). */
    static std::vector<Slice> analyze (const Recording& recording, float sensitivity)
    {
        AnalysisOptions o;
        o.sensitivity = sensitivity;
        return analyze (recording, o).slices;
    }
};

} // namespace bs
