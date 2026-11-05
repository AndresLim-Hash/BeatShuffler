#include "dsp/TomKit.h"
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

namespace TomKit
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

    std::vector<Sound> sampledToms (int kit, double sampleRate, int numChannels)
    {
        const auto file = findPluginResource ("tom_samples.flac");
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (file.existsAsFile() ? formats.createReaderFor (file) : nullptr);
        if (reader == nullptr)
            return {};

        const int slot = (int) std::llround (slotSeconds * reader->sampleRate);
        std::vector<Sound> toms;
        for (int t = 0; t < numToms; ++t)
        {
            Sound raw ((int) reader->numChannels, slot);
            reader->read (&raw, 0, slot, (juce::int64) (kit * numToms + t) * slot, true, true);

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
            toms.push_back (std::move (out));
        }
        return toms;
    }

    std::vector<Sound> tomsFor (const Session& s, TomSource source, int numChannels)
    {
        const double sr = s.recording.sampleRate;

        if (source != TomSource::Made)
            if (auto toms = sampledToms ((int) source - 1, sr, numChannels); toms.size() == numToms)
                return toms;

        const auto snare = takeHit (s, loudest (s, DrumClass::Snare), 0.09, numChannels);
        const auto kick = takeHit (s, loudest (s, DrumClass::Kick), 0.12, numChannels);

        return { madeTom (snare, kick, 205.0, 0.11, sr, numChannels),
                 madeTom (snare, kick, 145.0, 0.14, sr, numChannels),
                 madeTom (snare, kick, 98.0, 0.18, sr, numChannels) };
    }
}

bool hasRecordedToms (const Session& s)
{
    return std::any_of (s.slices.begin(), s.slices.end(), [] (const Slice& sl) { return ! sl.generated && sl.cls == DrumClass::Tom; });
}

void attach (Session& s, TomSource source)
{
    auto& rec = s.recording;

    if (! rec.isValid() || s.slices.empty() || hasRecordedToms (s))
        return;

    const int numChannels = rec.audio->getNumChannels();
    auto toms = tomsFor (s, source, numChannels);

    // A la altura de la caja: un fill no tiene que saltar de volumen
    const auto reference = takeHit (s, loudest (s, DrumClass::Snare), 0.05, numChannels);
    const float level = reference.getNumSamples() > 0 ? juce::jlimit (0.1f, 1.0f, 0.85f * reference.getMagnitude (0, reference.getNumSamples())) : 0.7f;
    for (auto& t : toms)
        if (const float peak = t.getMagnitude (0, t.getNumSamples()); peak > 0.0f)
            t.applyGain (level / peak);

    // Las capas de lo analizado se quedan como estan; los toms van detras
    juce::int64 base = rec.layers != nullptr ? rec.layers->getNumSamples() : 0;
    std::vector<int> existing;
    for (int i = 0; i < (int) s.slices.size(); ++i)
        if (s.slices[(size_t) i].generated)
        {
            existing.push_back (i);
            base = juce::jmin (base, s.slices[(size_t) i].layerStart);
        }

    juce::int64 total = base;
    for (const auto& t : toms)
        total += t.getNumSamples();

    auto layers = std::make_shared<juce::AudioBuffer<float>> (numChannels, (int) total);
    layers->clear();
    if (rec.layers != nullptr)
        for (int ch = 0; ch < numChannels; ++ch)
            layers->copyFrom (ch, 0, *rec.layers, juce::jmin (ch, rec.layers->getNumChannels() - 1), 0, (int) base);

    const std::array<float, numToms> pitch { 205.0f, 145.0f, 98.0f };
    const std::array<int, numToms> note { 48, 45, 43 };
    juce::int64 at = base;
    for (int t = 0; t < numToms; ++t)
    {
        const auto& sound = toms[(size_t) t];
        for (int ch = 0; ch < numChannels; ++ch)
            layers->copyFrom (ch, (int) at, sound, ch, 0, sound.getNumSamples());

        if ((int) existing.size() <= t)
        {
            s.slices.push_back ({});
            existing.push_back ((int) s.slices.size() - 1);
        }

        auto& sl = s.slices[(size_t) existing[(size_t) t]];
        sl.generated = true;
        sl.cls = DrumClass::Tom;
        sl.start = 0;
        sl.length = sound.getNumSamples();
        sl.layerStart = at;
        sl.pitchHz = pitch[(size_t) t];
        sl.midiNote = note[(size_t) t];
        sl.velocity = 100;
        sl.confidence = 1.0f;
        sl.attack = 0;
        at += sound.getNumSamples();
    }

    rec.layers = std::move (layers);
}

} // namespace TomKit
} // namespace bs
