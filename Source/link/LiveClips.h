#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include "dsp/AudioFileLoader.h"
#include "link/MasterLink.h"

namespace bs
{

/** Ableton Live a traves de MASTER LINK: cargar el clip de audio seleccionado y devolverle el patron como clip MIDI.
    Source/link/MasterLink es una copia de MasterLink/receptor: los cambios se hacen alli. */
namespace LiveClips
{
    /** Por que no se puede cargar lo que hay seleccionado en Live (vacio: se puede). */
    juce::String whyNot (bool connected, const masterlink::Clip&);

    /** El trozo del archivo que usa el clip, con el tempo de su warp. */
    AudioFileLoader::Region regionOf (const masterlink::Clip&);

    /** Lo que se le manda a Live, en pulsos. */
    struct MidiClip
    {
        double beats = 0.0;
        std::vector<masterlink::Note> notes;
    };
    MidiClip fromMidiFile (const juce::MidiFile&);

    constexpr size_t maxNotes = 8192;       // por clip: el limite de MASTER LINK
    constexpr juce::uint32 patience = 6000; // milisegundos sin respuesta antes de darlo por perdido
}

} // namespace bs
