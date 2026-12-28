#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include "model/SessionState.h"
#include "model/Pattern.h"

namespace bs
{

/**
    Render y exportacion del patron: audio, stems y MIDI.

    El audio se genera con el mismo reproductor que suena en directo (fundidos,
    cortes por instrumento, swing), dura exactamente el loop y las colas que
    pasan del final vuelven al principio, para que enlace sin cortes al repetirse.
    Se exporta lo que se oye: los carriles en mute (o fuera del solo) no salen.
*/
namespace Exporter
{
    /** Patron renderizado. soloClass >= 0: solo ese tipo de sonido (stem). */
    juce::AudioBuffer<float> render (const Session& session, const Groove& groove, int soloClass = -1,
                                     const MixState& mix = {});

    /** Tipos de sonido que suenan en el patron (uno por stem). */
    std::vector<DrumClass> classesInPattern (const Session& session, const MixState& mix = {});

    /** MIDI de un golpe por nota (Drum Rack / General MIDI), canal 10.
        original = true: los golpes tal y como se grabaron. */
    juce::MidiFile buildMidi (const Session& session, const Groove& groove, bool original, const MixState& mix = {});

    bool writeWav (const juce::AudioBuffer<float>& audio, double sampleRate, const juce::File& file);
    bool writeMidi (const juce::MidiFile& midi, const juce::File& file);

    /** Carpeta por defecto: Documentos/BeatShuffler/Exports. */
    juce::File defaultFolder();

    /** Nombre base, por ejemplo "BeatShuffler 124 BPM 4 compases 01-32-10". */
    juce::String baseName (const Session& session);

    struct Files
    {
        juce::File audio, midi, midiOriginal;
        juce::Array<juce::File> stems;
    };

    enum What : int { Audio = 1, Midi = 2, MidiOriginal = 4, Stems = 8, All = 15 };

    /** Escribe lo pedido en la carpeta. Devuelve los archivos creados. place: lo que va delante del nombre (ver namePrefix). */
    Files exportTo (const Session& session, const Groove& groove, const juce::File& folder, int what,
                    const MixState& mix = {}, const juce::String& place = {});

    /** "Cancion - Seccion - ", para saber de donde es cada archivo; lo que no se sabe no se pone. El mismo formato que WAVIDI. */
    juce::String namePrefix (const juce::String& song, const juce::String& section);
}

} // namespace bs
