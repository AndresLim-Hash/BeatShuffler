// Sintesis de golpes de bateria con parametros al azar (kick, caja, palmas...).
// La usan el banco de pruebas del clasificador y el entrenador de la red.

#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include "model/DrumTypes.h"

namespace drumsynth
{
    using namespace bs;

    constexpr double sr = 48000.0;
    constexpr double twoPi = juce::MathConstants<double>::twoPi;

    struct Rng
    {
        juce::Random r;
        explicit Rng (juce::int64 seed) : r (seed) {}
        double uni (double a, double b) { return a + (b - a) * r.nextDouble(); }
        float noise()                   { return r.nextFloat() * 2.0f - 1.0f; }
        bool coin (double p)            { return r.nextDouble() < p; }
    };

    /** Filtros de un polo para dar color al ruido. */
    struct OnePole
    {
        double a = 0.0, z = 0.0;
        void setLowpass (double hz)       { a = std::exp (-twoPi * hz / sr); }
        float lp (float x)                { z = (1.0 - a) * x + a * z; return (float) z; }
        float hp (float x)                { return x - lp (x); }
    };

    struct BandNoise
    {
        OnePole hp1, hp2, lp1, lp2;
        BandNoise (double lowHz, double highHz) { hp1.setLowpass (lowHz); hp2.setLowpass (lowHz); lp1.setLowpass (highHz); lp2.setLowpass (highHz); }
        float process (float x)                 { return lp2.lp (lp1.lp (hp2.hp (hp1.hp (x)))); }
    };

    using Sound = std::vector<float>;

    Sound make (double seconds) { return Sound ((size_t) (seconds * sr), 0.0f); }

    // --- Sintesis de cada instrumento, con parametros al azar --------------------
    Sound kick (Rng& r)
    {
        auto s = make (0.5);
        const double f0 = r.uni (38, 62), f1 = r.uni (100, 190), pd = r.uni (18, 55), ad = r.uni (5, 13);
        const double click = r.coin (0.6) ? r.uni (0.05, 0.35) : 0.0, drive = r.uni (1.0, 3.0);
        double ph = 0.0;
        BandNoise cn (1500, 8000);
        for (size_t i = 0; i < s.size(); ++i)
        {
            const double t = (double) i / sr;
            ph += twoPi * (f0 + (f1 - f0) * std::exp (-t * pd)) / sr;
            double v = std::sin (ph) * std::exp (-t * ad);
            if (t < 0.003) v += click * cn.process (r.noise()) * (1.0 - t / 0.003) * 4.0;
            s[i] = (float) (0.8 * std::tanh (drive * v) / std::tanh (drive));
        }
        return s;
    }

    Sound snare (Rng& r)
    {
        auto s = make (0.4);
        const double f = r.uni (150, 270), bd = r.uni (18, 40), nd = r.uni (9, 26);
        const double noiseLevel = r.uni (0.2, 0.75);   // 0.2 = caja apretada / poco bordon
        BandNoise wires (r.uni (900, 2500), r.uni (6000, 11000));
        for (size_t i = 0; i < s.size(); ++i)
        {
            const double t = (double) i / sr;
            const double body = (std::sin (twoPi * f * t) + 0.5 * std::sin (twoPi * f * 1.6 * t)) * std::exp (-t * bd);
            const double wire = wires.process (r.noise()) * 2.5 * std::exp (-t * nd);
            s[i] = (float) (0.55 * ((1.0 - noiseLevel) * body + noiseLevel * wire));
        }
        return s;
    }

    Sound clap (Rng& r)
    {
        auto s = make (0.35);
        const int bursts = 3 + r.r.nextInt (2);
        const double gap = r.uni (0.008, 0.014), tail = r.uni (9, 20);
        BandNoise bn (r.uni (700, 1200), r.uni (2500, 5000));
        for (size_t i = 0; i < s.size(); ++i)
        {
            const double t = (double) i / sr;
            double env = 0.0;
            for (int b = 0; b < bursts - 1; ++b)
                if (t >= b * gap) env = juce::jmax (env, std::exp (-(t - b * gap) * 230.0));
            const double last = (bursts - 1) * gap;
            if (t >= last) env = juce::jmax (env, std::exp (-(t - last) * tail));
            s[i] = (float) (0.9 * bn.process (r.noise()) * 2.5 * env);
        }
        return s;
    }

    Sound rim (Rng& r)
    {
        auto s = make (0.15);
        const double f = r.uni (380, 900), d = r.uni (50, 120);
        BandNoise cn (2000, 9000);
        for (size_t i = 0; i < s.size(); ++i)
        {
            const double t = (double) i / sr;
            double v = (std::sin (twoPi * f * t) + 0.6 * std::sin (twoPi * f * 2.3 * t)) * std::exp (-t * d);
            if (t < 0.0015) v += cn.process (r.noise()) * 3.0;
            s[i] = (float) (0.5 * v);
        }
        return s;
    }

    Sound hat (Rng& r, bool open)
    {
        auto s = make (open ? 0.6 : 0.12);
        const double d = open ? r.uni (4, 9) : r.uni (35, 90);
        const bool metallic = r.coin (0.5);   // tipo 808: ondas cuadradas inarmonicas
        double freqs[6] = { 205.3, 304.4, 369.6, 522.7, 540.0, 800.0 };
        const double scale = r.uni (0.9, 1.3);
        BandNoise hp (r.uni (5000, 8000), 16000);
        for (size_t i = 0; i < s.size(); ++i)
        {
            const double t = (double) i / sr;
            double v = r.noise();
            if (metallic)
            {
                v = 0.0;
                for (double f : freqs) v += std::sin (twoPi * f * scale * t) > 0 ? 1.0 : -1.0;
                v = v / 6.0 + 0.3 * r.noise();
            }
            s[i] = (float) (0.6 * hp.process ((float) v) * 2.0 * std::exp (-t * d));
        }
        return s;
    }

    Sound cymbal (Rng& r, bool crash)
    {
        auto s = make (crash ? 1.5 : 1.0);
        const double d = crash ? r.uni (1.5, 3.0) : r.uni (2.5, 5.0);
        BandNoise hp (crash ? 3000 : 5000, 15000);
        double partials[5];
        for (auto& p : partials) p = r.uni (2500, 6500);
        for (size_t i = 0; i < s.size(); ++i)
        {
            const double t = (double) i / sr;
            double tone = 0.0;
            for (double p : partials) tone += std::sin (twoPi * p * t);
            const double noiseAmt = crash ? 1.0 : 0.35;
            s[i] = (float) (0.45 * (hp.process (r.noise()) * 2.0 * noiseAmt + (crash ? 0.1 : 0.25) * tone / 5.0) * std::exp (-t * d));
        }
        return s;
    }

    Sound tom (Rng& r)
    {
        auto s = make (0.6);
        const double f = r.uni (80, 230), d = r.uni (5, 10);
        double ph = 0.0;
        for (size_t i = 0; i < s.size(); ++i)
        {
            const double t = (double) i / sr;
            ph += twoPi * f * (1.0 + 0.25 * std::exp (-t * 25.0)) / sr;
            double v = std::sin (ph) + 0.25 * std::sin (2.0 * ph + 0.3);
            if (t < 0.004) v += 0.3 * r.noise();
            s[i] = (float) (0.7 * v * std::exp (-t * d));
        }
        return s;
    }

    Sound handDrum (Rng& r, bool bongo)
    {
        auto s = make (0.35);
        const double f = bongo ? r.uni (380, 650) : r.uni (190, 380);
        const double d = bongo ? r.uni (14, 24) : r.uni (9, 16);
        const double slap = r.uni (0.0, 0.4);
        BandNoise sn (1000, 4000);
        for (size_t i = 0; i < s.size(); ++i)
        {
            const double t = (double) i / sr;
            double v = (std::sin (twoPi * f * t) + 0.3 * std::sin (twoPi * f * 2.02 * t)) * std::exp (-t * d);
            if (t < 0.004) v += slap * sn.process (r.noise()) * 3.0;
            s[i] = (float) (0.6 * v);
        }
        return s;
    }

    Sound cowbell (Rng& r)
    {
        auto s = make (0.35);
        const double f1 = r.uni (520, 600), f2 = f1 * r.uni (1.42, 1.52), d = r.uni (8, 15);
        OnePole lp; lp.setLowpass (4000);
        for (size_t i = 0; i < s.size(); ++i)
        {
            const double t = (double) i / sr;
            const double sq = (std::sin (twoPi * f1 * t) > 0 ? 1.0 : -1.0) + (std::sin (twoPi * f2 * t) > 0 ? 1.0 : -1.0);
            s[i] = (float) (0.3 * lp.lp ((float) sq) * std::exp (-t * d));
        }
        return s;
    }

    Sound shaker (Rng& r)
    {
        auto s = make (0.12);
        const double attack = r.uni (0.006, 0.015), len = r.uni (0.05, 0.09);
        BandNoise hp (r.uni (3500, 6000), 15000);
        for (size_t i = 0; i < s.size(); ++i)
        {
            const double t = (double) i / sr;
            const double env = t < attack ? t / attack : std::exp (-(t - attack) / (len * 0.35));
            s[i] = (float) (0.4 * hp.process (r.noise()) * 2.0 * env);
        }
        return s;
    }

    Sound synth (DrumClass c, Rng& r)
    {
        switch (c)
        {
            case DrumClass::Kick:      return kick (r);
            case DrumClass::Snare:     return snare (r);
            case DrumClass::Clap:      return clap (r);
            case DrumClass::Rim:       return rim (r);
            case DrumClass::Tom:       return tom (r);
            case DrumClass::ClosedHat: return hat (r, false);
            case DrumClass::OpenHat:   return hat (r, true);
            case DrumClass::Ride:      return cymbal (r, false);
            case DrumClass::Crash:     return cymbal (r, true);
            case DrumClass::Cowbell:   return cowbell (r);
            case DrumClass::Conga:     return handDrum (r, false);
            case DrumClass::Bongo:     return handDrum (r, true);
            case DrumClass::Shaker:    return shaker (r);
            default:                   return make (0.1);
        }
    }

    /** Los sonidos de arriba acaban en seco (el cencerro y las congas a unos -24 dB): ese
        corte es un clic con agudos que un detector fino ve como un golpe. Un fundido corto
        al final, como el de un sample editado. */
    Sound withFadeOut (Sound s, double seconds = 0.005)
    {
        const auto n = juce::jmin (s.size(), (size_t) (seconds * sr));
        for (size_t i = 0; i < n; ++i)
            s[s.size() - 1 - i] *= (float) i / (float) n;
        return s;
    }
}
