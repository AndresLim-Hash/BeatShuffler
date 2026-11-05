#include "dsp/AddedKit.h"
#include "dsp/PluginResources.h"
#include "dsp/StemSeparator.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>

namespace bs
{

juce::String getTomSourceName (TomSource s)
{
    switch (s)
    {
        case TomSource::Made:    return "Creados";
        case TomSource::Studio:  return "Estudio";
        case TomSource::Heavy:   return "Grandes";
        case TomSource::Vintage: return "Vintage";
        case TomSource::Count:   break;
    }
    return {};
}

juce::String getPercSourceName (PercSource s)
{
    switch (s)
    {
        case PercSource::Acoustic: return "Acustica";
        case PercSource::Machine:  return "Maquina";
        case PercSource::Made:     return "Creada";
        case PercSource::Off:      return "Apagada";
        case PercSource::Count:    break;
    }
    return {};
}

namespace
{
    const char* percFile (PercSource s)
    {
        return s == PercSource::Acoustic ? "perc_acoustic.flac" : s == PercSource::Machine ? "perc_machine.flac" : "";
    }
}

bool isPercSourceAvailable (PercSource s)
{
    return (s != PercSource::Acoustic && s != PercSource::Machine) || findPluginResource (percFile (s)).existsAsFile();
}

namespace AddedKit
{

namespace
{
    constexpr int numToms = 3;
    constexpr double slotSeconds = 1.5;     // cada tom en tom_samples.flac (tools/make_tom_samples.py)
    using Sound = juce::AudioBuffer<float>;

    /** El golpe mas fuerte de una clase. */
    const Slice* loudest (const Session& s, DrumClass cls)
    {
        const Slice* best = nullptr;
        for (const auto& sl : s.slices)
            if (! sl.generated && sl.cls == cls && (best == nullptr || sl.velocity > best->velocity))
                best = &sl;
        return best;
    }

    /** Sus primeros 'seconds', desde el ataque. */
    Sound takeHit (const Session& s, const Slice* slice, double seconds, int numChannels)
    {
        Sound out (numChannels, 0);
        if (slice == nullptr)
            return out;

        const auto* src = s.recording.audioFor (*slice);
        const auto start = slice->audioStart() + slice->attack;
        if (src == nullptr || start >= src->getNumSamples())
            return out;

        const int n = (int) juce::jmin ((juce::int64) (seconds * s.recording.sampleRate), (juce::int64) src->getNumSamples() - start);
        out.setSize (numChannels, n);
        for (int ch = 0; ch < numChannels; ++ch)
            out.copyFrom (ch, 0, *src, juce::jmin (ch, src->getNumChannels() - 1), (int) start, n);
        return out;
    }

    /** El mismo sonido 'ratio' veces mas agudo (y mas corto). */
    Sound pitched (const Sound& in, double ratio, double sampleRate)
    {
        Sound out (in.getNumChannels(), 0);
        if (in.getNumSamples() < 2)
            return out;

        for (int ch = 0; ch < in.getNumChannels(); ++ch)
        {
            const auto y = StemSeparator::resampled (in.getReadPointer (ch), in.getNumSamples(), sampleRate * ratio, sampleRate);
            if (ch == 0)
                out.setSize (in.getNumChannels(), (int) y.size());
            out.copyFrom (ch, 0, y.data(), juce::jmin (out.getNumSamples(), (int) y.size()));
        }
        return out;
    }

    void addFaded (Sound& target, const Sound& layer, float gain, double fadeSeconds, double sampleRate)
    {
        const int n = juce::jmin (target.getNumSamples(), layer.getNumSamples(), (int) (fadeSeconds * sampleRate));
        for (int ch = 0; ch < target.getNumChannels() && n > 0; ++ch)
        {
            const float* x = layer.getReadPointer (juce::jmin (ch, layer.getNumChannels() - 1));
            float* y = target.getWritePointer (ch);
            for (int i = 0; i < n; ++i)
            {
                const float fade = 0.5f + 0.5f * std::cos (juce::MathConstants<float>::pi * (float) i / (float) n);
                y[i] += gain * fade * x[i];
            }
        }
    }

    /** Un tom con el golpe de la grabacion: el cuerpo es un tambor afinado y el ataque y el color salen
        de la caja (mas grave) y del kick (mas agudo). */
    Sound madeTom (const Sound& snare, const Sound& kick, double f0, double decay, double sampleRate, int numChannels)
    {
        Sound out (numChannels, (int) ((decay * 6.0 + 0.02) * sampleRate));
        out.clear();

        double phase = 0.0, phase2 = 0.0;
        for (int i = 0; i < out.getNumSamples(); ++i)
        {
            const double t = i / sampleRate;
            const double f = f0 * (1.0 + 0.30 * std::exp (-t / 0.018));        // el parche baja al empezar a vibrar
            phase += juce::MathConstants<double>::twoPi * f / sampleRate;
            phase2 += juce::MathConstants<double>::twoPi * f * 1.59 / sampleRate;
            const double body = std::sin (phase) * std::exp (-t / decay) + 0.22 * std::sin (phase2) * std::exp (-t / (0.55 * decay));
            for (int ch = 0; ch < numChannels; ++ch)
                out.setSample (ch, i, (float) (0.8 * body));
        }

        addFaded (out, pitched (snare, juce::jlimit (0.35, 0.9, f0 / 300.0), sampleRate), 0.45f, 0.05, sampleRate);
        addFaded (out, pitched (kick, juce::jlimit (1.2, 3.5, f0 / 70.0), sampleRate), 0.35f, 0.06, sampleRate);

        // Sin clic al acabar
        const int tail = juce::jmin (out.getNumSamples(), (int) (0.02 * sampleRate));
        out.applyGainRamp (out.getNumSamples() - tail, tail, 1.0f, 0.0f);
        return out;
    }

    /** count huecos seguidos de un archivo de samples, a la frecuencia de la grabacion. */
    std::vector<Sound> readSlots (const char* name, double seconds, int first, int count, double sampleRate, int numChannels)
    {
        const auto file = findPluginResource (name);
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (file.existsAsFile() ? formats.createReaderFor (file) : nullptr);
        if (reader == nullptr)
            return {};

        const int slot = (int) std::llround (seconds * reader->sampleRate);
        std::vector<Sound> sounds;
        for (int t = 0; t < count; ++t)
        {
            Sound raw ((int) reader->numChannels, slot);
            reader->read (&raw, 0, slot, (juce::int64) (first + t) * slot, true, true);

            Sound out (numChannels, slot);
            for (int ch = 0; ch < numChannels; ++ch)
                out.copyFrom (ch, 0, raw, juce::jmin (ch, raw.getNumChannels() - 1), 0, slot);

            if (std::abs (reader->sampleRate - sampleRate) > 0.5)
            {
                Sound converted (numChannels, 0);
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const auto y = StemSeparator::resampled (out.getReadPointer (ch), slot, reader->sampleRate, sampleRate);
                    if (ch == 0)
                        converted.setSize (numChannels, (int) y.size());
                    converted.copyFrom (ch, 0, y.data(), juce::jmin (converted.getNumSamples(), (int) y.size()));
                }
                out = std::move (converted);
            }

            // El hueco acaba en silencio: lo que importa es lo que suena
            int used = out.getNumSamples();
            while (used > 1 && out.getMagnitude (used - 1, 1) < 1.0e-5f)
                --used;
            out.setSize (numChannels, used, true);
            sounds.push_back (std::move (out));
        }
        return sounds;
    }

    std::vector<Sound> tomsFor (const Session& s, TomSource source, int numChannels)
    {
        const double sr = s.recording.sampleRate;

        if (source != TomSource::Made)
            if (auto toms = readSlots ("tom_samples.flac", slotSeconds, ((int) source - 1) * numToms, numToms, sr, numChannels); toms.size() == numToms)
                return toms;

        const auto snare = takeHit (s, loudest (s, DrumClass::Snare), 0.09, numChannels);
        const auto kick = takeHit (s, loudest (s, DrumClass::Kick), 0.12, numChannels);

        return { madeTom (snare, kick, 205.0, 0.11, sr, numChannels),
                 madeTom (snare, kick, 145.0, 0.14, sr, numChannels),
                 madeTom (snare, kick, 98.0, 0.18, sr, numChannels) };
    }
    /** Cada hueco de los kits de percusion, en el orden de tools/make_perc_samples.py. */
    struct PercSlot
    {
        DrumClass cls;
        float pitch;    // ordena los tambores de agudo a grave
        int midiNote;   // General MIDI
        float level;    // frente a la caja: acompana, no manda
    };

    constexpr PercSlot percSlots[] = {
        { DrumClass::Conga,      330.0f, 63, 0.70f }, { DrumClass::Conga,   200.0f, 64, 0.70f }, { DrumClass::Conga,   620.0f, 62, 0.70f },
        { DrumClass::Bongo,      700.0f, 60, 0.60f }, { DrumClass::Bongo,   420.0f, 61, 0.60f },
        { DrumClass::Timbale,   1000.0f, 65, 0.70f }, { DrumClass::Timbale, 700.0f, 66, 0.70f },
        { DrumClass::Cowbell,      0.0f, 56, 0.45f }, { DrumClass::Agogo,     0.0f, 67, 0.45f },
        { DrumClass::Wood,         0.0f, 75, 0.50f }, { DrumClass::Shaker,    0.0f, 70, 0.35f },
        { DrumClass::Scraper,      0.0f, 73, 0.40f }, { DrumClass::Tambourine, 0.0f, 54, 0.35f },
        { DrumClass::Triangle,     0.0f, 81, 0.30f },
        { DrumClass::WorldDrum,  420.0f, 77, 0.70f }, { DrumClass::WorldDrum, 110.0f, 78, 0.70f },   // djembe: tono y bajo
    };
    constexpr int numPerc = (int) std::size (percSlots);
    constexpr double percSlotSeconds = 1.0;

    /** Sonido metalico: dos parciales inarmonicos que se apagan. */
    Sound metal (double f1, double f2, double decay, double sampleRate, int numChannels)
    {
        Sound out (numChannels, (int) (decay * 6.0 * sampleRate));
        for (int i = 0; i < out.getNumSamples(); ++i)
        {
            const double t = i / sampleRate, w = juce::MathConstants<double>::twoPi * t;
            const auto v = (float) (0.5 * (std::sin (w * f1) + 0.7 * std::sin (w * f2)) * std::exp (-t / decay));
            for (int ch = 0; ch < numChannels; ++ch)
                out.setSample (ch, i, v);
        }
        return out;
    }

    /** Ruido corto con la forma del hat de la grabacion, o ruido solo si no hay hat. */
    Sound rattle (const Sound& hat, double seconds, double sampleRate, int numChannels)
    {
        Sound out (numChannels, (int) (seconds * sampleRate));
        juce::Random noise (7);
        for (int i = 0; i < out.getNumSamples(); ++i)
        {
            const auto fade = (float) std::exp (-(double) i / (0.35 * seconds * sampleRate));
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float h = i < hat.getNumSamples() ? hat.getSample (juce::jmin (ch, hat.getNumChannels() - 1), i) : 0.0f;
                out.setSample (ch, i, fade * (0.6f * h + 0.25f * (noise.nextFloat() * 2.0f - 1.0f)));
            }
        }
        return out;
    }

    /** Guiro: rascadas seguidas. */
    Sound scrape (const Sound& hat, double sampleRate, int numChannels)
    {
        const auto tick = rattle (hat, 0.018, sampleRate, numChannels);
        const int gap = (int) (0.021 * sampleRate);
        Sound out (numChannels, 5 * gap + tick.getNumSamples());
        out.clear();
        for (int k = 0; k < 6; ++k)
            for (int ch = 0; ch < numChannels; ++ch)
                out.addFrom (ch, juce::jmin (k * gap, out.getNumSamples() - tick.getNumSamples()), tick, ch, 0, tick.getNumSamples(), 0.5f + 0.1f * (float) k);
        return out;
    }

    std::vector<Sound> madePerc (const Session& s, int numChannels)
    {
        const double sr = s.recording.sampleRate;
        const auto snare = takeHit (s, loudest (s, DrumClass::Snare), 0.09, numChannels);
        const auto kick = takeHit (s, loudest (s, DrumClass::Kick), 0.12, numChannels);
        const auto hat = takeHit (s, loudest (s, DrumClass::ClosedHat), 0.1, numChannels);

        auto tambourine = rattle (hat, 0.12, sr, numChannels);
        const auto jingles = metal (5300.0, 7400.0, 0.03, sr, numChannels);
        for (int ch = 0; ch < numChannels; ++ch)
            tambourine.addFrom (ch, 0, jingles, ch, 0, juce::jmin (tambourine.getNumSamples(), jingles.getNumSamples()), 0.4f);

        return { madeTom (snare, kick, 330.0, 0.07, sr, numChannels), madeTom (snare, kick, 200.0, 0.10, sr, numChannels),
                 madeTom (snare, kick, 620.0, 0.03, sr, numChannels), madeTom (snare, kick, 700.0, 0.035, sr, numChannels),
                 madeTom (snare, kick, 420.0, 0.05, sr, numChannels), madeTom (snare, kick, 1000.0, 0.10, sr, numChannels),
                 madeTom (snare, kick, 700.0, 0.13, sr, numChannels), metal (560.0, 845.0, 0.09, sr, numChannels),
                 metal (900.0, 1360.0, 0.07, sr, numChannels), metal (2500.0, 3100.0, 0.012, sr, numChannels),
                 rattle (hat, 0.07, sr, numChannels), scrape (hat, sr, numChannels), std::move (tambourine),
                 metal (3200.0, 5100.0, 0.25, sr, numChannels), madeTom (snare, kick, 420.0, 0.05, sr, numChannels),
                 madeTom (snare, kick, 110.0, 0.12, sr, numChannels) };
    }

    std::vector<Sound> percFor (const Session& s, PercSource source, int numChannels)
    {
        if (source == PercSource::Made)
            return madePerc (s, numChannels);

        // Sin el kit pedido, el otro; sin ninguno, la creada
        for (auto kit : { source, PercSource::Acoustic, PercSource::Machine })
            if (kit != PercSource::Off)
                if (auto sounds = readSlots (percFile (kit), percSlotSeconds, 0, numPerc, s.recording.sampleRate, numChannels); (int) sounds.size() == numPerc)
                    return sounds;

        return madePerc (s, numChannels);
    }

    /** Un sonido anadido, listo para ir a las capas. */
    struct Added
    {
        Sound sound;
        DrumClass cls;
        float pitch;
        int midiNote;
    };
}

bool hasRecordedToms (const Session& s)
{
    return std::any_of (s.slices.begin(), s.slices.end(), [] (const Slice& sl) { return ! sl.generated && sl.cls == DrumClass::Tom; });
}

void attach (Session& s, TomSource tomSource, PercSource percSource)
{
    auto& rec = s.recording;

    if (! rec.isValid() || s.slices.empty())
        return;

    const int numChannels = rec.audio->getNumChannels();

    // A la altura de la caja: un fill no tiene que saltar de volumen
    const auto reference = takeHit (s, loudest (s, DrumClass::Snare), 0.05, numChannels);
    const float level = reference.getNumSamples() > 0 ? juce::jlimit (0.1f, 1.0f, 0.85f * reference.getMagnitude (0, reference.getNumSamples())) : 0.6f;
    const auto atLevel = [] (Sound& sound, float target)
    {
        if (const float peak = sound.getMagnitude (0, sound.getNumSamples()); peak > 0.0f)
            sound.applyGain (target / peak);
    };

    std::vector<Added> added;
    if (! hasRecordedToms (s))
    {
        auto toms = tomsFor (s, tomSource, numChannels);
        const std::array<float, numToms> pitch { 205.0f, 145.0f, 98.0f };
        const std::array<int, numToms> note { 48, 45, 43 };
        for (int t = 0; t < numToms; ++t)
        {
            atLevel (toms[(size_t) t], level);
            added.push_back ({ std::move (toms[(size_t) t]), DrumClass::Tom, pitch[(size_t) t], note[(size_t) t] });
        }
    }

    auto perc = percFor (s, percSource, numChannels);
    for (int p = 0; p < numPerc; ++p)
    {
        const auto& slot = percSlots[p];
        atLevel (perc[(size_t) p], level * slot.level);
        added.push_back ({ std::move (perc[(size_t) p]), slot.cls, slot.pitch, slot.midiNote });
    }

    // Las capas de lo analizado se quedan como estan; lo anadido va detras
    juce::int64 base = rec.layers != nullptr ? rec.layers->getNumSamples() : 0;
    std::vector<int> existing;
    for (int i = 0; i < (int) s.slices.size(); ++i)
        if (s.slices[(size_t) i].generated)
        {
            existing.push_back (i);
            base = juce::jmin (base, s.slices[(size_t) i].layerStart);
        }

    juce::int64 total = base;
    for (const auto& a : added)
        total += a.sound.getNumSamples();

    auto layers = std::make_shared<juce::AudioBuffer<float>> (numChannels, (int) total);
    layers->clear();
    if (rec.layers != nullptr)
        for (int ch = 0; ch < numChannels; ++ch)
            layers->copyFrom (ch, 0, *rec.layers, juce::jmin (ch, rec.layers->getNumChannels() - 1), 0, (int) base);

    juce::int64 at = base;
    for (size_t t = 0; t < added.size(); ++t)
    {
        const auto& a = added[t];
        for (int ch = 0; ch < numChannels; ++ch)
            layers->copyFrom (ch, (int) at, a.sound, ch, 0, a.sound.getNumSamples());

        if (existing.size() <= t)
        {
            s.slices.push_back ({});
            existing.push_back ((int) s.slices.size() - 1);
        }

        auto& sl = s.slices[(size_t) existing[t]];
        sl.generated = true;
        sl.cls = a.cls;
        sl.start = 0;
        sl.length = a.sound.getNumSamples();
        sl.layerStart = at;
        sl.pitchHz = a.pitch;
        sl.midiNote = a.midiNote;
        sl.velocity = 100;
        sl.confidence = 1.0f;
        sl.attack = 0;
        at += a.sound.getNumSamples();
    }

    rec.layers = std::move (layers);
}

} // namespace AddedKit
} // namespace bs
