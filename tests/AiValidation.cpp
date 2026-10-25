// Validacion de extremo a extremo de la IA de reconocimiento: loops hechos SOLO
// con samples de maquinas (y golpes acusticos) que la red no vio al entrenar,
// pasados por el analizador completo del plugin (deteccion, red, grupos,
// ritmo, referencias y descarte de golpes falsos).
//
// Mide golpes encontrados, golpes falsos, acierto por familia y el efecto del
// umbral de "no es un golpe". Compara con el clasificador de reglas antiguo.
//
// Uso: BeatShufflerValidate <catalog.csv> [carpeta 29kSamplesDrumsDataset] [loops=200] [--md salida.md]

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/DrumAnalyzer.h"
#include "dsp/ReferenceLibrary.h"
#include "gen/Styles.h"
#include <iostream>
#include <map>
#include <set>

using namespace bs;

namespace
{
    constexpr double rate = 48000.0;
    using Labels = juce::uint32;

    struct Sound
    {
        std::vector<float> audio;
        Labels labels = 0;
        bool acoustic = false;
    };

    bool isTest (const juce::String& key)
    {
        // Misma particion que tools/TrainClassifier.cpp (semilla 1)
        const auto h = (juce::uint32) (key + juce::String (1)).hashCode64();
        return (int) (h % 100u) >= 90;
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

    std::vector<float> load (juce::AudioFormatManager& fm, const juce::File& f)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
        if (reader == nullptr || reader->lengthInSamples <= 0)
            return {};
        const int n = (int) juce::jmin (reader->lengthInSamples, (juce::int64) (1.5 * reader->sampleRate));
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
        if (peak < 1.0e-4f)
            return {};
        size_t first = 0;
        while (first < m.size() && std::abs (m[first]) < 0.03f * peak) ++first;
        m.erase (m.begin(), m.begin() + (std::ptrdiff_t) (first > 48 ? first - 48 : 0));
        for (auto& v : m) v *= 0.8f / peak;
        return m;
    }

    struct Loop
    {
        Recording rec;
        std::vector<std::pair<juce::int64, Labels>> truth;   // inicio de cada golpe (agrupados) y lo que suena
    };

    Loop makeLoop (const std::vector<const Sound*>& kit, juce::Random& r)
    {
        Loop loop;
        const double bpm = 80.0 + 90.0 * r.nextDouble();
        const double spq = rate * 60.0 / bpm;
        const int bars = 2;
        const auto len = (size_t) (bars * 4 * spq);
        std::vector<float> mix (len, 0.0f);
        std::map<juce::int64, Labels> hits;

        for (const auto* s : kit)
        {
            const bool isKick = s->labels & (1u << (int) DrumClass::Kick);
            const bool isBack = s->labels & ((1u << (int) DrumClass::Snare) | (1u << (int) DrumClass::Clap) | (1u << (int) DrumClass::Rim) | (1u << (int) DrumClass::Snap));
            const bool isHat = s->labels & ((1u << (int) DrumClass::ClosedHat) | (1u << (int) DrumClass::Shaker) | (1u << (int) DrumClass::Tambourine));
            const float gain = 0.5f + 0.5f * r.nextFloat();

            for (int st = 0; st < bars * 16; ++st)
            {
                const int s16 = st % 16;
                double p = 0.07;
                if (isKick) p = s16 % 4 == 0 ? 0.85 : s16 % 2 == 0 ? 0.2 : 0.05;
                else if (isBack) p = (s16 == 4 || s16 == 12) ? 0.9 : 0.04;
                else if (isHat) p = s16 % 2 == 0 ? 0.85 : 0.3;
                if (r.nextDouble() >= p)
                    continue;

                const auto at = (juce::int64) std::llround (st * spq / 4.0 + (r.nextDouble() - 0.5) * 0.004 * rate);
                const auto pos = juce::jmax ((juce::int64) 0, at);
                const float g = gain * (0.75f + 0.25f * r.nextFloat());
                for (size_t i = 0; i < s->audio.size() && (size_t) pos + i < len; ++i)
                    mix[(size_t) pos + i] += g * s->audio[i];

                // Golpes casi a la vez (< 12 ms) cuentan como uno con varias capas
                bool merged = false;
                for (auto& [p0, l] : hits)
                    if (std::abs (p0 - pos) < (juce::int64) (0.012 * rate)) { l |= s->labels; merged = true; break; }
                if (! merged)
                    hits[pos] = s->labels;
            }
        }

        float peak = 0.0f;
        for (auto v : mix) peak = juce::jmax (peak, std::abs (v));
        for (auto& v : mix) v = v * 0.9f / juce::jmax (1.0e-6f, peak) + 2.0e-4f * (r.nextFloat() * 2.0f - 1.0f);

        loop.rec.audio = std::make_shared<juce::AudioBuffer<float>> (1, (int) len);
        loop.rec.audio->copyFrom (0, 0, mix.data(), (int) len);
        loop.rec.sampleRate = rate;
        loop.rec.bpm = bpm;
        loop.rec.bars = bars;
        for (auto& h : hits)
            loop.truth.push_back (h);
        return loop;
    }

    struct Stats
    {
        int truthHits = 0, found = 0, slices = 0, falseSlices = 0, matched = 0, correct = 0, roleCorrect = 0;
        std::array<int, numDrumClasses> famTotal {}, famOk {};
        std::map<std::pair<int, int>, int> confusions;

        void add (const Loop& loop, const std::vector<Slice>& sl)
        {
            const auto tol = (juce::int64) (0.015 * rate), farTol = (juce::int64) (0.025 * rate);
            for (const auto& s : sl)
            {
                if (s.isLayer() && s.start == sl.front().start && &s != &sl.front()) continue;
                ++slices;
                bool any = false;
                for (const auto& [p, l] : loop.truth)
                    any = any || std::abs (s.start - p) < farTol;
                falseSlices += any ? 0 : 1;
            }

            for (const auto& [p, l] : loop.truth)
            {
                ++truthHits;
                const Slice* best = nullptr;
                for (const auto& s : sl)
                    if (std::abs (s.start - p) < tol && (best == nullptr || std::abs (s.start - p) < std::abs (best->start - p)))
                        best = &s;
                if (best == nullptr)
                    continue;
                ++found;
                ++matched;

                // Familia de referencia: la mas especifica de las que suenan
                int ref = -1;
                for (int c = 0; c < numDrumClasses; ++c)
                    if (l & (1u << c)) { ref = c; if (c != (int) DrumClass::Kick && c != (int) DrumClass::ClosedHat) break; }

                bool ok = false, role = false;
                for (const auto& s : sl)
                    if (s.start == best->start)
                    {
                        ok = ok || ((l >> (int) s.cls) & 1u);
                        for (int c = 0; c < numDrumClasses; ++c)
                            if ((l >> c) & 1u)
                                role = role || getRole ((DrumClass) c) == getRole (s.cls);
                    }
                correct += ok ? 1 : 0;
                roleCorrect += role ? 1 : 0;
                ++famTotal[(size_t) ref];
                famOk[(size_t) ref] += ok ? 1 : 0;
                if (! ok && (l & (l - 1)) == 0)
                    ++confusions[{ ref, (int) best->cls }];
            }
        }

        juce::String line() const
        {
            return "encontrados " + juce::String (100.0 * found / juce::jmax (1, truthHits), 1) + " %  |  falsos "
                 + juce::String (100.0 * falseSlices / juce::jmax (1, slices), 1) + " % de los trozos  |  familia "
                 + juce::String (100.0 * correct / juce::jmax (1, matched), 1) + " %  |  papel ritmico "
                 + juce::String (100.0 * roleCorrect / juce::jmax (1, matched), 1) + " %";
        }
    };
}

int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::cout << "Uso: BeatShufflerValidate <catalog.csv> [29kSamplesDrumsDataset] [loops] [--md salida.md]\n";
        return 1;
    }

    const juce::File catalog (argv[1]);
    juce::File zenodo, mdOut;
    int numLoops = 200;
    for (int i = 2; i < argc; ++i)
    {
        const juce::String a (argv[i]);
        if (a == "--md" && i + 1 < argc) mdOut = juce::File (argv[++i]);
        else if (a.containsOnly ("0123456789")) numLoops = a.getIntValue();
        else zenodo = juce::File (a);
    }

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    // Sonidos de prueba: maquinas que la red no vio (y golpes acusticos de prueba)
    std::vector<Sound> machines, acoustic;
    {
        juce::StringArray lines;
        catalog.readLines (lines);
        for (int i = 1; i < lines.size(); ++i)
        {
            const auto p = juce::StringArray::fromTokens (lines[i], ";", "");
            if (p.size() < 7 || ! isTest (p[5]))
                continue;
            const auto fam = familyFromKey (p[1]);
            if (fam == DrumClass::Count)
                continue;
            Sound s;
            s.audio = load (fm, juce::File (p[0]));
            s.labels = 1u << (int) fam;
            if (! s.audio.empty())
                machines.push_back (std::move (s));
        }
    }

    if (zenodo.isDirectory())
    {
        const std::map<juce::String, DrumClass> codes = { { "kd", DrumClass::Kick }, { "sd", DrumClass::Snare }, { "hh", DrumClass::ClosedHat },
                                                          { "cy", DrumClass::Ride }, { "cr", DrumClass::Crash }, { "ft", DrumClass::Tom },
                                                          { "mt", DrumClass::Tom }, { "ht", DrumClass::Tom } };
        for (const auto& [code, cls] : codes)
        {
            int n = 0;
            for (const auto& f : zenodo.getChildFile (code).findChildFiles (juce::File::findFiles, false, "*.wav"))
            {
                if (! isTest (f.getFileName()) || ++n > 60) continue;
                Sound s;
                s.audio = load (fm, f);
                s.labels = 1u << (int) cls;
                s.acoustic = true;
                if (! s.audio.empty())
                    acoustic.push_back (std::move (s));
            }
        }
    }

    std::cout << "Sonidos de prueba: " << machines.size() << " de cajas de ritmos (maquinas no vistas), " << acoustic.size() << " acusticos\n";

    // Loops
    juce::Random r (2026);
    std::vector<Loop> loops;
    for (int l = 0; l < numLoops; ++l)
    {
        const auto& pool = (! acoustic.empty() && l % 4 == 3) ? acoustic : machines;
        if (pool.size() < 4) continue;
        std::vector<const Sound*> kit;
        // Siempre un kick y una caja/palmas si hay (como un ritmo real), y el resto al azar
        for (auto want : { DrumClass::Kick, DrumClass::Snare })
            for (int tries = 0; tries < 200; ++tries)
            {
                const auto& s = pool[(size_t) r.nextInt ((int) pool.size())];
                if (s.labels & (1u << (int) want)) { kit.push_back (&s); break; }
            }
        const int extra = 2 + r.nextInt (4);
        for (int k = 0; k < extra; ++k)
            kit.push_back (&pool[(size_t) r.nextInt ((int) pool.size())]);
        loops.push_back (makeLoop (kit, r));
    }

    juce::String md;
    md << "| Configuracion | Golpes encontrados | Trozos falsos | Familia correcta | Papel ritmico correcto |\n|---|---|---|---|---|\n";

    auto run = [&] (const juce::String& name, bool neural, float threshold, float sensitivity = 0.5f) -> Stats
    {
        Stats st;
        for (const auto& loop : loops)
        {
            AnalysisOptions o;
            o.sensitivity = sensitivity;
            o.neural = neural;
            o.notHitThreshold = threshold;
            o.boostDetection = false;
            st.add (loop, DrumAnalyzer::analyze (loop.rec, o).slices);
        }
        std::cout << "  " << name.paddedRight (' ', 38) << st.line() << std::endl;
        md << "| " << name << " | " << juce::String (100.0 * st.found / juce::jmax (1, st.truthHits), 1) << " % | "
           << juce::String (100.0 * st.falseSlices / juce::jmax (1, st.slices), 1) << " % | "
           << juce::String (100.0 * st.correct / juce::jmax (1, st.matched), 1) << " % | "
           << juce::String (100.0 * st.roleCorrect / juce::jmax (1, st.matched), 1) << " % |\n";
        return st;
    };

    std::cout << loops.size() << " loops de 2 compases (" << (ReferenceLibrary::get().isLoaded() ? "con" : "sin") << " biblioteca de referencias)\n";
    run ("Reglas (version anterior)", false, 2.0f);
    const auto baseline = run ("Red, sin descartar golpes falsos", true, 2.0f);

    // El umbral que mas golpes falsos quita sin perder mas de un 0,5 % de los reales.
    float bestT = 2.0f;
    double bestFalse = (double) baseline.falseSlices / juce::jmax (1, baseline.slices);
    for (float t : { 0.5f, 0.7f, 0.8f, 0.9f, 0.95f })
    {
        const auto st = run ("Red, descarte con umbral " + juce::String (t, 2), true, t);
        const double falseRate = (double) st.falseSlices / juce::jmax (1, st.slices);
        if (st.found >= baseline.found * 0.995 && falseRate < bestFalse)
        {
            bestFalse = falseRate;
            bestT = t;
        }
    }
    // Detector mas sensible + descarte de la IA: puede encontrar mas golpes con menos falsos.
    for (float s : { 0.6f, 0.7f })
        for (float t : { 2.0f, 0.5f, 0.7f, bestT })
            run ("Sensibilidad " + juce::String (s, 1) + ", umbral " + (t > 1.0f ? juce::String ("-") : juce::String (t, 2)), true, t, s);

    // Configuracion por defecto del plugin (perilla en el centro: detector 0,7, descarte 0,7)
    Stats st;
    for (const auto& loop : loops)
        st.add (loop, DrumAnalyzer::analyze (loop.rec, AnalysisOptions {}).slices);
    std::cout << "  " << juce::String ("PLUGIN (por defecto)").paddedRight (' ', 38) << st.line() << std::endl;
    md << "| **Plugin (por defecto: perilla en el centro, detector 0,7, descarte 0,7)** | " << juce::String (100.0 * st.found / juce::jmax (1, st.truthHits), 1) << " % | "
       << juce::String (100.0 * st.falseSlices / juce::jmax (1, st.slices), 1) << " % | " << juce::String (100.0 * st.correct / juce::jmax (1, st.matched), 1) << " % | "
       << juce::String (100.0 * st.roleCorrect / juce::jmax (1, st.matched), 1) << " % |\n";
    bestT = 0.7f;
    md << "\nAcierto por familia (umbral " << juce::String (bestT, 2) << "):\n\n| Familia | Golpes | Acierto | Confusion mas frecuente |\n|---|---|---|---|\n";
    for (int c = 0; c < numDrumClasses; ++c)
    {
        if (st.famTotal[(size_t) c] == 0) continue;
        int worst = -1, worstN = 0;
        for (const auto& [k, n] : st.confusions)
            if (k.first == c && n > worstN) { worst = k.second; worstN = n; }
        const auto acc = 100.0 * st.famOk[(size_t) c] / st.famTotal[(size_t) c];
        std::cout << "    " << juce::String (getClassName ((DrumClass) c)).paddedRight (' ', 12) << juce::String (acc, 0).paddedLeft (' ', 4)
                  << " %  (" << st.famTotal[(size_t) c] << ")" << (worst >= 0 ? "  -> " + getClassName ((DrumClass) worst) + " x" + juce::String (worstN) : juce::String()) << "\n";
        md << "| " << getClassName ((DrumClass) c) << " | " << st.famTotal[(size_t) c] << " | " << juce::String (acc, 0) << " % | "
           << (worst >= 0 ? getClassName ((DrumClass) worst) + " (" + juce::String (worstN) + ")" : juce::String ("-")) << " |\n";
    }

    std::cout << "UMBRAL_ELEGIDO " << bestT << std::endl;
    if (mdOut != juce::File())
        mdOut.replaceWithText (md);
    return 0;
}
