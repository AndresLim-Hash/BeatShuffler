#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_data_structures/juce_data_structures.h>
#include "model/DrumTypes.h"

namespace bs
{

/** Un golpe detectado dentro de la grabacion. */
struct Slice
{
    juce::int64 start = 0;      // muestra de inicio dentro de la grabacion
    juce::int64 length = 0;     // en muestras (hasta el siguiente golpe)
    DrumClass cls = DrumClass::Perc;
    float confidence = 0.0f;    // 0..1
    int midiNote = 36;
    int velocity = 100;         // 1..127
    bool userLabelled = false;  // el usuario cambio la etiqueta a mano
    float pitchHz = 0.0f;       // tono grave dominante (ordena toms y congas de agudo a grave)
    int group = -1;             // golpes del mismo sonido comparten grupo
    DrumVariant variant = DrumVariant::None;   // variante (808, china, tabla...)
    float electronic = -1.0f;   // probabilidad de sonido electronico (-1 = sin dato)
    int reference = -1;         // sonido de referencia mas parecido (ReferenceLibrary)
    juce::int64 layerStart = -1;// >= 0: capa separada (su audio esta en Recording::layers)
    /** Muestras desde el inicio del recorte hasta el ataque (el punto que cae en la
        cuadricula). Antes del ataque hay un margen de silencio o de cola para el
        fundido de entrada. 0 = proyecto de una version anterior (ataque 1 ms despues
        del inicio, sin margen tras el final). */
    int attack = 0;
    /** Sonido anadido, no grabado (los toms creados o sampleados de los fills): esta en las capas, no
        es un golpe de la grabacion y solo suena si un fill lo usa. */
    bool generated = false;
    /** Otra toma del mismo sonido anadido (indice del principal): un instrumento tiene varios golpes distintos,
        como una mano real, y velocity dice lo fuerte que suena cada uno. */
    int variantOf = -1;
    /** Golpe reconstruido: su pista casi no lo tiene porque sonaba a la vez que otro. En su sitio suena lo
        grabado, y asi los stems siguen sumando la grabacion; llevado a otro sitio del patron suena este
        golpe limpio de su mismo acento (en las capas). */
    juce::int64 cleanStart = -1;
    juce::int64 cleanLength = 0;
    /** Solo durante el analisis: el ataque de ese golpe limpio en la grabacion y lo que dura. */
    juce::int64 rebuiltFrom = -1;
    juce::int64 rebuiltLength = 0;

    bool isLayer() const noexcept               { return layerStart >= 0; }
    /** Donde empieza su audio (en la grabacion o en las capas separadas). */
    juce::int64 audioStart() const noexcept     { return isLayer() ? layerStart : start; }
    /** Recorte con ataque medido: tras el final hay audio para el fundido cruzado
        (en las capas separadas, guardado a continuacion de cada capa). */
    bool hasAttack() const noexcept             { return attack > 0; }
    /** Desde donde lo analiza el clasificador (1 ms antes del ataque, como el detector). */
    juce::int64 analysisOffset (double sampleRate) const noexcept
    {
        return hasAttack() ? (juce::int64) juce::jmax (0, attack - (int) std::lround (0.001 * sampleRate)) : 0;
    }
};

/** Fundido cruzado entre recortes seguidos: la entrada de uno y la salida del
    anterior, sobre el margen antes del ataque (curvas complementarias que suman 1). */
inline int crossfadeSamples (double sampleRate) noexcept
{
    return juce::jmax (1, (int) std::lround (0.001 * sampleRate));
}

/** Audio grabado mas el contexto musical del DAW en el momento de grabar. */
struct Recording
{
    std::shared_ptr<juce::AudioBuffer<float>> audio;
    double sampleRate = 44100.0;
    double bpm = 120.0;
    int numerator = 4;
    int denominator = 4;
    int bars = 4;
    double startPpq = 0.0;      // posicion del DAW (en negras) donde empezo la grabacion

    /** Golpes que sonaban a la vez y se separaron (kick + hat...): el audio de cada
        capa, uno detras de otro. Los recortes con layerStart >= 0 leen de aqui. */
    std::shared_ptr<juce::AudioBuffer<float>> layers;

    bool isValid() const                { return audio != nullptr && audio->getNumSamples() > 0; }
    const juce::AudioBuffer<float>* audioFor (const struct Slice& s) const;
    double quartersPerBar() const       { return numerator * 4.0 / denominator; }
    double lengthInQuarters() const     { return bars * quartersPerBar(); }
    double samplesPerQuarter() const    { return sampleRate * 60.0 / bpm; }
    double sampleToQuarter (juce::int64 s) const { return (double) s / samplesPerQuarter(); }
};

/** Un golpe colocado en el patron editable. */
struct PatternHit
{
    int id = 0;             // identificador estable (seleccion, deshacer)
    int sliceIndex = 0;     // que recorte de la grabacion suena
    double ppq = 0.0;       // posicion logica en el loop, en negras [0, longitud)
    float gain = 1.0f;      // 0..2 (hasta +6 dB)
};

/** El patron editado: que golpes suenan, donde y con que volumen. */
struct Pattern
{
    std::vector<PatternHit> hits;
    int nextId = 1;

    PatternHit* find (int id);
    const PatternHit* find (int id) const;
};

/** Todo lo que se guarda con el proyecto del DAW. */
struct Session
{
    Recording recording;
    std::vector<Slice> slices;
    Pattern pattern;
    double selectionStart = 0.0;    // zona de trabajo (negras, posicion logica);
    double selectionEnd = 0.0;      // vacia si end <= start

    bool hasSelection() const       { return selectionEnd > selectionStart; }
};

namespace SessionIO
{
    /** Codifica la sesion (con el audio comprimido en FLAC) dentro de un ValueTree. */
    juce::ValueTree toValueTree (const Session& session);

    /** Reconstruye la sesion. Devuelve false si no hay grabacion valida. */
    bool fromValueTree (const juce::ValueTree& tree, Session& session);

    /** Un patron suelto. Al leerlo se quitan los golpes que no caben en la sesion. */
    juce::ValueTree toValueTree (const Pattern&);
    Pattern patternFrom (const juce::ValueTree&, const Session&);
}

} // namespace bs
