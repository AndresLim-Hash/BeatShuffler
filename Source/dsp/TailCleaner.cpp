#include "dsp/TailCleaner.h"
#include "dsp/Cancellation.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <climits>

namespace bs::TailCleaner
{

namespace
{
    constexpr int fftOrder = 9, frameSize = 1 << fftOrder, hop = frameSize / 4, numBins = frameSize / 2 + 1;
    constexpr int referenceFrames = 4;
    constexpr float allowedRise = 1.5f;      // +3,5 dB sobre como sonaba: su propia cola puede moverse un poco
    constexpr double overlapGain = 1.5;      // suma de Hann al cuadrado con solape de 4
    constexpr float ownHitShare = 0.25f;     // -12 dB bajo sus golpes: mas fuerte ya no es un resto, es un golpe suyo

    /** Mismo instrumento a efectos de la cola: las variantes de una familia comparten sonido. */
    int familyOf (DrumClass c)
    {
        switch (c)
        {
            case DrumClass::Kick:      return 0;
            case DrumClass::Snare:
            case DrumClass::Clap:
            case DrumClass::Rim:       return 1;
            case DrumClass::ClosedHat:
            case DrumClass::OpenHat:
            case DrumClass::Shaker:    return 2;
            case DrumClass::Tom:       return 3;
            case DrumClass::Ride:
            case DrumClass::Crash:     return 4;
            default:                   return 5 + (int) c;
        }
    }

    struct Frames
    {
        juce::dsp::FFT fft { fftOrder };
        std::array<float, frameSize> window;
        std::vector<float> spectrum = std::vector<float> ((size_t) frameSize * 2);

        Frames()
        {
            for (int i = 0; i < frameSize; ++i)
                window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / frameSize));
        }

        /** Espectro de un canal desde la muestra at (fuera del audio, silencio). */
        void forward (const float* x, int length, int at, std::vector<float>& out)
        {
            std::fill (out.begin(), out.end(), 0.0f);
            for (int i = 0; i < frameSize; ++i)
                if (const int k = at + i; k >= 0 && k < length)
                    out[(size_t) i] = x[k] * window[(size_t) i];
            fft.performRealOnlyForwardTransform (out.data(), true);
        }
    };

    /** Magnitud por banda de una trama, con los canales juntos: la decision es la misma en los dos. */
    void magnitudes (Frames& frames, const juce::AudioBuffer<float>& audio, int at, std::array<float, numBins>& mag)
    {
        mag.fill (0.0f);
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        {
            frames.forward (audio.getReadPointer (ch), audio.getNumSamples(), at, frames.spectrum);
            for (int b = 0; b < numBins; ++b)
                mag[(size_t) b] += std::hypot (frames.spectrum[(size_t) (2 * b)], frames.spectrum[(size_t) (2 * b + 1)]);
        }
    }

    /** Nivel mas alto de un audio en una zona (ventanas de 10 ms). */
    float loudest (const juce::AudioBuffer<float>& audio, int start, int end, int window)
    {
        float top = 0.0f;
        for (int at = juce::jmax (0, start); at < juce::jmin (end, audio.getNumSamples() - 1); at += window / 2)
            for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                top = juce::jmax (top, audio.getRMSLevel (ch, at, juce::jmin (window, audio.getNumSamples() - at)));
        return top;
    }

    /** Pasa de from a to lo que en la zona sube por encima de como sonaba from justo antes. */
    void moveRise (Frames& frames, juce::AudioBuffer<float>& from, juce::AudioBuffer<float>& to, int zoneStart, int zoneEnd)
    {
        // Como suena antes de la zona, banda a banda: la mediana no se deja engañar por una trama suelta
        std::array<std::array<float, numBins>, referenceFrames> reference;
        for (int f = 0; f < referenceFrames; ++f)
            magnitudes (frames, from, zoneStart - frameSize - f * hop, reference[(size_t) f]);

        std::array<float, numBins> limit;
        for (int b = 0; b < numBins; ++b)
        {
            std::array<float, referenceFrames> v;
            for (int f = 0; f < referenceFrames; ++f)
                v[(size_t) f] = reference[(size_t) f][(size_t) b];
            std::sort (v.begin(), v.end());
            limit[(size_t) b] = allowedRise * v[(size_t) referenceFrames / 2];
        }

        const int length = from.getNumSamples();
        const int first = zoneStart - frameSize / 2, last = zoneEnd - frameSize / 2;
        std::array<float, numBins> mag;
        std::vector<float> leak ((size_t) (last - first + frameSize + hop), 0.0f);

        for (int ch = 0; ch < from.getNumChannels(); ++ch)
        {
            std::fill (leak.begin(), leak.end(), 0.0f);
            for (int at = first; at <= last; at += hop)
            {
                magnitudes (frames, from, at, mag);
                frames.forward (from.getReadPointer (ch), length, at, frames.spectrum);
                bool any = false;
                for (int b = 0; b < numBins; ++b)
                {
                    const float keep = mag[(size_t) b] > limit[(size_t) b] ? limit[(size_t) b] / mag[(size_t) b] : 1.0f;
                    any = any || keep < 1.0f;
                    frames.spectrum[(size_t) (2 * b)] *= 1.0f - keep;
                    frames.spectrum[(size_t) (2 * b + 1)] *= 1.0f - keep;
                }
                if (! any)
                    continue;
                for (int b = 1; b < frameSize / 2; ++b)
                {
                    frames.spectrum[(size_t) (2 * (frameSize - b))] = frames.spectrum[(size_t) (2 * b)];
                    frames.spectrum[(size_t) (2 * (frameSize - b) + 1)] = -frames.spectrum[(size_t) (2 * b + 1)];
                }
                frames.fft.performRealOnlyInverseTransform (frames.spectrum.data());
                for (int i = 0; i < frameSize; ++i)
                    leak[(size_t) (at - first + i)] += frames.spectrum[(size_t) i] * frames.window[(size_t) i] / (float) overlapGain;
            }

            float* source = from.getWritePointer (ch);
            float* target = to.getWritePointer (juce::jmin (ch, to.getNumChannels() - 1));
            for (size_t i = 0; i < leak.size(); ++i)
                if (const int k = first + (int) i; k >= 0 && k < length)
                {
                    source[k] -= leak[i];
                    target[k] += leak[i];
                }
        }
    }
}

void clean (Stems& stems, const std::vector<ContinuousSeparator::Hit>& hits, double sampleRate)
{
    if (stems.size() < 2 || hits.empty())
        return;

    const auto ms = [sampleRate] (double v) { return (int) std::lround (v * 0.001 * sampleRate); };
    const int before = ms (25.0), after = ms (30.0);   // las mascaras reparten el ataque tambien hacia atras
    const int settle = ms (40.0);                      // despues de su propio ataque aun no hay cola que comparar
    const int shortest = ms (5.0);
    const int reach = frameSize + referenceFrames * hop;   // lo que hace falta antes de la zona para compararla

    auto ordered = hits;
    std::sort (ordered.begin(), ordered.end(), [] (const auto& a, const auto& b) { return a.attack < b.attack; });

    Frames frames;

    for (auto& [cls, stem] : stems)
    {
        std::vector<int> own;
        for (const auto& h : ordered)
            if (h.confirmed && familyOf (h.cls) == familyOf (cls))
                own.push_back ((int) h.attack);
        if (own.empty())
            continue;

        // Lo fuerte que son sus golpes (la mediana): un golpe suyo que el detector no vio no se le quita
        std::vector<float> levels;
        for (const int at : own)
            levels.push_back (loudest (stem, at, at + ms (30.0), ms (10.0)));
        std::nth_element (levels.begin(), levels.begin() + (std::ptrdiff_t) (levels.size() / 2), levels.end());
        const float tooLoud = ownHitShare * levels[levels.size() / 2];

        for (const auto& h : ordered)
        {
            if (familyOf (h.cls) == familyOf (cls) || stems.count (h.cls) == 0)
                continue;

            const int at = (int) h.attack;
            const auto next = std::lower_bound (own.begin(), own.end(), at);
            const int nextOwn = next != own.end() ? *next : INT_MAX;
            const int previousOwn = next != own.begin() ? *(next - 1) : INT_MIN / 2;

            // Con su propio ataque cerca no hay nada que limpiar: suena de verdad
            const int zoneStart = juce::jmax (at - before, previousOwn + settle);
            const int zoneEnd = (int) juce::jmin ((juce::int64) at + after, (juce::int64) nextOwn - ms (3.0));
            if (zoneEnd - zoneStart < shortest || at < zoneStart || zoneStart < reach)
                continue;

            if (loudest (stem, zoneStart, zoneEnd, ms (10.0)) > tooLoud)
                continue;

            Cancellation::check();
            moveRise (frames, stem, stems[h.cls], zoneStart, zoneEnd);
        }
    }
}

} // namespace bs::TailCleaner
