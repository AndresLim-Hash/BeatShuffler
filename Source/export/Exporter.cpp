#include "export/Exporter.h"
#include "dsp/PatternPlayer.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <set>

namespace bs::Exporter
{

namespace
{
    // La nota MIDI va en el ataque. La posicion de los golpes ya es la del ataque,
    // salvo en proyectos de versiones anteriores: alli el recorte empezaba 1 ms antes.
    constexpr double legacyPreRollSeconds = 0.001;

    juce::AudioPlayHead::PositionInfo positionAt (double ppq, double bpm, int num, int den)
    {
        juce::AudioPlayHead::PositionInfo info;
        info.setIsPlaying (true);
        info.setBpm (bpm);
        info.setTimeSignature (juce::AudioPlayHead::TimeSignature { num, den });
        info.setPpqPosition (ppq);
        return info;
    }
}

juce::AudioBuffer<float> render (const Session& session, const Groove& groove, int soloClass, const MixState& mix)
{
    const auto& rec = session.recording;

    if (! rec.isValid())
        return {};

    const double spq = rec.samplesPerQuarter();
    const double loop = rec.lengthInQuarters();
    const int loopSamples = (int) std::llround (loop * spq);
    const int channels = rec.audio->getNumChannels();
    constexpr int blockSize = 512;

    PatternPlayer player;
    player.prepare (rec.sampleRate);
    player.setSoloTag (soloClass);
    player.setSnapshot (PatternOps::buildSnapshot (rec, session.slices, session.pattern, groove, mix));

    juce::AudioBuffer<float> out (channels, loopSamples);
    out.clear();
    juce::AudioBuffer<float> block (channels, blockSize);

    // Dos vueltas: la segunda ya lleva las colas de la primera (loop sin cortes).
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int pos = 0; pos < loopSamples; pos += blockSize)
        {
            const int n = juce::jmin (blockSize, loopSamples - pos);
            juce::AudioBuffer<float> view (block.getArrayOfWritePointers(), channels, n);
            view.clear();

            const double ppq = rec.startPpq + pass * loop + (double) pos / spq;
            player.process (view, positionAt (ppq, rec.bpm, rec.numerator, rec.denominator), true);

            if (pass == 1)
                for (int ch = 0; ch < channels; ++ch)
                    out.copyFrom (ch, pos, view, ch, 0, n);
        }
    }

    out.applyGain (mix.outputGain);
    return out;
}

std::vector<DrumClass> classesInPattern (const Session& session, const MixState& mix)
{
    std::set<int> present;
    for (const auto& h : session.pattern.hits)
        if (juce::isPositiveAndBelow (h.sliceIndex, (int) session.slices.size()) && h.gain > 0.0f
            && mix.isAudible (session.slices[(size_t) h.sliceIndex].cls))
            present.insert ((int) session.slices[(size_t) h.sliceIndex].cls);

    std::vector<DrumClass> out;
    for (int c : present)
        out.push_back ((DrumClass) c);
    return out;
}

juce::MidiFile buildMidi (const Session& session, const Groove& groove, bool original, const MixState& mix)
{
    const auto& rec = session.recording;
    constexpr int ticksPerQuarter = 960;
    constexpr int channel = 10;   // canal de bateria General MIDI

    juce::MidiMessageSequence seq;
    seq.addEvent (juce::MidiMessage::textMetaEvent (3, original ? "BeatShuffler original" : "BeatShuffler"), 0);
    seq.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::round (60000000.0 / juce::jmax (1.0, rec.bpm))), 0);
    seq.addEvent (juce::MidiMessage::timeSignatureMetaEvent (rec.numerator, rec.denominator), 0);

    const double loop = rec.lengthInQuarters();
    const double legacyOffset = legacyPreRollSeconds * rec.bpm / 60.0;   // en negras
    const double noteLength = 0.25;                                      // semicorchea

    auto addNote = [&] (double q, const Slice& s, float gain)
    {
        if (! mix.isAudible (s.cls))
            return;

        q = std::fmod (q + (s.hasAttack() ? 0.0 : legacyOffset), loop);
        if (q < 0.0) q += loop;

        const int velocity = juce::jlimit (1, 127, (int) std::round (s.velocity * juce::jmin (gain, 1.5f)));
        const double on = q * ticksPerQuarter;
        const double off = juce::jmin (loop, q + noteLength) * ticksPerQuarter;

        seq.addEvent (juce::MidiMessage::noteOn (channel, s.midiNote, (juce::uint8) velocity), on);
        seq.addEvent (juce::MidiMessage::noteOff (channel, s.midiNote), juce::jmax (on + 1.0, off));
    };

    if (original)
    {
        for (const auto& s : session.slices)
            if (! s.generated)
                addNote (rec.sampleToQuarter (s.start + s.attack), s, 1.0f);
    }
    else
    {
        for (const auto& h : session.pattern.hits)
            if (juce::isPositiveAndBelow (h.sliceIndex, (int) session.slices.size()) && h.gain > 0.0f)
                addNote (groove.warp (h.ppq), session.slices[(size_t) h.sliceIndex], h.gain);
    }

    seq.sort();
    seq.updateMatchedPairs();
    seq.addEvent (juce::MidiMessage::endOfTrack(), loop * ticksPerQuarter);

    juce::MidiFile file;
    file.setTicksPerQuarterNote (ticksPerQuarter);
    file.addTrack (seq);
    return file;
}

bool writeWav (const juce::AudioBuffer<float>& audio, double sampleRate, const juce::File& file)
{
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);

    if (! static_cast<juce::FileOutputStream*> (stream.get())->openedOk())
        return false;

    juce::WavAudioFormat wav;
    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate (sampleRate)
                             .withNumChannels (audio.getNumChannels())
                             .withBitsPerSample (24);

    auto writer = wav.createWriterFor (stream, options);
    return writer != nullptr && writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
}

bool writeMidi (const juce::MidiFile& midi, const juce::File& file)
{
    file.deleteFile();
    juce::FileOutputStream out (file);
    return out.openedOk() && midi.writeTo (out, 1);
}

juce::File defaultFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
               .getChildFile ("BeatShuffler").getChildFile ("Exports");
}

juce::String baseName (const Session& session)
{
    const auto& rec = session.recording;
    const auto bpm = std::abs (rec.bpm - std::round (rec.bpm)) < 0.05 ? juce::String (juce::roundToInt (rec.bpm))
                                                                      : juce::String (rec.bpm, 1);
    return "BeatShuffler " + bpm + " BPM " + juce::String (rec.bars) + " compases "
         + juce::Time::getCurrentTime().formatted ("%H-%M-%S");
}

juce::String namePrefix (const juce::String& song, const juce::String& section)
{
    const auto part = [] (const juce::String& text, int longest)
    {
        const auto clean = juce::File::createLegalFileName (text).substring (0, longest).trim();
        return clean.isEmpty() ? juce::String() : clean + " - ";
    };
    return part (song, 30) + part (section, 24);
}

Files exportTo (const Session& session, const Groove& groove, const juce::File& folder, int what, const MixState& mix, const juce::String& place)
{
    Files files;

    if (! session.recording.isValid() || ! folder.createDirectory())
        return files;

    const auto base = place + baseName (session);
    const double sr = session.recording.sampleRate;

    if ((what & Audio) != 0)
    {
        const auto f = folder.getChildFile (base + " - patron.wav");
        if (writeWav (render (session, groove, -1, mix), sr, f))
            files.audio = f;
    }

    if ((what & Midi) != 0)
    {
        const auto f = folder.getChildFile (base + " - patron.mid");
        if (writeMidi (buildMidi (session, groove, false, mix), f))
            files.midi = f;
    }

    if ((what & MidiOriginal) != 0)
    {
        const auto f = folder.getChildFile (base + " - original.mid");
        if (writeMidi (buildMidi (session, groove, true, mix), f))
            files.midiOriginal = f;
    }

    if ((what & Stems) != 0)
    {
        const auto stemFolder = folder.getChildFile (base + " - stems");
        stemFolder.createDirectory();

        int index = 1;
        for (auto cls : classesInPattern (session, mix))
        {
            const auto f = stemFolder.getChildFile (juce::String (index++).paddedLeft ('0', 2) + " " + getClassName (cls) + ".wav");
            if (writeWav (render (session, groove, (int) cls, mix), sr, f))
                files.stems.add (f);
        }
    }

    return files;
}

} // namespace bs::Exporter
