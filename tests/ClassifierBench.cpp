// Banco de prueba del clasificador: muchas variantes sinteticas de cada sonido,
// aisladas y dentro de loops de varios generos. Imprime la precision por tipo
// y las confusiones mas frecuentes.  Uso: BeatShufflerBench [--strict]

#include <juce_audio_basics/juce_audio_basics.h>
#include "dsp/DrumAnalyzer.h"
#include "dsp/HitClassifier.h"
#include "gen/Styles.h"
#include <iostream>
#include <map>
#include <set>
#include "DrumSynth.h"

using namespace bs;
using namespace drumsynth;

namespace
{
    // --- Estadisticas -------------------------------------------------------------
    struct Stats
    {
        std::map<int, int> total, correct;
        std::map<std::pair<int, int>, int> confusions;

        void add (DrumClass truth, DrumClass got)
        {
            ++total[(int) truth];
            if (truth == got) ++correct[(int) truth];
            else              ++confusions[{ (int) truth, (int) got }];
        }

        float accuracy (DrumClass c) const
        {
            const auto t = total.find ((int) c);
            if (t == total.end() || t->second == 0) return -1.0f;
            const auto k = correct.find ((int) c);
            return (float) (k == correct.end() ? 0 : k->second) / (float) t->second;
        }

        /** Acierto solo entre los golpes que se detectaron. */
        float accuracyDetected (DrumClass c) const
        {
            const auto t = total.find ((int) c);
            if (t == total.end()) return -1.0f;
            int missed = 0;
            const auto m = confusions.find ({ (int) c, numDrumClasses });
            if (m != confusions.end()) missed = m->second;
            const auto k = correct.find ((int) c);
            return (float) (k == correct.end() ? 0 : k->second) / (float) juce::jmax (1, t->second - missed);
        }

        float detectionRate() const
        {
            int t = 0, missed = 0;
            for (auto& [c, n] : total) t += n;
            for (auto& [k, n] : confusions) if (k.second == numDrumClasses) missed += n;
            return t > 0 ? 1.0f - (float) missed / (float) t : 0.0f;
        }

        float overall() const
        {
            int t = 0, k = 0;
            for (auto& [c, n] : total) t += n;
            for (auto& [c, n] : correct) k += n;
            return t > 0 ? (float) k / (float) t : 0.0f;
        }
    };

    void print (const char* title, const Stats& s)
    {
        std::cout << "\n" << title << "  (total " << juce::String (s.overall() * 100.0f, 1) << "%)\n";
        for (int c = 0; c < numDrumClasses; ++c)
        {
            const float a = s.accuracy ((DrumClass) c);
            if (a < 0.0f) continue;
            std::cout << "  " << juce::String (getClassName ((DrumClass) c)).paddedRight (' ', 11)
                      << juce::String (juce::roundToInt (a * 100.0f)).paddedLeft (' ', 4) << "%   ";
            // confusiones mas frecuentes de este tipo
            std::vector<std::pair<int, int>> errs;
            for (auto& [k, n] : s.confusions) if (k.first == c) errs.push_back ({ n, k.second });
            std::sort (errs.rbegin(), errs.rend());
            for (size_t i = 0; i < errs.size() && i < 3; ++i)
                std::cout << (errs[i].second >= numDrumClasses ? juce::String ("no detectado") : getClassName ((DrumClass) errs[i].second))
                          << " x" << errs[i].first << "  ";
            std::cout << "\n";
        }
    }

    const DrumClass benchClasses[] = { DrumClass::Kick, DrumClass::Snare, DrumClass::Clap, DrumClass::Rim, DrumClass::Tom,
                                       DrumClass::ClosedHat, DrumClass::OpenHat, DrumClass::Ride, DrumClass::Crash,
                                       DrumClass::Cowbell, DrumClass::Conga, DrumClass::Bongo, DrumClass::Shaker };

    /** Prioridad cuando dos golpes suenan a la vez: el que se espera como etiqueta. */
    int dominance (DrumClass c)
    {
        switch (c)
        {
            case DrumClass::Kick:  return 10;
            case DrumClass::Snare: return 9;
            case DrumClass::Clap:  return 8;
            case DrumClass::Tom:   return 7;
            case DrumClass::Conga: case DrumClass::Bongo: return 6;
            case DrumClass::Rim: case DrumClass::Cowbell:  return 5;
            case DrumClass::Crash: return 4;
            case DrumClass::OpenHat: return 3;
            case DrumClass::Ride:  return 2;
            default:               return 1;
        }
    }

    struct Placement { double q; DrumClass cls; };

    /** Patrones de 1 compas (4/4) de varios generos. */
    std::vector<Placement> genreBar (int genre, int bar, Rng& r)
    {
        std::vector<Placement> p;
        auto add = [&] (double q, DrumClass c) { p.push_back ({ q, c }); };

        switch (genre)
        {
            case 0: // pop / rock
                add (0, DrumClass::Kick); add (2, DrumClass::Kick); add (2.5, DrumClass::Kick);
                add (1, DrumClass::Snare); add (3, DrumClass::Snare);
                for (double q = 0.5; q < 4; q += 1.0) add (q, DrumClass::ClosedHat);
                if (bar == 1) { add (3.5, DrumClass::Tom); add (3.75, DrumClass::Tom); }
                if (bar == 0 && r.coin (0.5)) add (0, DrumClass::Crash);
                break;
            case 1: // house
                for (double q = 0; q < 4; q += 1.0) add (q, DrumClass::Kick);
                add (1, DrumClass::Clap); add (3, DrumClass::Clap);
                for (double q = 0.5; q < 4; q += 1.0) add (q, DrumClass::OpenHat);
                for (double q = 0.75; q < 4; q += 1.0) add (q, DrumClass::Shaker);
                add (1.75, DrumClass::Conga); add (3.25, DrumClass::Bongo);
                break;
            case 2: // latino
                add (0, DrumClass::Kick); add (2, DrumClass::Kick);
                add (1, DrumClass::Rim); add (3, DrumClass::Rim);
                for (double q = 0.5; q < 4; q += 1.0) add (q, DrumClass::Conga);
                add (1.75, DrumClass::Bongo); add (3.75, DrumClass::Bongo);
                for (double q = 0.25; q < 4; q += 1.0) add (q, DrumClass::Cowbell);
                break;
            default: // hip hop / funk (caja en el 2, palmas en el 4)
                add (0, DrumClass::Kick); add (1.75, DrumClass::Kick); add (2.5, DrumClass::Kick);
                add (1, DrumClass::Snare); add (3, DrumClass::Clap);
                for (double q = 0; q < 4; q += 0.5) if (std::fmod (q, 1.0) > 0.25) add (q, DrumClass::ClosedHat);
                add (0, DrumClass::Ride); add (2, DrumClass::Ride);
                break;
        }

        return p;
    }
}

int main (int argc, char** argv)
{
    const bool strict = argc > 1 && juce::String (argv[1]) == "--strict";
    const bool verbose = argc > 1 && juce::String (argv[1]) == "--misses";
    const bool showErrors = argc > 1 && juce::String (argv[1]) == "--errors";
    bool abruptEnds = false;
    for (int i = 1; i < argc; ++i)
        abruptEnds = abruptEnds || juce::String (argv[i]) == "--cortes";
    Rng rng (2026);

    // --- 1. Golpes aislados -----------------------------------------------------
    Stats isolated;
    HitClassifier classifier (sr);

    for (auto cls : benchClasses)
    {
        for (int v = 0; v < 40; ++v)
        {
            const auto s = synth (cls, rng);
            std::vector<float> buf ((size_t) (0.05 * sr), 0.0f);
            buf.insert (buf.end(), s.begin(), s.end());
            const auto start = (juce::int64) (0.05 * sr - 0.001 * sr);
            const auto f = classifier.extract (buf, start, (juce::int64) buf.size() - start, start);
            isolated.add (cls, classifier.classify (f).cls);
        }
    }

    print ("Golpes aislados (40 variantes por tipo)", isolated);

    if (argc > 1 && juce::String (argv[1]) == "--features")
    {
        std::cout << "\nRasgos medios (min-max) por tipo, golpes aislados:\n";
        Rng fr (7);
        for (auto cls : benchClasses)
        {
            std::map<juce::String, std::pair<float, float>> range;
            std::map<juce::String, double> sum;
            const int n = 30;
            for (int v = 0; v < n; ++v)
            {
                const auto s = synth (cls, fr);
                std::vector<float> buf ((size_t) (0.05 * sr), 0.0f);
                buf.insert (buf.end(), s.begin(), s.end());
                const auto start = (juce::int64) (0.05 * sr - 0.001 * sr);
                const auto f = classifier.extract (buf, start, (juce::int64) buf.size() - start, start);
                const std::pair<const char*, float> vals[] = {
                    { "low+sub", f.sub + f.low }, { "lowMid", f.lowMid }, { "mid", f.mid }, { "hi", f.high + f.air },
                    { "lowPk", f.lowPeakHz }, { "latePk", f.latePeakHz }, { "drop", f.pitchDrop }, { "ton", f.tonality },
                    { "hiTon", f.hiTonality }, { "wire", f.wireNoise }, { "dec", f.decaySec * 1000.0f }, { "att", f.attackSec * 1000.0f },
                    { "flat", f.flatness }, { "2nd", f.secondPeakRatio }, { "burst", (float) f.bursts } };
                for (auto& [k, x] : vals)
                {
                    auto it = range.find (k);
                    if (it == range.end()) range[k] = { x, x };
                    else it->second = { juce::jmin (it->second.first, x), juce::jmax (it->second.second, x) };
                    sum[k] += x;
                }
            }
            std::cout << "  " << juce::String (getClassName (cls)).paddedRight (' ', 11);
            for (auto k : { "low+sub", "lowMid", "mid", "hi", "lowPk", "latePk", "drop", "ton", "hiTon", "wire", "dec", "att", "flat", "2nd", "burst" })
                std::cout << k << " " << juce::String (sum[k] / n, 2) << " (" << juce::String (range[k].first, 1) << ".." << juce::String (range[k].second, 1) << ")  ";
            std::cout << "\n";
        }
    }

    // --- 2. Dentro de loops (analisis completo) -----------------------------------
    Stats looped;
    int loopsDone = 0, roleTotal = 0, roleCorrect = 0, falsePositives = 0;

    for (int genre = 0; genre < 4; ++genre)
    {
        for (int n = 0; n < 12; ++n, ++loopsDone)
        {
            const double bpm = rng.uni (88, 132);
            const double spq = sr * 60.0 / bpm;
            const int bars = 2;

            // Un sonido por instrumento en cada loop (como un sample real que se repite),
            // con un fundido al final (--cortes: sin el, como hasta la ronda 2).
            std::map<int, Sound> kit;
            for (auto c : benchClasses)
                kit[(int) c] = abruptEnds ? synth (c, rng) : withFadeOut (synth (c, rng));

            std::vector<float> mono ((size_t) (bars * 4 * spq), 0.0f);
            std::vector<Placement> all;

            for (int b = 0; b < bars; ++b)
                for (auto pl : genreBar (genre, b, rng))
                {
                    pl.q += b * 4.0;
                    all.push_back (pl);
                    const auto start = (size_t) std::llround (pl.q * spq);
                    const auto& s = kit[(int) pl.cls];
                    const float gain = (float) rng.uni (0.7, 1.0);
                    for (size_t i = 0; i < s.size() && start + i < mono.size(); ++i)
                        mono[start + i] += gain * s[i];
                }

            Recording rec;
            rec.audio = std::make_shared<juce::AudioBuffer<float>> (1, (int) mono.size());
            rec.audio->copyFrom (0, 0, mono.data(), (int) mono.size());
            rec.sampleRate = sr;
            rec.bpm = bpm;
            rec.bars = bars;

            const auto slices = DrumAnalyzer::analyze (rec, 0.5f);

            // Verdad por posicion: el instrumento dominante de los que empiezan ahi.
            // Si suenan varios a la vez (kick + palmas), cualquiera de ellos vale.
            std::map<juce::int64, DrumClass> truth;
            std::map<juce::int64, std::set<int>> layers;
            for (const auto& pl : all)
            {
                const auto pos = (juce::int64) std::llround (pl.q * spq);
                layers[pos].insert ((int) pl.cls);
                auto it = truth.find (pos);
                if (it == truth.end() || dominance (pl.cls) > dominance (it->second))
                    truth[pos] = pl.cls;
            }

            // Golpes detectados que no corresponden a nada (falsos positivos)
            for (const auto& s : slices)
            {
                bool matched = false;
                for (const auto& [pos, c] : truth)
                    matched = matched || std::abs (s.start - pos) < (juce::int64) (0.015 * sr);
                falsePositives += matched ? 0 : 1;
                if (verbose && ! matched)
                {
                    juce::int64 nearest = 0;
                    for (const auto& [pos, c] : truth)
                        if (nearest == 0 || std::abs (s.start - pos) < std::abs (s.start - nearest)) nearest = pos;
                    // Los sonidos sintetizados acaban en seco: el corte es un clic.
                    double cut = 1.0e9;
                    for (const auto& pl : all)
                    {
                        const double end = std::llround (pl.q * spq) + (double) kit[(int) pl.cls].size();
                        if (std::abs (s.start - end) < std::abs (cut)) cut = s.start - end;
                    }
                    std::cout << "  falso: " << getClassName (s.cls) << " genero " << genre << " q " << juce::String (s.start / spq, 2)
                              << "  (" << juce::String ((s.start - nearest) / sr * 1000.0, 1) << " ms de " << getClassName (truth[nearest])
                              << "; final de un sonido a " << juce::String (cut / sr * 1000.0, 1) << " ms)\n";
                }
            }

            for (const auto& [pos, dominant] : truth)
            {
                const auto& layer = layers[pos];
                auto cls = dominant;
                const Slice* best = nullptr;
                for (const auto& s : slices)
                    if (best == nullptr || std::abs (s.start - pos) < std::abs (best->start - pos))
                        best = &s;

                if (best != nullptr && std::abs (best->start - pos) < (juce::int64) (0.015 * sr))
                {
                    if (layer.count ((int) best->cls) != 0)
                        cls = best->cls;   // capa: acierto con cualquiera de sus sonidos

                    looped.add (cls, best->cls);

                    ++roleTotal;
                    for (int c : layer)
                        if (getRole ((DrumClass) c) == getRole (best->cls)) { ++roleCorrect; break; }

                    if (showErrors && best->cls != cls)
                    {
                        HitClassifier hc (sr);
                        const auto idx = (size_t) std::distance (slices.data(), best);
                        const auto prevStart = idx > 0 ? slices[idx - 1].start : 0;
                        const auto f = hc.extract (mono, best->start, best->length, best->start - prevStart);
                        std::cout << "  " << juce::String (getClassName (cls)).paddedRight (' ', 10) << "-> " << juce::String (getClassName (best->cls)).paddedRight (' ', 10)
                                  << " g" << genre << " q" << juce::String (pos / spq, 2)
                                  << "  body " << juce::String (f.low + f.lowMid, 2) << " sub " << juce::String (f.sub, 2) << " hi " << juce::String (f.high + f.air, 2)
                                  << " wire " << juce::String (f.wireNoise, 0) << " lowPk " << juce::String (f.lowPeakHz, 0)
                                  << " hiTon " << juce::String (f.hiTonality, 0) << " dec " << juce::String (f.decaySec * 1000, 0)
                                  << " att " << juce::String (f.attackSec * 1000, 0) << " ton " << juce::String (f.tonality, 0)
                                  << " drop " << juce::String (f.pitchDrop, 2) << "\n";
                    }
                }
                else
                {
                    looped.add (cls, DrumClass::Count);   // no detectado
                    if (verbose)
                        std::cout << "  no detectado: " << getClassName (cls) << " genero " << genre << " q " << juce::String (pos / spq, 2)
                                  << "  (golpe mas cercano a " << juce::String (best != nullptr ? (best->start - pos) / sr * 1000.0 : -1.0, 1) << " ms)\n";
                }
            }
        }
    }

    print ("Dentro de loops (48 loops: pop/rock, house, latino, hip hop)", looped);
    std::cout << "  Por papel ritmico (shaker = hat cerrado, ride = crash...): "
              << juce::String (100.0 * roleCorrect / juce::jmax (1, roleTotal), 1) << "% de los golpes detectados\n"
              << "  Golpes falsos (detectados donde no habia nada): " << falsePositives << "\n";

    // Objetivos: los sonidos principales casi perfectos, el resto lo mejor posible.
    const DrumClass core[] = { DrumClass::Kick, DrumClass::Snare, DrumClass::Clap, DrumClass::ClosedHat, DrumClass::OpenHat };
    bool ok = true;
    std::cout << "\n  Clasificacion de los sonidos principales (entre los golpes detectados):\n   ";
    for (auto c : core)
    {
        const float a = looped.accuracyDetected (c);
        std::cout << " " << getClassName (c) << " " << juce::roundToInt (a * 100.0f) << "%";
        ok = ok && a >= 0.95f;
    }
    std::cout << "\n  Golpes detectados: " << juce::String (looped.detectionRate() * 100.0f, 1) << "%\n";
    ok = ok && looped.overall() >= 0.85f && looped.detectionRate() >= 0.95f;

    std::cout << "\nObjetivo (principales >= 95%, total >= 85%, deteccion >= 95%): " << (ok ? "CUMPLIDO" : "NO CUMPLIDO") << std::endl;
    return strict && ! ok ? 1 : 0;
}
