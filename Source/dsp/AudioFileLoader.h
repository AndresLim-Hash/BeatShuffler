#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include "model/SessionState.h"

namespace bs
{

/**
    Convierte un archivo de audio en una grabacion, como si se hubiera grabado en el DAW.

    Una grabacion lleva tempo y compases, y un archivo no siempre: el tempo sale de lo que diga el
    archivo (nombre, metadatos), del tempo del proyecto si la duracion encaja, o del propio audio.
*/
namespace AudioFileLoader
{
    /** Lo que se sabe del DAW en el momento de soltar el archivo. */
    struct Context
    {
        double hostBpm = 120.0;
        double hostSampleRate = 0.0;    // 0 = desconocida: el audio se queda a su frecuencia
        int numerator = 4, denominator = 4;
    };

    /** Solo un trozo del archivo: el clip que hay seleccionado en Ableton Live. Puede empezar antes del audio o
        acabar despues; eso es silencio. */
    struct Region
    {
        double start = 0.0, end = 0.0;  // segundos del archivo
        double bpm = 0.0;               // el de su warp; 0 = sin warp, se busca como en cualquier archivo
    };

    struct Timing
    {
        double bpm = 120.0;
        int bars = 1;
        juce::String source;            // de donde sale el tempo, para ensenarlo al usuario
    };

    constexpr double maxSeconds = 600.0;
    constexpr double minSeconds = 0.05;

    /** El tipo de archivo se puede leer (solo mira la extension). */
    bool canRead (const juce::File&);

    /** Comprueba la cabecera sin leer el audio. Devuelve el error para el usuario, o vacio. */
    juce::String check (const juce::File&, const Region* = nullptr);

    /** Tempo escrito en el nombre: "Funk 92 BPM" (explicit = true) o "Loop_Disco_115" (termina en un
        numero de 60 a 200: explicit = false). 0 = no hay. */
    double tempoFromName (const juce::String& fileNameWithoutExtension, bool& isExplicit);

    /** Tempo del audio por la periodicidad de sus ataques (60-200 BPM), con preferencia por los
        tempos cercanos a nearBpm. */
    double estimateTempo (const juce::AudioBuffer<float>&, double sampleRate, double nearBpm);

    /** Decide tempo y compases. namedBpm y metadataBpm: 0 si no hay. */
    Timing findTiming (const juce::AudioBuffer<float>&, double sampleRate, double namedBpm, bool namedExplicit,
                       double metadataBpm, const Context&);

    /** Lee el archivo. Devuelve el error para el usuario, o vacio si todo fue bien. Hilo de fondo. */
    juce::String load (const juce::File&, const Context&, Recording& out, juce::String& tempoSource, const Region* = nullptr);
}

} // namespace bs
