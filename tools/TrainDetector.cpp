// Entrena el detector de golpes por instrumento (OnsetNet) y genera
// Source/dsp/OnsetNetModel.inc.
//
// Datos (nunca las maquinas ni los samples de prueba de la auditoria):
//   - Loops sinteticos con verdad exacta, hechos con samples de las maquinas de
//     entrenamiento (catalogo) y de la bateria acustica de Zenodo (29kSamplesDrumsDataset),
//     incluidas sus combinaciones grabadas a la vez (hh+kd, hh+sd, kd+sd...). Golpes
//     simultaneos, desfases, cajas fantasma de -36 a -14 dB, hats suaves.
//   - Opcional (--gmd): Groove MIDI Dataset con audio (Magenta, CC BY 4.0), particion de
//     entrenamiento. La de validacion sirve siempre para elegir el modelo y los umbrales; la de
//     prueba no se toca.
// Particion de samples igual que el clasificador y la auditoria: hash(maquina + "1") % 100,
// < 80 entrenamiento, < 90 validacion, resto prueba.
//
// Uso: BeatShufflerTrainDetector --catalog <catalog.csv> --zenodo <29kSamplesDrumsDataset>
//          --out <OnsetNetModel.inc> [--gmd <carpeta groove>] [--loops 3000] [--epochs 30]
//          [--hidden 256,128] [--frames 1200000] [--threads N] [--seed 1] [--report <md>]

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/OnsetNet.h"
#include "model/DrumTypes.h"
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <cstdio>
#include <iostream>
#include <map>
#include <thread>

using namespace bs;

namespace
{
    constexpr int numFam = OnsetNet::numFamilies;
    constexpr int numIn = OnsetNet::numInputs;
    constexpr double rate = 44100.0;
    const char* famNames[] = { "Kick", "Caja", "Hat", "Tom", "Platos" };

    enum Split { Train, Val, Test };
    Split splitFor (const juce::String& key)
    {
        const auto h = (juce::uint32) (key + juce::String (1)).hashCode64();   // misma particion que el entrenador y la auditoria
        const int r = (int) (h % 100u);
        return r < 80 ? Train : r < 90 ? Val : Test;
    }

    DrumClass familyFromKey (const juce::String& s)
    {
        static const char* keys[numDrumClasses] = { "Kick", "Snare", "Clap", "Rim", "Tom", "ClosedHat", "OpenHat", "Ride", "Crash",
                                                    "Cowbell", "Conga", "Bongo", "Shaker", "Perc", "Tambourine", "Wood", "Timbale",
                                                    "Agogo", "Triangle", "Snap", "Scraper", "WorldDrum", "Fx" };
        for (int c = 0; c < numDrumClasses; ++c)
            if (s == keys[c])
                return (DrumClass) c;
        return DrumClass::Count;
    }

    // Papel de un sample en el loop
    enum Role { RKick, RSnare, RClap, RRim, RHat, ROpenHat, RShaker, RTom, RRide, RCrash, RPerc,
                RKickHat, RSnareHat, RKickSnare, RCombo, numRoles };

    struct Sample
    {
        std::vector<float> audio;
        int attack = 0;                          // muestra del ataque (primer valor > 3 % del pico)
        std::array<bool, numFam> families {};
        bool acoustic = false;
    };

    struct Pools
    {
        std::vector<Sample> samples;
        std::array<std::vector<int>, numRoles> byRole;
        std::array<std::vector<int>, numRoles> acousticByRole;
        int count (Role r) const { return (int) byRole[(size_t) r].size(); }
    };

    bool load (juce::AudioFormatManager& fm, const juce::File& file, double maxSeconds, Sample& s)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples <= 0)
            return false;
        const int n = (int) juce::jmin (reader->lengthInSamples, (juce::int64) (maxSeconds * reader->sampleRate));
        juce::AudioBuffer<float> b ((int) reader->numChannels, n);
        reader->read (&b, 0, n, 0, true, true);
        std::vector<float> m ((size_t) n, 0.0f);
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < n; ++i)
                m[(size_t) i] += b.getSample (ch, i) / (float) b.getNumChannels();
        if (std::abs (reader->sampleRate - rate) > 1.0)
        {
            std::vector<float> out ((size_t) (n * rate / reader->sampleRate));
            juce::LagrangeInterpolator li;
            li.process (reader->sampleRate / rate, m.data(), out.data(), (int) out.size());
            m = out;
        }
        float peak = 0.0f;
        for (auto v : m) peak = juce::jmax (peak, std::abs (v));
        if (peak < 1.0e-4f || m.size() < 64)
            return false;
        size_t first = 0;
        while (first < m.size() && std::abs (m[first]) < 0.03f * peak) ++first;
        const size_t keep = 88;   // 2 ms antes del ataque
        const size_t cut = first > keep ? first - keep : 0;
        m.erase (m.begin(), m.begin() + (std::ptrdiff_t) cut);
        for (auto& v : m) v *= 0.8f / peak;
        const size_t fade = juce::jmin (m.size() / 4, (size_t) (0.02 * rate));   // el corte final, sin clic
        for (size_t i = 0; i < fade; ++i)
            m[m.size() - 1 - i] *= (float) i / (float) fade;
        s.audio = std::move (m);
        s.attack = (int) (first - cut);
        return true;
    }

    /** Samples del catalogo (cajas de ritmos y sintes) y de Zenodo (bateria acustica). */
    void loadPools (Pools& train, Pools& val, const juce::File& catalog, const juce::File& zenodo, int seed)
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        juce::Random rng (seed);

        auto add = [&] (Pools& p, Sample&& s, Role role)
        {
            const int idx = (int) p.samples.size();
            p.byRole[(size_t) role].push_back (idx);
            if (s.acoustic) p.acousticByRole[(size_t) role].push_back (idx);
            p.samples.push_back (std::move (s));
        };

        // Catalogo: un maximo por papel (no hace falta todo para variar timbres)
        std::array<int, numRoles> cap {};
        cap.fill (0);
        cap[RKick] = 900; cap[RSnare] = 900; cap[RClap] = 300; cap[RRim] = 250; cap[RHat] = 900; cap[ROpenHat] = 400;
        cap[RShaker] = 150; cap[RTom] = 500; cap[RRide] = 250; cap[RCrash] = 350; cap[RPerc] = 500;
        juce::StringArray lines;
        catalog.readLines (lines);
        std::vector<std::tuple<juce::String, Role, Split>> rows;
        for (int i = 1; i < lines.size(); ++i)
        {
            const auto p = juce::StringArray::fromTokens (lines[i], ";", "");
            if (p.size() < 7) continue;
            const auto split = splitFor (p[5]);
            if (split == Test) continue;
            const auto fam = familyFromKey (p[1]);
            Role role;
            switch (fam)
            {
                case DrumClass::Kick: role = RKick; break;
                case DrumClass::Snare: role = RSnare; break;
                case DrumClass::Clap: role = RClap; break;
                case DrumClass::Rim: role = RRim; break;
                case DrumClass::ClosedHat: role = RHat; break;
                case DrumClass::OpenHat: role = ROpenHat; break;
                case DrumClass::Shaker: role = RShaker; break;
                case DrumClass::Tom: role = RTom; break;
                case DrumClass::Ride: role = RRide; break;
                case DrumClass::Crash: role = RCrash; break;
                case DrumClass::Count: case DrumClass::Fx: continue;   // sin etiqueta o efectos: fuera
                default: role = RPerc; break;
            }
            rows.push_back ({ p[0], role, split });
        }
        for (int i = (int) rows.size() - 1; i > 0; --i)
            std::swap (rows[(size_t) i], rows[(size_t) rng.nextInt (i + 1)]);
        std::array<int, numRoles> takenTrain {}, takenVal {};
        for (const auto& [path, role, split] : rows)
        {
            auto& taken = split == Train ? takenTrain : takenVal;
            const int limit = split == Train ? cap[(size_t) role] : cap[(size_t) role] / 6;
            if (taken[(size_t) role] >= limit) continue;
            Sample s;
            const bool longOne = role == ROpenHat || role == RRide || role == RCrash;
            if (! load (fm, juce::File (path), longOne ? 1.5 : 0.8, s)) continue;
            switch (role)
            {
                case RKick: s.families[OnsetNet::Kick] = true; break;
                case RSnare: case RClap: case RRim: s.families[OnsetNet::Snare] = true; break;
                case RHat: case ROpenHat: case RShaker: s.families[OnsetNet::Hat] = true; break;
                case RTom: s.families[OnsetNet::Tom] = true; break;
                case RRide: case RCrash: s.families[OnsetNet::Cymbal] = true; break;
                default: break;
            }
            ++taken[(size_t) role];
            add (split == Train ? train : val, std::move (s), role);
        }

        // Zenodo: carpetas por instrumento y combinaciones grabadas a la vez
        for (const auto& dir : zenodo.findChildFiles (juce::File::findDirectories, false))
        {
            const auto code = dir.getFileName();
            std::array<bool, numFam> fam {};
            for (const auto& part : juce::StringArray::fromTokens (code, "+", ""))
            {
                if (part == "kd") fam[OnsetNet::Kick] = true;
                else if (part == "sd") fam[OnsetNet::Snare] = true;
                else if (part == "hh") fam[OnsetNet::Hat] = true;
                else if (part == "ft" || part == "mt" || part == "ht") fam[OnsetNet::Tom] = true;
                else if (part == "cy" || part == "cr") fam[OnsetNet::Cymbal] = true;
            }
            int families = 0;
            for (auto f : fam) families += f ? 1 : 0;
            if (families == 0) continue;
            Role role = RCombo;
            if (families == 1)
                role = fam[OnsetNet::Kick] ? RKick : fam[OnsetNet::Snare] ? RSnare : fam[OnsetNet::Hat] ? RHat : fam[OnsetNet::Tom] ? RTom
                     : code == "cr" ? RCrash : RRide;
            else if (families == 2 && fam[OnsetNet::Kick] && fam[OnsetNet::Hat]) role = RKickHat;
            else if (families == 2 && fam[OnsetNet::Snare] && fam[OnsetNet::Hat]) role = RSnareHat;
            else if (families == 2 && fam[OnsetNet::Kick] && fam[OnsetNet::Snare]) role = RKickSnare;

            auto files = dir.findChildFiles (juce::File::findFiles, false, "*.wav");
            for (int i = files.size() - 1; i > 0; --i)
                files.swap (i, rng.nextInt (i + 1));
            int nTrain = 0, nVal = 0;
            const int limit = role == RCombo ? 150 : 400;
            for (const auto& f : files)
            {
                const auto split = splitFor (f.getFileName());
                if (split == Test) continue;
                int& n = split == Train ? nTrain : nVal;
                if (n >= (split == Train ? limit : limit / 6)) continue;
                Sample s;
                if (! load (fm, f, role == RCrash || role == RRide ? 1.5 : 0.8, s)) continue;
                s.families = fam;
                s.acoustic = true;
                ++n;
                add (split == Train ? train : val, std::move (s), role);
            }
        }
    }

    struct Recording
    {
        OnsetNet::Features features;
        std::vector<juce::uint8> target;   // [trama * numFam + familia]: 2 = inicio, 1 = trama vecina
        std::vector<std::pair<juce::int64, int>> onsets;   // verdad: muestra, familia
        bool gmd = false;
    };

    void finish (Recording& r, const std::vector<float>& mono, double sr)
    {
        r.features = OnsetNet::analyse (mono.data(), (int) mono.size(), sr);
        r.target.assign ((size_t) r.features.frames * numFam, 0);
        for (const auto& [s, fam] : r.onsets)
        {
            const int f = (int) std::lround ((double) s / r.features.hop);
            for (int k = -1; k <= 1; ++k)
            {
                const int u = f + k;
                if (u < 0 || u >= r.features.frames) continue;
                auto& t = r.target[(size_t) u * numFam + (size_t) fam];
                t = (juce::uint8) juce::jmax ((int) t, k == 0 ? 2 : 1);
            }
        }
    }

    /** Reverb sintetica (ruido con caida exponencial): los ecos no son golpes. Sin esto el
        detector anadia trozos falsos en grabaciones con reverb (medido en la auditoria). */
    void addReverb (std::vector<float>& x, juce::Random& r)
    {
        const double rt60 = 0.2 + 1.0 * r.nextDouble();
        const int pre = (int) ((0.005 + 0.025 * r.nextDouble()) * rate);
        const int irLen = pre + (int) (rt60 * rate);
        std::vector<float> ir ((size_t) irLen, 0.0f);
        float state = 0.0f;
        const float bright = 0.15f + 0.7f * r.nextFloat();
        for (int i = pre; i < irLen; ++i)
        {
            const double t = (double) (i - pre) / rate;
            state += bright * ((r.nextFloat() * 2.0f - 1.0f) - state);
            ir[(size_t) i] = (float) (state * std::pow (10.0, -3.0 * t / rt60));
        }
        int order = 1;
        while ((1 << order) < (int) x.size() + irLen) ++order;
        const int n = 1 << order;
        juce::dsp::FFT fft (order);
        std::vector<float> a ((size_t) n * 2, 0.0f), b ((size_t) n * 2, 0.0f);
        std::copy (x.begin(), x.end(), a.begin());
        std::copy (ir.begin(), ir.end(), b.begin());
        fft.performRealOnlyForwardTransform (a.data());
        fft.performRealOnlyForwardTransform (b.data());
        for (int k = 0; k <= n / 2; ++k)
        {
            const float ar = a[(size_t) (2 * k)], ai = a[(size_t) (2 * k + 1)], br = b[(size_t) (2 * k)], bi = b[(size_t) (2 * k + 1)];
            a[(size_t) (2 * k)] = ar * br - ai * bi;
            a[(size_t) (2 * k + 1)] = ar * bi + ai * br;
        }
        fft.performRealOnlyInverseTransform (a.data());
        // Nivel de la reverb frente a la senal seca: de -18 a -6 dB (en energia)
        double ex = 0.0, ew = 0.0;
        for (size_t i = 0; i < x.size(); ++i) { ex += (double) x[i] * x[i]; ew += (double) a[i] * a[i]; }
        if (ew <= 1.0e-20) return;
        const double wet = std::pow (10.0, (-18.0 + 12.0 * r.nextDouble()) / 20.0) * std::sqrt (ex / ew);
        for (size_t i = 0; i < x.size(); ++i) x[i] += (float) (wet * a[i]);
    }

    /** Un loop sintetico con su verdad. */
    Recording makeLoop (const Pools& p, juce::Random& r)
    {
        auto pick = [&] (Role role, bool acoustic) -> const Sample*
        {
            const auto& pool = acoustic && ! p.acousticByRole[(size_t) role].empty() ? p.acousticByRole[(size_t) role] : p.byRole[(size_t) role];
            return pool.empty() ? nullptr : &p.samples[(size_t) pool[(size_t) r.nextInt ((int) pool.size())]];
        };
        auto uniform = [&] (double a, double b) { return a + (b - a) * r.nextDouble(); };
        auto db = [] (double d) { return (float) std::pow (10.0, d / 20.0); };

        const bool acoustic = r.nextFloat() < 0.35f;
        const double tempo = uniform (70.0, 170.0), spq = rate * 60.0 / tempo, step = spq / 4.0;
        const int bars = r.nextFloat() < 0.5f ? 2 : 4, steps = 16 * bars;

        const Sample* kick = pick (RKick, acoustic);
        const float sr = r.nextFloat();
        const Sample* snare = sr < 0.15f ? pick (RClap, false) : sr < 0.25f ? pick (RRim, false) : pick (RSnare, acoustic);
        const Sample* hat = r.nextFloat() < 0.08f ? pick (RShaker, false) : pick (RHat, acoustic);
        const Sample* openHat = pick (ROpenHat, false);
        const Sample* tom1 = pick (RTom, acoustic);
        const Sample* tom2 = pick (RTom, acoustic);
        const Sample* crash = pick (RCrash, acoustic);
        const Sample* ride = pick (RRide, acoustic);
        const Sample* perc = pick (RPerc, false);
        if (kick == nullptr || snare == nullptr || hat == nullptr)
            return {};

        const double snareG = uniform (-3, 0), hatG = uniform (-16, -3), tomG = uniform (-6, 0), cymG = uniform (-12, -3), percG = uniform (-14, -4);
        const double ghostProb = r.nextFloat() < 0.55f ? uniform (0.05, 0.4) : 0.0;
        const float modeR = r.nextFloat();
        const int hatMode = modeR < 0.5f ? 0 : modeR < 0.82f ? 1 : modeR < 0.88f ? 2 : modeR < 0.93f ? 3 : 4;   // corcheas, semicorcheas, negras, sin hat, ride
        const bool fill = r.nextFloat() < 0.3f, percLoop = r.nextFloat() < 0.2f;
        // Cuanto acompana el hat al kick y a la caja (por loop). Sin esto la red aprendia "kick ->
        // hat": casi todos los kicks y cajas del entrenamiento llevaban un hat encima (medido en la
        // auditoria: hat inventado en el 47,6 % de los kicks solos, y en palmas).
        const double hatWithKick = r.nextFloat() < 0.3f ? 0.0 : uniform (0.0, 1.0);
        const double hatWithSnare = r.nextFloat() < 0.3f ? 0.0 : uniform (0.0, 1.0);
        const double kickOff = uniform (-6, 6), snareOff = uniform (-6, 6), hatOff = uniform (-12, 12), jitter = uniform (0, 6);

        struct Ev { double t; const Sample* s; float g; };
        std::vector<Ev> ev;
        auto put = [&] (int s, double offsetMs, const Sample* smp, double gainDb)
        {
            if (smp == nullptr) return;
            const double t = s * step + (offsetMs + jitter * (r.nextDouble() * 2.0 - 1.0)) * 0.001 * rate;
            ev.push_back ({ juce::jmax (0.0, t), smp, db (gainDb + uniform (-3, 0)) });
        };

        for (int s = 0; s < steps; ++s)
        {
            const int pos = s % 16;
            const bool inFill = fill && s >= steps - 8;
            const double pk = pos == 0 ? 0.95 : pos == 8 ? 0.5 : pos % 4 == 0 ? 0.2 : pos % 2 == 0 ? 0.2 : 0.08;
            const bool kickHere = r.nextDouble() < pk;
            bool hatHere = false;
            if (! inFill)
            {
                const double ph = hatMode == 0 ? (pos % 2 == 0 ? 0.95 : 0.0) : hatMode == 1 ? 0.92 : hatMode == 2 ? (pos % 4 == 0 ? 0.95 : 0.0) : 0.0;
                hatHere = r.nextDouble() < ph;
            }
            if (hatHere && kickHere && r.nextDouble() >= hatWithKick) hatHere = false;
            if (hatHere && (pos == 4 || pos == 12) && r.nextDouble() >= hatWithSnare) hatHere = false;
            // A veces el kick + hat es una grabacion de los dos a la vez (Zenodo)
            if (kickHere && hatHere && r.nextFloat() < 0.15f && p.count (RKickHat) > 0)
            {
                put (s, kickOff, pick (RKickHat, true), 0.0);
                hatHere = false;
            }
            else if (kickHere)
                put (s, kickOff, kick, 0.0);

            if (pos == 4 || pos == 12)
            {
                if (hatHere && r.nextFloat() < 0.12f && p.count (RSnareHat) > 0) { put (s, snareOff, pick (RSnareHat, true), snareG); hatHere = false; }
                else put (s, snareOff, snare, snareG);
            }
            else if (r.nextDouble() < ghostProb)
                put (s, snareOff, snare, snareG + uniform (-36, -14));

            if (hatHere)
            {
                if (pos % 4 == 2 && r.nextFloat() < 0.07f) put (s, hatOff, openHat, hatG + uniform (0, 4));
                else put (s, hatOff, hat, hatG + (pos % 4 == 0 ? 0.0 : uniform (-9, -2)));
            }
            if (hatMode == 4 && pos % 2 == 0)
                put (s, hatOff, ride, cymG);
            if (inFill && r.nextFloat() < 0.4f)
                put (s, 0.0, r.nextBool() ? tom1 : tom2, tomG);
            if (s == 0 && r.nextFloat() < 0.3f)
                put (s, 0.0, crash, cymG);
            if (percLoop && r.nextFloat() < 0.15f)
                put (s, 0.0, perc, percG);
            if (r.nextFloat() < 0.01f && p.count (RCombo) > 0)
                put (s, 0.0, pick (RCombo, true), 0.0);
        }

        const int length = (int) (steps * step + 0.6 * rate);
        std::vector<float> mono ((size_t) length, 0.0f);
        Recording rec;
        for (const auto& e : ev)
        {
            const auto start = (juce::int64) e.t - e.s->attack;
            for (size_t i = 0; i < e.s->audio.size(); ++i)
            {
                const auto j = start + (juce::int64) i;
                if (j >= 0 && j < length) mono[(size_t) j] += e.g * e.s->audio[i];
            }
            for (int f = 0; f < numFam; ++f)
                if (e.s->families[(size_t) f] && e.t < length)
                    rec.onsets.push_back ({ (juce::int64) e.t, f });
        }
        if (r.nextFloat() < 0.3f)
            addReverb (mono, r);
        if (r.nextFloat() < 0.5f)   // ruido de fondo
        {
            const float n = db (uniform (-80, -55));
            for (auto& v : mono) v += n * (r.nextFloat() * 2.0f - 1.0f);
        }
        finish (rec, mono, rate);
        return rec;
    }

    int gmdFamily (int note)
    {
        switch (note)
        {
            case 36: return OnsetNet::Kick;
            case 38: case 40: case 37: return OnsetNet::Snare;
            case 42: case 22: case 44: case 46: case 26: return OnsetNet::Hat;
            case 48: case 50: case 45: case 47: case 43: case 58: return OnsetNet::Tom;
            case 49: case 55: case 57: case 52: case 51: case 59: case 53: return OnsetNet::Cymbal;
            default: return -1;
        }
    }

    std::vector<Recording> loadGmd (const juce::File& root, const juce::String& split)
    {
        std::vector<Recording> out;
        juce::StringArray lines;
        root.getChildFile ("info.csv").readLines (lines);
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        for (int i = 1; i < lines.size(); ++i)
        {
            const auto p = juce::StringArray::fromTokens (lines[i], ",", "\"");
            if (p.size() < 11 || p[8].isEmpty() || p[10] != split) continue;
            std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (root.getChildFile (p[8])));
            juce::FileInputStream in (root.getChildFile (p[7]));
            juce::MidiFile midi;
            if (reader == nullptr || ! in.openedOk() || ! midi.readFrom (in)) continue;
            midi.convertTimestampTicksToSeconds();
            const int n = (int) reader->lengthInSamples;
            juce::AudioBuffer<float> b ((int) reader->numChannels, n);
            reader->read (&b, 0, n, 0, true, true);
            std::vector<float> mono ((size_t) n, 0.0f);
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                for (int k = 0; k < n; ++k)
                    mono[(size_t) k] += b.getSample (ch, k) / (float) b.getNumChannels();
            Recording rec;
            rec.gmd = true;
            for (int t = 0; t < midi.getNumTracks(); ++t)
                for (const auto* e : *midi.getTrack (t))
                    if (e->message.isNoteOn() && e->message.getVelocity() > 0)
                        if (const int f = gmdFamily (e->message.getNoteNumber()); f >= 0)
                            rec.onsets.push_back ({ (juce::int64) std::llround (e->message.getTimeStamp() * reader->sampleRate), f });
            finish (rec, mono, reader->sampleRate);
            out.push_back (std::move (rec));
        }
        return out;
    }

    //==============================================================================
    // Red (perceptron; misma forma que la del clasificador)

    struct Net
    {
        std::vector<int> sizes;
        std::vector<std::vector<float>> W, B;
        int layers() const { return (int) W.size(); }
    };

    struct Work
    {
        std::vector<std::vector<float>> acts, gW, gB;
        std::vector<float> delta, prevDelta, x;
        double loss = 0.0;
        explicit Work (const Net& n)
        {
            acts.resize ((size_t) n.layers() + 1);
            for (int l = 0; l < n.layers(); ++l) { gW.emplace_back (n.W[(size_t) l].size(), 0.0f); gB.emplace_back (n.B[(size_t) l].size(), 0.0f); }
            x.resize ((size_t) numIn);
        }
        void clear() { for (auto& g : gW) std::fill (g.begin(), g.end(), 0.0f); for (auto& g : gB) std::fill (g.begin(), g.end(), 0.0f); loss = 0.0; }
    };

    void forward (const Net& n, const float* x, std::vector<std::vector<float>>& acts)
    {
        acts[0].assign (x, x + n.sizes[0]);
        for (int l = 0; l < n.layers(); ++l)
        {
            const int in = n.sizes[(size_t) l], out = n.sizes[(size_t) l + 1];
            auto& a = acts[(size_t) l + 1];
            a.resize ((size_t) out);
            const bool last = l == n.layers() - 1;
            const float* prev = acts[(size_t) l].data();
            for (int o = 0; o < out; ++o)
            {
                float s = n.B[(size_t) l][(size_t) o];
                const float* row = n.W[(size_t) l].data() + (size_t) o * (size_t) in;
                for (int i = 0; i < in; ++i) s += row[i] * prev[i];
                a[(size_t) o] = last ? 1.0f / (1.0f + std::exp (-s)) : (s > 0.0f ? s : 0.01f * s);
            }
        }
    }

    void backward (const Net& n, Work& w, const float* target, const float* weight)
    {
        const int L = n.layers();
        auto& out = w.acts[(size_t) L];
        w.delta.assign (out.size(), 0.0f);
        for (size_t c = 0; c < out.size(); ++c)
        {
            const float p = juce::jlimit (1.0e-6f, 1.0f - 1.0e-6f, out[c]);
            w.loss += -weight[c] * (target[c] * std::log (p) + (1.0f - target[c]) * std::log (1.0f - p));
            w.delta[c] = weight[c] * (p - target[c]);
        }
        for (int l = L - 1; l >= 0; --l)
        {
            const int in = n.sizes[(size_t) l], outN = n.sizes[(size_t) l + 1];
            const float* prev = w.acts[(size_t) l].data();
            for (int o = 0; o < outN; ++o)
            {
                const float d = w.delta[(size_t) o];
                if (d == 0.0f) continue;
                w.gB[(size_t) l][(size_t) o] += d;
                float* row = w.gW[(size_t) l].data() + (size_t) o * (size_t) in;
                for (int i = 0; i < in; ++i) row[i] += d * prev[i];
            }
            if (l == 0) break;
            w.prevDelta.assign ((size_t) in, 0.0f);
            for (int o = 0; o < outN; ++o)
            {
                const float d = w.delta[(size_t) o];
                if (d == 0.0f) continue;
                const float* row = n.W[(size_t) l].data() + (size_t) o * (size_t) in;
                for (int i = 0; i < in; ++i) w.prevDelta[(size_t) i] += d * row[i];
            }
            const auto& a = w.acts[(size_t) l];
            for (int i = 0; i < in; ++i) w.prevDelta[(size_t) i] *= a[(size_t) i] > 0.0f ? 1.0f : 0.01f;
            std::swap (w.delta, w.prevDelta);
        }
    }

    OnsetNet::Model toModel (const Net& n, const std::vector<float>& mean, const std::vector<float>& scale)
    {
        OnsetNet::Model m;
        m.sizes = n.sizes;
        m.weights = n.W;
        m.biases = n.B;
        m.mean = mean;
        m.scale = scale;
        return m;
    }

    //==============================================================================
    // Evaluacion: inicios por familia frente a la verdad (+-50 ms, uno a uno)

    struct Score
    {
        std::array<int, numFam> truth {}, tp {}, fp {};
        int soloKick = 0, hatOnSoloKick = 0, soloSnare = 0, hatOnSoloSnare = 0;   // hats inventados
        float hatOnKickRate() const  { return soloKick > 0 ? (float) hatOnSoloKick / (float) soloKick : 0.0f; }
        float hatOnSnareRate() const { return soloSnare > 0 ? (float) hatOnSoloSnare / (float) soloSnare : 0.0f; }
        float f1 (int c) const
        {
            const int t = truth[(size_t) c], p = tp[(size_t) c] + fp[(size_t) c];
            return t + p > 0 ? 2.0f * (float) tp[(size_t) c] / (float) (t + p) : 0.0f;
        }
        float main() const { return (f1 (OnsetNet::Kick) + f1 (OnsetNet::Snare) + f1 (OnsetNet::Hat)) / 3.0f; }
    };

    void score (Score& sc, const Recording& r, const std::vector<float>& act, const std::array<float, numFam>& th)
    {
        const auto onsets = OnsetNet::pick (act, r.features, th);
        const auto tol = (juce::int64) (0.05 * r.features.sampleRate);
        for (int c = 0; c < numFam; ++c)
        {
            std::vector<juce::int64> truth, found;
            for (const auto& [s, f] : r.onsets) if (f == c) truth.push_back (s);
            for (const auto& o : onsets) if (o.family == c) found.push_back (o.sample);
            std::sort (truth.begin(), truth.end());
            std::vector<std::tuple<juce::int64, int, int>> pairs;
            for (size_t i = 0; i < truth.size(); ++i)
                for (size_t j = 0; j < found.size(); ++j)
                    if (std::abs (found[j] - truth[i]) <= tol) pairs.push_back ({ std::abs (found[j] - truth[i]), (int) i, (int) j });
            std::sort (pairs.begin(), pairs.end());
            std::vector<bool> ut (truth.size()), uf (found.size());
            int tp = 0;
            for (auto& [d, i, j] : pairs)
                if (! ut[(size_t) i] && ! uf[(size_t) j]) { ut[(size_t) i] = uf[(size_t) j] = true; ++tp; }
            sc.truth[(size_t) c] += (int) truth.size();
            sc.tp[(size_t) c] += tp;
            sc.fp[(size_t) c] += (int) found.size() - tp;
        }

        // Kicks y cajas sin un hat real en +-30 ms: se detecto un hat?
        const auto together = (juce::int64) (0.03 * r.features.sampleRate);
        auto trueNear = [&] (juce::int64 at, int fam) { for (const auto& [s, f] : r.onsets) if (f == fam && std::abs (s - at) <= together) return true; return false; };
        auto foundNear = [&] (juce::int64 at, int fam) { for (const auto& o : onsets) if (o.family == fam && std::abs (o.sample - at) <= together) return true; return false; };
        for (const auto& [s, f] : r.onsets)
            if ((f == OnsetNet::Kick || f == OnsetNet::Snare) && ! trueNear (s, OnsetNet::Hat))
            {
                const bool hat = foundNear (s, OnsetNet::Hat);
                if (f == OnsetNet::Kick) { ++sc.soloKick; sc.hatOnSoloKick += hat ? 1 : 0; }
                else { ++sc.soloSnare; sc.hatOnSoloSnare += hat ? 1 : 0; }
            }
    }

    /** Hats inventados en kicks y cajas solos (sinteticos + GMD juntos). */
    std::pair<float, float> inventedRates (const Score& a, const Score& b)
    {
        const int k = a.soloKick + b.soloKick, sn = a.soloSnare + b.soloSnare;
        return { k > 0 ? (float) (a.hatOnSoloKick + b.hatOnSoloKick) / (float) k : 0.0f,
                 sn > 0 ? (float) (a.hatOnSoloSnare + b.hatOnSoloSnare) / (float) sn : 0.0f };
    }
    constexpr float maxHatOnKick = 0.02f, maxHatOnSnare = 0.03f;
    float inventedPenalty (const Score& a, const Score& b)
    {
        const auto [k, s] = inventedRates (a, b);
        return 2.0f * juce::jmax (0.0f, k - maxHatOnKick) + 2.0f * juce::jmax (0.0f, s - maxHatOnSnare);
    }

    juce::String scoreLine (const Score& s)
    {
        juce::String t;
        for (int c = 0; c < numFam; ++c)
            t << famNames[c] << " F1 " << juce::String (100.0f * s.f1 (c), 1) << " (P " << juce::String (s.tp[(size_t) c] + s.fp[(size_t) c] > 0 ? 100.0 * s.tp[(size_t) c] / (s.tp[(size_t) c] + s.fp[(size_t) c]) : 0.0, 1)
              << " R " << juce::String (s.truth[(size_t) c] > 0 ? 100.0 * s.tp[(size_t) c] / s.truth[(size_t) c] : 0.0, 1) << ")  ";
        t << "hat inventado en kicks solos " << juce::String (100.0f * s.hatOnKickRate(), 1) << " % (" << s.soloKick << "), en cajas solas "
          << juce::String (100.0f * s.hatOnSnareRate(), 1) << " % (" << s.soloSnare << ")  ";
        return t;
    }

    void writeInc (const juce::File& file, const OnsetNet::Model& m, const juce::String& summary)
    {
        juce::MemoryOutputStream s;
        s << "// Generado por tools/TrainDetector.cpp (no editar a mano).\n";
        for (const auto& line : juce::StringArray::fromLines (summary)) s << "// " << line << "\n";
        auto arr = [&] (const char* name, const std::vector<float>& v)
        {
            s << "static const float " << name << "[] = {";
            char buf[32];
            for (size_t i = 0; i < v.size(); ++i)
            {
                if (i % 12 == 0) s << "\n    ";
                std::snprintf (buf, sizeof (buf), "%.7gf,", (double) v[i]);
                s << buf;
            }
            s << "\n};\n";
        };
        s << "static const int onsetLayers = " << (int) m.sizes.size() - 1 << ";\n";
        s << "static const int onsetSizes[] = {";
        for (auto v : m.sizes) s << " " << v << ",";
        s << " };\n";
        arr ("onsetMean", m.mean);
        arr ("onsetScale", m.scale);
        std::vector<float> w, b;
        for (const auto& l : m.weights) w.insert (w.end(), l.begin(), l.end());
        for (const auto& l : m.biases) b.insert (b.end(), l.begin(), l.end());
        arr ("onsetWeights", w);
        arr ("onsetBiases", b);
        arr ("onsetThresholds", std::vector<float> (m.thresholds.begin(), m.thresholds.end()));
        file.replaceWithText (s.toString());
    }
}

int main (int argc, char** argv)
{
    juce::File catalog, zenodo, gmd, out, report;
    int loops = 3000, epochs = 30, framesPerEpoch = 1200000, seed = 1;
    bool gmdTrain = true;   // --gmd-train 0: el GMD solo para elegir el modelo y los umbrales (validation)
    int threads = juce::jmax (1, (int) std::thread::hardware_concurrency());
    std::vector<int> hidden { 256, 128 };
    for (int i = 1; i + 1 < argc; i += 2)
    {
        const juce::String k (argv[i]), v (argv[i + 1]);
        if (k == "--catalog") catalog = juce::File (v);
        else if (k == "--zenodo") zenodo = juce::File (v);
        else if (k == "--gmd") gmd = juce::File (v);
        else if (k == "--out") out = juce::File (v);
        else if (k == "--report") report = juce::File (v);
        else if (k == "--loops") loops = v.getIntValue();
        else if (k == "--epochs") epochs = v.getIntValue();
        else if (k == "--frames") framesPerEpoch = v.getIntValue();
        else if (k == "--threads") threads = juce::jmax (1, v.getIntValue());
        else if (k == "--seed") seed = v.getIntValue();
        else if (k == "--gmd-train") gmdTrain = v.getIntValue() != 0;
        else if (k == "--hidden") { hidden.clear(); for (auto& h : juce::StringArray::fromTokens (v, ",", "")) hidden.push_back (h.getIntValue()); }
    }
    if (! catalog.existsAsFile() || ! zenodo.isDirectory() || out == juce::File())
    {
        std::cout << "Uso: BeatShufflerTrainDetector --catalog <catalog.csv> --zenodo <carpeta> --out <OnsetNetModel.inc> [--gmd <groove>] [--loops 3000] [--epochs 30]\n";
        return 1;
    }
    const auto started = juce::Time::getMillisecondCounterHiRes();
    auto elapsed = [&] { return juce::String ((juce::Time::getMillisecondCounterHiRes() - started) / 60000.0, 1) + " min"; };

    // --- Datos -----------------------------------------------------------------------
    Pools trainPool, valPool;
    loadPools (trainPool, valPool, catalog, zenodo, seed);
    std::cout << "Samples: " << trainPool.samples.size() << " de entrenamiento, " << valPool.samples.size() << " de validacion (" << elapsed() << ")\n";
    for (int r = 0; r < numRoles; ++r)
        std::cout << "  papel " << r << ": " << trainPool.count ((Role) r) << " / " << valPool.count ((Role) r) << "\n";

    std::vector<Recording> train, valSynth, valGmd;
    {
        std::vector<Recording> made ((size_t) loops + (size_t) loops / 8);
        std::atomic<int> next { 0 };
        std::vector<std::thread> pool;
        for (int t = 0; t < threads; ++t)
            pool.emplace_back ([&]
            {
                for (int i = next++; i < (int) made.size(); i = next++)
                {
                    juce::Random r ((juce::int64) seed * 1000003 + i);
                    made[(size_t) i] = makeLoop (i < loops ? trainPool : valPool, r);
                }
            });
        for (auto& th : pool) th.join();
        for (int i = 0; i < (int) made.size(); ++i)
            if (made[(size_t) i].features.frames > 0)
                (i < loops ? train : valSynth).push_back (std::move (made[(size_t) i]));
    }
    std::cout << "Loops sinteticos: " << train.size() << " de entrenamiento, " << valSynth.size() << " de validacion (" << elapsed() << ")\n";
    const bool useGmd = gmd.isDirectory();
    if (useGmd)
    {
        if (gmdTrain)
        {
            auto g = loadGmd (gmd, "train");
            std::cout << "GMD entrenamiento: " << g.size() << " interpretaciones\n";
            for (auto& r : g) train.push_back (std::move (r));
        }
        valGmd = loadGmd (gmd, "validation");
        std::cout << "GMD validacion: " << valGmd.size() << " interpretaciones (" << elapsed() << ")\n";
    }

    // Tramas de entrenamiento y normalizacion de la entrada
    std::vector<std::pair<int, int>> frames;   // grabacion, trama
    std::array<double, numFam> pos {};
    for (int ri = 0; ri < (int) train.size(); ++ri)
        for (int t = 0; t < train[(size_t) ri].features.frames; ++t)
        {
            frames.push_back ({ ri, t });
            for (int c = 0; c < numFam; ++c) pos[(size_t) c] += train[(size_t) ri].target[(size_t) t * numFam + (size_t) c] == 2 ? 1 : 0;
        }
    std::array<float, numFam> posWeight {};
    for (int c = 0; c < numFam; ++c)
        posWeight[(size_t) c] = (float) juce::jlimit (1.0, 12.0, std::sqrt (((double) frames.size() - pos[(size_t) c]) / juce::jmax (1.0, pos[(size_t) c])));
    std::cout << "Tramas: " << frames.size() << "; inicios por familia:";
    for (int c = 0; c < numFam; ++c) std::cout << " " << famNames[c] << " " << (int) pos[(size_t) c] << " (peso " << posWeight[(size_t) c] << ")";
    std::cout << "\n";

    juce::Random rng (seed);
    std::vector<float> mean ((size_t) numIn, 0.0f), scale ((size_t) numIn, 1.0f);
    {
        std::vector<double> s1 ((size_t) numIn, 0.0), s2 ((size_t) numIn, 0.0);
        std::vector<float> x ((size_t) numIn);
        const int n = juce::jmin (200000, (int) frames.size());
        for (int i = 0; i < n; ++i)
        {
            const auto& [ri, t] = frames[(size_t) rng.nextInt ((int) frames.size())];
            OnsetNet::makeInput (train[(size_t) ri].features, t, x.data());
            for (int k = 0; k < numIn; ++k) { s1[(size_t) k] += x[(size_t) k]; s2[(size_t) k] += (double) x[(size_t) k] * x[(size_t) k]; }
        }
        for (int k = 0; k < numIn; ++k)
        {
            const double m = s1[(size_t) k] / n, var = juce::jmax (1.0e-6, s2[(size_t) k] / n - m * m);
            mean[(size_t) k] = (float) m;
            scale[(size_t) k] = (float) (1.0 / std::sqrt (var));
        }
    }

    // --- Entrenamiento ---------------------------------------------------------------
    Net net;
    net.sizes = { numIn };
    for (auto h : hidden) net.sizes.push_back (h);
    net.sizes.push_back (numFam);
    for (size_t l = 0; l + 1 < net.sizes.size(); ++l)
    {
        const int in = net.sizes[l], o = net.sizes[l + 1];
        const float sc = std::sqrt (2.0f / (float) in);
        net.W.emplace_back ((size_t) in * (size_t) o);
        for (auto& w : net.W.back()) w = (rng.nextFloat() * 2.0f - 1.0f) * sc * 1.7f;
        net.B.emplace_back ((size_t) o, 0.0f);
    }
    // Sesgo de salida inicial: la proporcion de inicios (la red empieza diciendo "casi nunca")
    for (int c = 0; c < numFam; ++c)
        net.B.back()[(size_t) c] = (float) std::log (juce::jmax (1.0e-4, pos[(size_t) c] / frames.size()) / (1.0 - pos[(size_t) c] / frames.size()));

    std::vector<std::vector<float>> mW, vW, mB, vB;
    for (int l = 0; l < net.layers(); ++l)
    {
        mW.emplace_back (net.W[(size_t) l].size(), 0.0f); vW.emplace_back (net.W[(size_t) l].size(), 0.0f);
        mB.emplace_back (net.B[(size_t) l].size(), 0.0f); vB.emplace_back (net.B[(size_t) l].size(), 0.0f);
    }
    std::vector<Work> work;
    for (int t = 0; t < threads; ++t) work.emplace_back (net);

    auto validate = [&] (const Net& n, const std::array<float, numFam>& th, Score& synth, Score& real)
    {
        const auto model = toModel (n, mean, scale);
        std::vector<std::vector<float>> actS (valSynth.size()), actG (valGmd.size());
        std::atomic<int> next { 0 };
        const int total = (int) (valSynth.size() + valGmd.size());
        std::vector<std::thread> pool;
        for (int t = 0; t < threads; ++t)
            pool.emplace_back ([&]
            {
                for (int i = next++; i < total; i = next++)
                    if (i < (int) valSynth.size()) actS[(size_t) i] = OnsetNet::activations (model, valSynth[(size_t) i].features);
                    else actG[(size_t) (i - (int) valSynth.size())] = OnsetNet::activations (model, valGmd[(size_t) (i - (int) valSynth.size())].features);
            });
        for (auto& p : pool) p.join();
        for (size_t i = 0; i < valSynth.size(); ++i) score (synth, valSynth[i], actS[i], th);
        for (size_t i = 0; i < valGmd.size(); ++i) score (real, valGmd[i], actG[i], th);
        return std::make_pair (std::move (actS), std::move (actG));
    };

    const int batch = 512;
    const float beta1 = 0.9f, beta2 = 0.999f, eps = 1.0e-8f, l2 = 1.0e-5f;
    float lr = 1.5e-3f, bestVal = -1.0f;
    int step = 0, sinceBest = 0;
    Net best = net;
    std::array<float, numFam> half;
    half.fill (0.5f);
    juce::String log;
    for (int epoch = 1; epoch <= epochs; ++epoch)
    {
        const int n = juce::jmin (framesPerEpoch, (int) frames.size());
        std::vector<int> order ((size_t) n);
        for (auto& o : order) o = rng.nextInt ((int) frames.size());
        double epochLoss = 0.0;
        for (int b0 = 0; b0 < n; b0 += batch)
        {
            const int b1 = juce::jmin (n, b0 + batch);
            std::vector<std::thread> pool;
            for (int t = 0; t < threads; ++t)
                pool.emplace_back ([&, t]
                {
                    auto& w = work[(size_t) t];
                    w.clear();
                    float target[numFam], weight[numFam];
                    for (int k = b0 + t; k < b1; k += threads)
                    {
                        const auto& [ri, fr] = frames[(size_t) order[(size_t) k]];
                        const auto& rec = train[(size_t) ri];
                        OnsetNet::makeInput (rec.features, fr, w.x.data());
                        for (int i = 0; i < numIn; ++i)
                            w.x[(size_t) i] = juce::jlimit (-8.0f, 8.0f, (w.x[(size_t) i] - mean[(size_t) i]) * scale[(size_t) i]);
                        for (int c = 0; c < numFam; ++c)
                        {
                            const int v = rec.target[(size_t) fr * numFam + (size_t) c];
                            target[c] = v == 2 ? 1.0f : v == 1 ? 0.5f : 0.0f;
                            weight[c] = v == 2 ? posWeight[(size_t) c] : 1.0f;
                        }
                        forward (net, w.x.data(), w.acts);
                        backward (net, w, target, weight);
                    }
                });
            for (auto& p : pool) p.join();

            ++step;
            const float count = (float) (b1 - b0);
            const float c1 = 1.0f - std::pow (beta1, (float) step), c2 = 1.0f - std::pow (beta2, (float) step);
            for (int l = 0; l < net.layers(); ++l)
            {
                auto update = [&] (std::vector<float>& p, std::vector<float>& m, std::vector<float>& v, bool isW)
                {
                    for (size_t i = 0; i < p.size(); ++i)
                    {
                        float g = 0.0f;
                        for (int t = 0; t < threads; ++t) g += isW ? work[(size_t) t].gW[(size_t) l][i] : work[(size_t) t].gB[(size_t) l][i];
                        g = g / count + (isW ? l2 * p[i] : 0.0f);
                        m[i] = beta1 * m[i] + (1.0f - beta1) * g;
                        v[i] = beta2 * v[i] + (1.0f - beta2) * g * g;
                        p[i] -= lr * (m[i] / c1) / (std::sqrt (v[i] / c2) + eps);
                    }
                };
                update (net.W[(size_t) l], mW[(size_t) l], vW[(size_t) l], true);
                update (net.B[(size_t) l], mB[(size_t) l], vB[(size_t) l], false);
            }
            for (const auto& w : work) epochLoss += w.loss;
        }

        Score s, g;
        validate (net, half, s, g);
        float val = useGmd ? 0.5f * (s.main() + g.main()) : s.main();
        val -= inventedPenalty (s, g);
        const auto line = "Epoca " + juce::String (epoch) + "  perdida " + juce::String (epochLoss / n, 4) + "  validacion " + juce::String (100.0f * val, 2)
                        + " | sinteticos: " + scoreLine (s) + (useGmd ? "| GMD: " + scoreLine (g) : juce::String()) + " (" + elapsed() + ")";
        std::cout << line << std::endl;
        log << line << "\n";
        if (val > bestVal) { bestVal = val; best = net; sinceBest = 0; }
        else if (++sinceBest % 3 == 0)
        {
            lr *= 0.4f;
            std::cout << "  ritmo de aprendizaje " << lr << std::endl;
            if (sinceBest >= 9) { std::cout << "Parada temprana\n"; break; }
        }
    }

    // --- Umbrales por familia (en validacion) ------------------------------------------
    std::array<float, numFam> th = half;
    {
        Score s0, g0;
        auto [actS, actG] = validate (best, half, s0, g0);
        for (int c = 0; c < numFam; ++c)
        {
            // El del hat, con un limite de hats inventados en kicks y cajas solos (si ninguno lo
            // cumple, el que menos inventa).
            float bestF = -1.0f, leastInvented = 1.0e9f;
            bool feasible = false;
            for (float t = 0.15f; t <= 0.951f; t += 0.05f)
            {
                auto trial = th;
                trial[(size_t) c] = t;
                Score s, g;
                for (size_t i = 0; i < valSynth.size(); ++i) score (s, valSynth[i], actS[i], trial);
                for (size_t i = 0; i < valGmd.size(); ++i) score (g, valGmd[i], actG[i], trial);
                const float f = useGmd ? 0.5f * (s.f1 (c) + g.f1 (c)) : s.f1 (c);
                if (c != OnsetNet::Hat)
                {
                    if (f > bestF) { bestF = f; th[(size_t) c] = t; }
                    continue;
                }
                const auto [k, sn] = inventedRates (s, g);
                const bool ok = k <= maxHatOnKick && sn <= maxHatOnSnare;
                if (ok && (! feasible || f > bestF)) { feasible = true; bestF = f; th[(size_t) c] = t; }
                if (! feasible && k + sn < leastInvented) { leastInvented = k + sn; th[(size_t) c] = t; }
            }
        }
    }
    Score s, g;
    validate (best, th, s, g);
    juce::String summary;
    summary << "Detector de golpes por instrumento: red " ;
    for (size_t i = 0; i < best.sizes.size(); ++i) summary << (i ? "-" : "") << best.sizes[i];
    summary << "; " << (int) train.size() << " grabaciones de entrenamiento (" << loops << " loops sinteticos" << (useGmd && gmdTrain ? " + GMD entrenamiento" : "") << ")\n";
    summary << "Umbrales:";
    for (int c = 0; c < numFam; ++c) summary << " " << famNames[c] << " " << juce::String (th[(size_t) c], 2);
    summary << "\nValidacion sinteticos (maquinas de validacion): " << scoreLine (s) << "\n";
    if (useGmd) summary << "Validacion GMD (particion validation): " << scoreLine (g) << "\n";
    std::cout << summary << std::endl;

    auto model = toModel (best, mean, scale);
    model.thresholds = th;
    writeInc (out, model, summary);
    if (report != juce::File())
        report.replaceWithText ("## Entrenamiento del detector\n\n```\n" + log + "```\n\n" + summary + "\n");
    std::cout << "Escrito " << out.getFullPathName() << " (" << elapsed() << ")\n";
    return 0;
}
