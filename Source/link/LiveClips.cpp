#include "LiveClips.h"
#include <cmath>

namespace bs::LiveClips
{

juce::String whyNot (bool connected, const masterlink::Clip& clip)
{
    using Kind = masterlink::Clip::Kind;
    if (! connected)                return juce::String::fromUTF8 ("Falta MASTER LINK en una pista MIDI de tu proyecto de Live");
    if (clip.kind == Kind::Midi)    return juce::String::fromUTF8 ("El clip seleccionado en Live es MIDI: selecciona uno de audio");
    if (clip.kind != Kind::Audio)   return "Selecciona en Live un clip de audio";
    if (clip.path.empty() || ! (clip.end > clip.start) || ! std::isfinite (clip.end - clip.start))
        return "No se encuentra el archivo del clip seleccionado en Live";
    return {};
}

AudioFileLoader::Region regionOf (const masterlink::Clip& clip)
{
    const bool hasTempo = clip.warped && clip.bpm >= 10.0 && clip.bpm <= 1000.0;
    return { clip.start, clip.end, hasTempo ? clip.bpm : 0.0 };
}

MidiClip fromMidiFile (const juce::MidiFile& file)
{
    MidiClip out;
    const double ticks = file.getTimeFormat();
    if (ticks <= 0.0)
        return out;

    for (int t = 0; t < file.getNumTracks(); ++t)
    {
        auto track = *file.getTrack (t);
        track.updateMatchedPairs();

        for (const auto* event : track)
        {
            const auto& m = event->message;
            if (! m.isNoteOn() || event->noteOffObject == nullptr)
                continue;

            const double start = m.getTimeStamp() / ticks;
            const double length = event->noteOffObject->message.getTimeStamp() / ticks - start;
            if (length > 0.0)
                out.notes.push_back ({ m.getNoteNumber(), start, length, m.getVelocity() });
        }
        out.beats = juce::jmax (out.beats, track.getEndTime() / ticks);
    }
    return out;
}

} // namespace bs::LiveClips
