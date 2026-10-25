// Auditoria medible del plugin (linea base y despues de cada cambio).
//
//   deteccion  Loops hechos con samples de maquinas que la red NO vio al entrenar
//              (y golpes acusticos de prueba), en escenarios concretos: kick + hat
//              a la vez, notas fantasma, colas de reverb, golpes densos, percusion
//              latina real y stems de un solo instrumento. Pasan por el analizador
//              completo. Mide precision / recall / F1 por familia, golpes falsos,
//              instrumentos inventados (familias que no estan en el loop) y el error
//              del inicio de cada recorte frente al ataque real.
//   recorte    Renderiza el patron original con el reproductor del plugin y lo
//              compara con la entrada golpe a golpe: perdida de ataque (3 ms y
//              20 ms tras el ataque) y fidelidad total.
//   generador  Para cada genero, tiradas del dado con varias semillas e
//              intensidades: diversidad ritmica real (no cambios de sample),
//              casi-duplicados, tiradas que solo cambian el sample, variedad de
//              fills y de compases dentro de la frase.
//
// Uso: BeatShufflerAudit <catalog.csv> <29kSamplesDrumsDataset> [--secciones deteccion,recorte,generador]
//                        [--loops 40] [--md salida.md] [--etiqueta texto]

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/DrumAnalyzer.h"
#include "gen/PatternGenerator.h"
#include "gen/GrooveLibrary.h"
#include "export/Exporter.h"
#include "model/Pattern.h"
#include <iostream>
#include <map>
#include <set>

using namespace bs;

namespace
{
    constexpr double rate = 48000.0;
    using Labels = juce::uint32;
    Labels bit (DrumClass c) { return 1u << (int) c; }
    juce::String num (double v, int d = 1) { return juce::String (v, d); }

    //==============================================================================
    // Sonidos de prueba

    struct Sound
    {
        std::vector<float> audio;
        DrumClass family = DrumClass::Count;
        int attack = 0;          // muestra donde empieza el ataque (primer valor > 3 % del pico)
        juce::String name;
    };

    bool isTest (const juce::String& key)
    {
        const auto h = (juce::uint32) (key + juce::String (1)).hashCode64();   // misma particion que el entrenador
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

    bool load (juce::AudioFormatManager& fm, const juce::File& f, Sound& s)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
        if (reader == nullptr || reader->lengthInSamples <= 0)
            return false;
        const int n = (int) juce::jmin (reader->lengthInSamples, (juce::int64) (2.0 * reader->sampleRate));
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
            return false;
        size_t first = 0;
        while (first < m.size() && std::abs (m[first]) < 0.03f * peak) ++first;
        const size_t keep = 96;   // 2 ms de lo que hay antes del ataque
        m.erase (m.begin(), m.begin() + (std::ptrdiff_t) (first > keep ? first - keep : 0));
        for (auto& v : m) v *= 0.8f / peak;
        s.audio = std::move (m);
        s.attack = (int) juce::jmin (first, keep);
        return true;
    }

    //==============================================================================
    // Loops con verdad anotada

    struct Event
    {
        juce::int64 attack;      // muestra del ataque real
        Labels families = 0;
        bool ghost = false;
    };

    struct Loop
    {
        Recording rec;
        std::vector<Event> truth;
        Labels present = 0;      // familias que suenan en el loop
        juce::String scenario;
    };

    struct Placement { double step; const Sound* sound; float gainDb; bool ghost; };

    Loop render (const std::vector<Placement>& placements, double bpm, int bars, const juce::String& scenario, juce::Random& r,
                 float reverbWet = 0.0f)
    {
        Loop loop;
        loop.scenario = scenario;
        const double spq = rate * 60.0 / bpm;
        const auto len = (size_t) (bars * 4 * spq);
        std::vector<float> mix (len, 0.0f);
        std::map<juce::int64, Event> events;

        for (const auto& p : placements)
        {
            const auto at = (juce::int64) std::llround (p.step * spq / 4.0 + (r.nextDouble() - 0.5) * 0.003 * rate);
            const auto pos = juce::jmax ((juce::int64) 0, at - p.sound->attack);
            const float g = juce::Decibels::decibelsToGain (p.gainDb);
            for (size_t i = 0; i < p.sound->audio.size() && (size_t) pos + i < len; ++i)
                mix[(size_t) pos + i] += g * p.sound->audio[i];

            const auto attack = pos + p.sound->attack;
            loop.present |= bit (p.sound->family);
            bool merged = false;
            for (auto& [a, e] : events)
                if (std::abs (a - attack) < (juce::int64) (0.012 * rate))
                {
                    e.families |= bit (p.sound->family);
                    e.ghost = e.ghost && p.ghost;
                    merged = true;
                    break;
                }
            if (! merged)
                events[attack] = { attack, bit (p.sound->family), p.ghost };
        }

        if (reverbWet > 0.0f)
        {
            // Sala grande (Freeverb de JUCE): colas largas que se solapan con los golpes siguientes.
            juce::Reverb rev;
            juce::Reverb::Parameters rp;
            rp.roomSize = 0.78f + 0.16f * r.nextFloat();
            rp.damping = 0.35f;
            rp.wetLevel = reverbWet;
            rp.dryLevel = 1.0f;
            rp.width = 0.0f;
            rev.setSampleRate (rate);
            rev.setParameters (rp);
            rev.processMono (mix.data(), (int) len);
        }

        float peak = 0.0f;
        for (auto v : mix) peak = juce::jmax (peak, std::abs (v));
        for (auto& v : mix) v = v * 0.9f / juce::jmax (1.0e-6f, peak) + 1.5e-4f * (r.nextFloat() * 2.0f - 1.0f);

        loop.rec.audio = std::make_shared<juce::AudioBuffer<float>> (1, (int) len);
        loop.rec.audio->copyFrom (0, 0, mix.data(), (int) len);
        loop.rec.sampleRate = rate;
        loop.rec.bpm = bpm;
        loop.rec.bars = bars;
        for (auto& [a, e] : events)
            loop.truth.push_back (e);
        return loop;
    }

    struct Library
    {
        std::map<int, std::vector<Sound>> byFamily;   // familia -> sonidos de prueba
        const Sound* pick (DrumClass c, juce::Random& r) const
        {
            const auto it = byFamily.find ((int) c);
            if (it == byFamily.end() || it->second.empty()) return nullptr;
            return &it->second[(size_t) r.nextInt ((int) it->second.size())];
        }
        bool has (DrumClass c) const { return byFamily.count ((int) c) != 0 && ! byFamily.at ((int) c).empty(); }
    };

    /** Escenarios de deteccion. */
    std::vector<Loop> makeScenario (const juce::String& name, const Library& lib, const Library& acoustic, int count, juce::Random& r)
    {
        std::vector<Loop> loops;
        for (int n = 0; n < count; ++n)
        {
            const auto& L = (n % 3 == 2 && acoustic.has (DrumClass::Kick)) ? acoustic : lib;
            std::vector<Placement> pl;
            double bpm = 90.0 + 40.0 * r.nextDouble();
            const int bars = 2;
            auto kick = L.pick (DrumClass::Kick, r), snare = L.pick (DrumClass::Snare, r), hat = L.pick (DrumClass::ClosedHat, r);
            if (kick == nullptr || snare == nullptr || hat == nullptr) continue;

            if (name == "kick+hat")
            {
                // Hat en cada corchea, kick en cada negra: coinciden en casi todos los tiempos
                // (en un 30 % de los kicks no hay hat, para medir los hats inventados).
                for (int st = 0; st < bars * 16; ++st)
                {
                    const bool kickHere = st % 4 == 0;
                    if (kickHere) pl.push_back ({ (double) st, kick, 0.0f, false });
                    if (st % 2 == 0 && ! (kickHere && r.nextDouble() < 0.3))
                        pl.push_back ({ (double) st, hat, (float) (-8.0 + 6.0 * r.nextDouble()), false });
                    if (st % 16 == 4 || st % 16 == 12) pl.push_back ({ (double) st, snare, -1.0f, false });
                }
            }
            else if (name == "fantasmas")
            {
                for (int st = 0; st < bars * 16; ++st)
                {
                    const int s16 = st % 16;
                    if (s16 == 0 || s16 == 10) pl.push_back ({ (double) st, kick, 0.0f, false });
                    if (s16 == 4 || s16 == 12) pl.push_back ({ (double) st, snare, 0.0f, false });
                    if (s16 % 2 == 0) pl.push_back ({ (double) st, hat, -12.0f, false });
                    if ((s16 == 3 || s16 == 7 || s16 == 9 || s16 == 15) && r.nextDouble() < 0.7)
                        pl.push_back ({ (double) st, snare, (float) (-28.0 + 8.0 * r.nextDouble()), true });
                }
            }
            else if (name == "denso")
            {
                bpm = 150.0 + 25.0 * r.nextDouble();
                auto tom = L.pick (DrumClass::Tom, r);
                for (int st = 0; st < bars * 16; ++st)
                {
                    const int s16 = st % 16;
                    pl.push_back ({ (double) st, hat, s16 % 2 == 0 ? -6.0f : -12.0f, false });
                    if (s16 == 0 || s16 == 7 || s16 == 10) pl.push_back ({ (double) st, kick, 0.0f, false });
                    if (s16 == 4 || s16 == 12) pl.push_back ({ (double) st, snare, 0.0f, false });
                    if (st >= 24 && st % 1 == 0 && tom != nullptr && st >= 28) pl.push_back ({ (double) st, tom, -2.0f, false });
                    else if (st >= 24 && st < 28) pl.push_back ({ (double) st, snare, -4.0f, false });
                }
            }
            else if (name == "percusion")
            {
                // Bateria + percusion latina real (timbal, conga, bongo, cencerro, agogo, pandereta)
                std::vector<const Sound*> perc;
                for (auto c : { DrumClass::Timbale, DrumClass::Conga, DrumClass::Bongo, DrumClass::Cowbell, DrumClass::Agogo, DrumClass::Tambourine })
                    if (auto s = L.pick (c, r)) perc.push_back (s);
                if (perc.empty()) continue;
                for (int st = 0; st < bars * 16; ++st)
                {
                    const int s16 = st % 16;
                    if (s16 == 0 || s16 == 8) pl.push_back ({ (double) st, kick, 0.0f, false });
                    if (s16 == 4 || s16 == 12) pl.push_back ({ (double) st, snare, -2.0f, false });
                    if (s16 % 4 == 2) pl.push_back ({ (double) st, hat, -10.0f, false });
                    if (s16 == 3 || s16 == 6 || s16 == 11 || s16 == 14)
                        pl.push_back ({ (double) st, perc[(size_t) r.nextInt ((int) perc.size())], -4.0f, false });
                }
            }
            else if (name.startsWith ("stem"))
            {
                // Pista de un solo instrumento
                const auto fam = name == "stem-hat" ? DrumClass::ClosedHat : name == "stem-caja" ? DrumClass::Snare
                               : name == "stem-kick" ? DrumClass::Kick : DrumClass::Tom;
                auto s = L.pick (fam, r);
                if (s == nullptr) continue;
                for (int st = 0; st < bars * 16; ++st)
                {
                    const int s16 = st % 16;
                    if (fam == DrumClass::ClosedHat) pl.push_back ({ (double) st, s, s16 % 4 == 0 ? 0.0f : s16 % 2 == 0 ? -6.0f : -12.0f, false });
                    else if (fam == DrumClass::Snare && (s16 == 4 || s16 == 12)) pl.push_back ({ (double) st, s, 0.0f, false });
                    else if (fam == DrumClass::Snare && (s16 == 7 || s16 == 9 || s16 == 15) && r.nextDouble() < 0.6) pl.push_back ({ (double) st, s, -24.0f, true });
                    else if (fam == DrumClass::Kick && (s16 == 0 || s16 == 6 || s16 == 10)) pl.push_back ({ (double) st, s, 0.0f, false });
                    else if (fam == DrumClass::Tom && (s16 == 0 || s16 == 3 || s16 == 6 || s16 == 12 || s16 == 14)) pl.push_back ({ (double) st, s, -2.0f, false });
                }
            }
            else   // "mezcla" y "reverb": bateria completa con 3-6 sonidos al azar
            {
                std::vector<const Sound*> kit { kick, snare, hat };
                for (auto c : { DrumClass::OpenHat, DrumClass::Clap, DrumClass::Tom, DrumClass::Ride, DrumClass::Crash, DrumClass::Rim, DrumClass::Shaker })
                    if (r.nextDouble() < 0.35)
                        if (auto s = L.pick (c, r)) kit.push_back (s);
                for (const auto* s : kit)
                {
                    for (int st = 0; st < bars * 16; ++st)
                    {
                        const int s16 = st % 16;
                        double p = 0.08;
                        if (s->family == DrumClass::Kick) p = s16 % 4 == 0 ? 0.85 : s16 % 2 == 0 ? 0.2 : 0.05;
                        else if (s->family == DrumClass::Snare || s->family == DrumClass::Clap) p = (s16 == 4 || s16 == 12) ? 0.9 : 0.03;
                        else if (s->family == DrumClass::ClosedHat || s->family == DrumClass::Shaker) p = s16 % 2 == 0 ? 0.85 : 0.25;
                        else if (s->family == DrumClass::Crash) p = st == 0 ? 0.9 : 0.0;
                        if (r.nextDouble() < p)
                            pl.push_back ({ (double) st, s, (float) (-6.0 * r.nextDouble()), false });
                    }
                }
            }

            loops.push_back (render (pl, bpm, bars, name, r, name == "reverb" ? 0.35f : 0.0f));
        }
        return loops;
    }

    //==============================================================================
    // Metricas de deteccion

    // Muestras del inicio al ataque (las versiones anteriores no lo guardaban: 0).
    template <typename S> auto attackOf (const S& s, int) -> decltype ((int) s.attack) { return (int) s.attack; }
    template <typename S> int attackOf (const S&, long) { return 0; }

    /** Duracion del fundido de entrada de un recorte (como PatternOps::buildSnapshot). */
    int fadeInOf (const Slice& s)
    {
        const int full = (int) std::lround (0.001 * rate), a = attackOf (s, 0);
        return a > 0 ? juce::jlimit (juce::jmax (1, full / 10), full, a - full) : full;
    }

    struct DetStats
    {
        int events = 0, found = 0, slices = 0, falseSlices = 0, ghosts = 0, ghostFound = 0, ghostAsSnare = 0;
        int kickHatEvents = 0, kickHatHat = 0, kickHatKick = 0, kickOnly = 0, kickOnlyHat = 0;
        std::array<int, numDrumClasses> tp {}, fp {}, fn {}, invented {};
        std::vector<double> timing;      // posicion del golpe (lo que cae en la cuadricula) - ataque real (ms)
        int lateStarts = 0;              // golpes cuyo ataque real cae dentro del fundido de entrada

        void add (const Loop& loop, const std::vector<Slice>& sl)
        {
            const auto win = (juce::int64) (0.015 * rate), far = (juce::int64) (0.025 * rate);
            std::set<juce::int64> starts;              // posicion de cada golpe (inicio + ataque)
            std::map<juce::int64, const Slice*> byPos;
            for (const auto& s : sl) { starts.insert (s.start + attackOf (s, 0)); byPos[s.start + attackOf (s, 0)] = &s; }
            slices += (int) starts.size();

            std::set<juce::int64> matchedStarts;
            for (const auto& e : loop.truth)
            {
                ++events;
                juce::int64 best = -1;
                for (auto st : starts)
                    if (std::abs (st - e.attack) < win && (best < 0 || std::abs (st - e.attack) < std::abs (best - e.attack)))
                        best = st;

                Labels pred = 0;
                if (best >= 0)
                {
                    ++found;
                    matchedStarts.insert (best);
                    for (const auto& s : sl)
                        if (s.start + attackOf (s, 0) == best)
                            pred |= bit (s.cls);
                    timing.push_back ((double) (best - e.attack) / rate * 1000.0);
                    const auto* s = byPos[best];
                    static int shown = 0;
                    if (juce::SystemStats::getEnvironmentVariable ("BS_AUDIT_DEBUG", {}).isNotEmpty() && timing.back() > 3.0 && shown < 25)
                    {
                        ++shown;
                        juce::int64 prev = -1;
                        for (const auto& o : sl) if (o.start < s->start) prev = juce::jmax (prev, o.start);
                        juce::String fams;
                        for (int c = 0; c < numDrumClasses; ++c) if ((e.families >> c) & 1u) fams << getClassName ((DrumClass) c) << "+";
                        std::cout << "    tarde " << num (timing.back(), 2) << " ms  " << loop.scenario << "  real " << fams << "  -> " << getClassName (s->cls)
                                  << "  ataque " << attackOf (*s, 0) << "  desde el anterior " << num ((double) (s->start - prev) / rate * 1000.0, 1) << " ms"
                                  << (e.ghost ? "  fantasma" : "") << "\n";
                    }
                    lateStarts += s->start + fadeInOf (*s) > e.attack ? 1 : 0;
                }

                for (int c = 0; c < numDrumClasses; ++c)
                {
                    const bool t = (e.families >> c) & 1u, p = (pred >> c) & 1u;
                    tp[(size_t) c] += t && p;
                    fn[(size_t) c] += t && ! p;
                    fp[(size_t) c] += p && ! t;
                    const bool inv = p && ! t && ! ((loop.present >> c) & 1u);
                    invented[(size_t) c] += inv;
                    static int shownInv = 0;
                    if (inv && juce::SystemStats::getEnvironmentVariable ("BS_AUDIT_INVENTED", {}).isNotEmpty() && shownInv < 40)
                    {
                        ++shownInv;
                        juce::String fams;
                        for (int q = 0; q < numDrumClasses; ++q) if ((e.families >> q) & 1u) fams << getClassName ((DrumClass) q) << "+";
                        for (const auto& s : sl)
                            if (s.start + attackOf (s, 0) == best && (int) s.cls == c)
                                std::cout << "    inventa " << getClassName ((DrumClass) c) << " en " << loop.scenario << "  real " << fams
                                          << (s.isLayer() ? "  (capa)" : "") << "  conf " << num (s.confidence, 2)
                                          << "  dura " << num ((double) s.length / rate * 1000.0, 0) << " ms  grupo " << s.group << "\n";
                    }
                }

                if (e.ghost)
                {
                    ++ghosts;
                    ghostFound += best >= 0;
                    ghostAsSnare += (pred & bit (DrumClass::Snare)) != 0;
                }

                if (e.families == (bit (DrumClass::Kick) | bit (DrumClass::ClosedHat)))
                {
                    ++kickHatEvents;
                    kickHatHat += (pred & bit (DrumClass::ClosedHat)) != 0;
                    kickHatKick += (pred & bit (DrumClass::Kick)) != 0;
                }
                if (e.families == bit (DrumClass::Kick) && best >= 0)
                {
                    ++kickOnly;
                    kickOnlyHat += (pred & (bit (DrumClass::ClosedHat) | bit (DrumClass::OpenHat) | bit (DrumClass::Shaker))) != 0;
                }
            }

            for (auto st : starts)
            {
                if (matchedStarts.count (st)) continue;
                bool near = false;
                for (const auto& e : loop.truth) near = near || std::abs (st - e.attack) < far;
                if (near) continue;
                ++falseSlices;
                for (const auto& s : sl)
                    if (s.start + attackOf (s, 0) == st)
                    {
                        ++fp[(size_t) s.cls];
                        invented[(size_t) s.cls] += ! ((loop.present >> (int) s.cls) & 1u);
                    }
            }
        }

        static double pct (int a, int b) { return b > 0 ? 100.0 * a / b : 0.0; }

        double f1 (int c) const
        {
            const double p = tp[(size_t) c] + fp[(size_t) c] > 0 ? (double) tp[(size_t) c] / (tp[(size_t) c] + fp[(size_t) c]) : 0.0;
            const double r = tp[(size_t) c] + fn[(size_t) c] > 0 ? (double) tp[(size_t) c] / (tp[(size_t) c] + fn[(size_t) c]) : 0.0;
            return p + r > 0 ? 2 * p * r / (p + r) : 0.0;
        }

        double microF1() const
        {
            int T = 0, P = 0, N = 0;
            for (int c = 0; c < numDrumClasses; ++c) { T += tp[(size_t) c]; P += fp[(size_t) c]; N += fn[(size_t) c]; }
            const double p = T + P > 0 ? (double) T / (T + P) : 0, r = T + N > 0 ? (double) T / (T + N) : 0;
            return p + r > 0 ? 2 * p * r / (p + r) : 0;
        }

        int totalInvented() const { int n = 0; for (auto v : invented) n += v; return n; }

        double timingQuantile (double q) const
        {
            if (timing.empty()) return 0.0;
            auto t = timing;
            std::sort (t.begin(), t.end());
            return t[(size_t) juce::jlimit (0, (int) t.size() - 1, (int) (q * (t.size() - 1)))];
        }
    };

    //==============================================================================
    // Metricas del generador

    /** Ritmo de un patron: (papel, semicorchea, nivel) dentro de la zona. Sin el sample. */
    std::set<std::tuple<int, int, int>> rhythm (const Session& s, const Pattern& p)
    {
        std::set<std::tuple<int, int, int>> r;
        for (const auto& h : p.hits)
        {
            if (! juce::isPositiveAndBelow (h.sliceIndex, (int) s.slices.size())) continue;
            const auto& sl = s.slices[(size_t) h.sliceIndex];
            const int step = (int) std::lround (h.ppq * 4.0 * 3.0);   // rejilla de semicorchea y tresillo
            const float level = h.gain * (float) sl.velocity / 127.0f;
            const int lvl = level < 0.45f ? 0 : level < 0.85f ? 1 : 2;
            r.insert ({ (int) getRole (sl.cls), step, lvl });
        }
        return r;
    }

    std::set<std::pair<int, int>> onsetsOnly (const std::set<std::tuple<int, int, int>>& r)
    {
        std::set<std::pair<int, int>> o;
        for (const auto& [role, step, lvl] : r) o.insert ({ role, step });
        return o;
    }

    template <typename Set>
    double jaccardDistance (const Set& a, const Set& b)
    {
        int inter = 0;
        for (const auto& x : a) inter += (int) b.count (x);
        const int uni = (int) a.size() + (int) b.size() - inter;
        return uni > 0 ? 1.0 - (double) inter / uni : 0.0;
    }

    std::set<std::tuple<int, double, float>> fullSignature (const Pattern& p)
    {
        std::set<std::tuple<int, double, float>> s;
        for (const auto& h : p.hits) s.insert ({ h.sliceIndex, std::round (h.ppq * 1000.0) / 1000.0, std::round (h.gain * 100.0f) / 100.0f });
        return s;
    }

    /** Sesion de prueba: 4 compases con una bateria completa (3 samples por sonido
        principal) y un groove grabado con variaciones, como un loop real. */
    Session generatorSession()
    {
        Session ss;
        ss.recording.audio = std::make_shared<juce::AudioBuffer<float>> (1, 44100 * 8);
        ss.recording.audio->clear();
        ss.recording.sampleRate = 44100.0;
        ss.recording.bpm = 120.0;
        ss.recording.bars = 4;

        for (int c = 0; c < numDrumClasses; ++c)
        {
            const int copies = c <= (int) DrumClass::Crash ? 3 : 2;
            for (int k = 0; k < copies; ++k)
            {
                Slice s;
                s.start = (juce::int64) ((c * 3 + k) * 4000);
                s.length = 3000;
                s.cls = (DrumClass) c;
                s.velocity = 60 + 25 * k;
                s.pitchHz = 80.0f + 60.0f * (float) k + 5.0f * (float) c;
                s.group = c;
                ss.slices.push_back (s);
            }
        }

        auto sliceOf = [&] (DrumClass c, int k) { int i = 0; for (int x = 0; x < (int) c; ++x) i += x <= (int) DrumClass::Crash ? 3 : 2; return i + k; };
        auto put = [&] (int slice, double q, float g = 1.0f) { PatternHit h; h.id = ss.pattern.nextId++; h.sliceIndex = slice; h.ppq = q; h.gain = g; ss.pattern.hits.push_back (h); };
        for (int bar = 0; bar < 4; ++bar)
        {
            const double b = bar * 4.0;
            put (sliceOf (DrumClass::Kick, 2), b);
            put (sliceOf (DrumClass::Kick, 2), b + 2.5);
            if (bar % 2 == 1) put (sliceOf (DrumClass::Kick, 1), b + 3.25);
            put (sliceOf (DrumClass::Snare, 2), b + 1.0);
            put (sliceOf (DrumClass::Snare, 2), b + 3.0);
            put (sliceOf (DrumClass::Snare, 0), b + 1.75, 0.6f);
            for (int e = 0; e < 8; ++e) put (sliceOf (DrumClass::ClosedHat, e % 2 == 0 ? 2 : 1), b + e * 0.5);
            if (bar == 3) put (sliceOf (DrumClass::OpenHat, 1), b + 3.5);
        }
        return ss;
    }

    struct GenStats
    {
        double meanChange = 0, meanPairDist = 0, nearDupPairs = 0, sampleOnly = 0, identical = 0, chainStuck = 0;
        int distinct = 0, rolls = 0, fillDistinct = 0, fillSnareOnly = 0, fills = 0;
        double barVariety = 0;
    };

    // Tirada como la hace el plugin: sin repetirse respecto a las recientes (si la
    // version lo tiene; las anteriores solo tenian generate).
    bool useDistinct = true;
    bool stemMode = true;      // los escenarios stem-* se analizan en modo STEM
    template <typename G> auto rollWith (const Session& s, const Pattern& b, const GeneratorSettings& set, juce::uint32 seed,
                                         const std::vector<Pattern>& recent, int)
        -> decltype (G::generateDistinct (s, b, set, 0, 0, seed, recent))
    {
        return useDistinct ? G::generateDistinct (s, b, set, 0, 0, seed, recent) : G::generate (s, b, set, 0, 0, seed);
    }
    template <typename G> Pattern rollWith (const Session& s, const Pattern& b, const GeneratorSettings& set, juce::uint32 seed,
                                            const std::vector<Pattern>&, long)
    {
        return G::generate (s, b, set, 0, 0, seed);
    }
    Pattern roll (const Session& s, const Pattern& b, const GeneratorSettings& set, juce::uint32 seed, std::vector<Pattern>& recent)
    {
        auto p = rollWith<PatternGenerator> (s, b, set, seed, recent, 0);
        recent.push_back (p);
        if (recent.size() > 6) recent.erase (recent.begin());
        return p;
    }

    GenStats evaluateGenerator (const Session& s, StyleId style, float intensity, int rolls)
    {
        std::vector<Pattern> recent;
        GenStats g;
        GeneratorSettings set;
        set.style = style;
        set.mode = GenMode::Variation;
        set.intensity = intensity;

        const auto baseR = rhythm (s, s.pattern);
        std::vector<std::set<std::tuple<int, int, int>>> results;
        for (int k = 0; k < rolls; ++k)
        {
            const auto p = roll (s, s.pattern, set, (juce::uint32) (1000 + k), recent);
            const auto r = rhythm (s, p);
            g.meanChange += jaccardDistance (onsetsOnly (r), onsetsOnly (baseR));
            if (r == baseR)
            {
                g.identical += 1;
                if (fullSignature (p) != fullSignature (s.pattern)) g.sampleOnly += 1;
            }
            results.push_back (r);

            // Variedad de compases dentro de la frase (cuantos compases distintos de 4)
            std::set<std::set<std::pair<int, int>>> bars;
            for (int b = 0; b < 4; ++b)
            {
                std::set<std::pair<int, int>> bar;
                for (const auto& [role, step, lvl] : r)
                    if (step >= b * 48 && step < (b + 1) * 48) bar.insert ({ role, step - b * 48 });
                bars.insert (bar);
            }
            g.barVariety += (double) bars.size();
        }

        std::set<std::set<std::pair<int, int>>> uniq;   // ritmos distintos: solo donde suena cada papel
        for (const auto& x : results) uniq.insert (onsetsOnly (x));
        g.distinct = (int) uniq.size();
        int pairs = 0;
        for (size_t a = 0; a < results.size(); ++a)
            for (size_t b = a + 1; b < results.size(); ++b)
            {
                const double d = jaccardDistance (onsetsOnly (results[a]), onsetsOnly (results[b]));
                g.meanPairDist += d;
                g.nearDupPairs += d < 0.05 ? 1 : 0;
                ++pairs;
            }
        g.meanPairDist /= juce::jmax (1, pairs);
        g.nearDupPairs /= juce::jmax (1, pairs);
        g.meanChange /= rolls;
        g.identical /= rolls;
        g.sampleOnly /= rolls;
        g.barVariety /= rolls;
        g.rolls = rolls;

        // Cadena: el dado pulsado una y otra vez sobre su propio resultado
        auto cur = s.pattern;
        int stuck = 0;
        recent.clear();
        for (int k = 0; k < rolls; ++k)
        {
            const auto next = roll (s, cur, set, (juce::uint32) (5000 + k), recent);
            stuck += onsetsOnly (rhythm (s, next)) == onsetsOnly (rhythm (s, cur)) ? 1 : 0;
            cur = next;
        }
        g.chainStuck = (double) stuck / rolls;

        // Fills de 1 compas
        set.mode = GenMode::Fill;
        set.fillLength = FillLength::OneBar;
        std::set<std::set<std::pair<int, int>>> fillRhythms;
        recent.clear();
        for (int k = 0; k < rolls; ++k)
        {
            const auto p = roll (s, s.pattern, set, (juce::uint32) (9000 + k), recent);
            std::set<std::pair<int, int>> f;
            bool onlySnare = true;
            int fillHits = 0;
            for (const auto& h : p.hits)
                if (h.ppq >= 12.0 - 1.0e-6)
                {
                    const auto& sl = s.slices[(size_t) h.sliceIndex];
                    f.insert ({ (int) getRole (sl.cls), (int) std::lround ((h.ppq - 12.0) * 12.0) });
                    if (getRole (sl.cls) != Role::Back) onlySnare = false;
                    ++fillHits;
                }
            fillRhythms.insert (f);
            g.fillSnareOnly += onlySnare && fillHits > 0 ? 1 : 0;
            ++g.fills;
        }
        g.fillDistinct = (int) fillRhythms.size();
        return g;
    }

}

//==============================================================================
int main (int argc, char** argv)
{
    if (argc < 3)
    {
        std::cout << "Uso: BeatShufflerAudit <catalog.csv> <29kSamplesDrumsDataset> [--secciones deteccion,recorte,generador] [--loops N] [--md salida.md] [--etiqueta texto]\n";
        return 1;
    }

    const juce::File catalog (argv[1]), zenodo (argv[2]);
    juce::StringArray sections { "deteccion", "recorte", "generador" };
    int loopsPerScenario = 40;
    juce::File mdOut;
    juce::String tag = "auditoria";
    AnalysisOptions opts;
    opts.separation = SeparationMode::Fast;   // la opcion por defecto del plugin
    for (int i = 3; i + 1 < argc; i += 2)
    {
        const juce::String k (argv[i]), v (argv[i + 1]);
        if (k == "--secciones") sections = juce::StringArray::fromTokens (v, ",", "");
        else if (k == "--loops") loopsPerScenario = v.getIntValue();
        else if (k == "--md") mdOut = juce::File (v);
        else if (k == "--etiqueta") tag = v;
        else if (k == "--crudo") useDistinct = v != "1";
        else if (k == "--stem") stemMode = v == "1";
        else if (k == "--descartar") opts.notHitThreshold = (float) v.getDoubleValue();
#ifndef BS_AUDIT_LEGACY   // opciones que la version anterior no tenia
        else if (k == "--presencia") opts.layerPresence = (float) v.getDoubleValue();
        else if (k == "--parecido") opts.layerMatch = (float) v.getDoubleValue();
        else if (k == "--fantasma") { opts.ghostDistance = (float) v.getDoubleValue(); opts.ghostNotes = opts.ghostDistance > 0.0f; }
#endif
        else if (k == "--separacion") opts.separation = v == "off" ? SeparationMode::Off : v == "hq" ? SeparationMode::HQ : SeparationMode::Fast;
    }

    juce::String md;
    md << "## " << tag << " (separacion " << getSeparationName (opts.separation) << ")\n\n";
    juce::Random r (2026);

    // --- Sonidos de prueba ---------------------------------------------------------
    Library lib, acoustic;
    if (sections.contains ("deteccion") || sections.contains ("recorte"))
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        juce::StringArray lines;
        catalog.readLines (lines);
        for (int i = 1; i < lines.size(); ++i)
        {
            const auto p = juce::StringArray::fromTokens (lines[i], ";", "");
            if (p.size() < 7 || ! isTest (p[5])) continue;
            const auto fam = familyFromKey (p[1]);
            if (fam == DrumClass::Count) continue;
            Sound s;
            s.family = fam;
            s.name = p[5] + " / " + juce::File (p[0]).getFileNameWithoutExtension();
            if (load (fm, juce::File (p[0]), s))
                lib.byFamily[(int) fam].push_back (std::move (s));
        }
        const std::map<juce::String, DrumClass> codes = { { "kd", DrumClass::Kick }, { "sd", DrumClass::Snare }, { "hh", DrumClass::ClosedHat },
                                                          { "cy", DrumClass::Ride }, { "cr", DrumClass::Crash }, { "ft", DrumClass::Tom },
                                                          { "mt", DrumClass::Tom }, { "ht", DrumClass::Tom } };
        for (const auto& [code, cls] : codes)
        {
            int n = 0;
            for (const auto& f : zenodo.getChildFile (code).findChildFiles (juce::File::findFiles, false, "*.wav"))
            {
                if (! isTest (f.getFileName()) || ++n > 50) continue;
                Sound s;
                s.family = cls;
                if (load (fm, f, s)) acoustic.byFamily[(int) cls].push_back (std::move (s));
            }
        }
        int total = 0;
        for (auto& [f, v] : lib.byFamily) total += (int) v.size();
        std::cout << "Sonidos de prueba (maquinas no vistas): " << total << ", acusticos: " << acoustic.byFamily.size() << " familias\n";
    }

    // --- Deteccion -----------------------------------------------------------------------
    if (sections.contains ("deteccion"))
    {
        md << "### Deteccion por escenario\n\n| Escenario | Golpes encontrados | Trozos falsos | F1 (micro) | Instrumentos inventados | Error de posicion, ms: mediana (p5 a p95) | Ataque dentro del fundido |\n|---|---|---|---|---|---|---|\n";
        DetStats all;
        std::map<juce::String, DetStats> byScenario;
        for (auto sc : { "mezcla", "kick+hat", "fantasmas", "reverb", "denso", "percusion", "stem-hat", "stem-caja", "stem-kick", "stem-tom" })
        {
            const auto loops = makeScenario (sc, lib, acoustic, juce::String (sc).startsWith ("stem") ? loopsPerScenario / 2 : loopsPerScenario, r);
            DetStats st;
            auto scenarioOpts = opts;
#ifndef BS_AUDIT_LEGACY
            if (stemMode && juce::String (sc).startsWith ("stem"))
                scenarioOpts.separation = SeparationMode::Stem;   // el usuario elige STEM para una pista de un instrumento
#endif
            for (const auto& loop : loops)
            {
                if (juce::SystemStats::getEnvironmentVariable ("BS_LAYER_DEBUG", {}).isNotEmpty())
                {
                    std::cout << "LOOP " << loop.scenario << std::endl;
                    for (const auto& e : loop.truth)
                    {
                        juce::String fams;
                        for (int c = 0; c < numDrumClasses; ++c) if ((e.families >> c) & 1u) fams << getClassName ((DrumClass) c) << "+";
                        std::cout << "TRUTH @" << e.attack << " " << fams << std::endl;
                    }
                }
                const auto res = DrumAnalyzer::analyze (loop.rec, scenarioOpts);
                st.add (loop, res.slices);
                all.add (loop, res.slices);
            }
            byScenario[sc] = st;
            const auto line = juce::String (sc).paddedRight (' ', 11) + " encontrados " + num (DetStats::pct (st.found, st.events)) + " %  falsos "
                            + num (DetStats::pct (st.falseSlices, st.slices)) + " %  F1 " + num (st.microF1() * 100.0) + "  inventados "
                            + juce::String (st.totalInvented()) + "  posicion " + num (st.timingQuantile (0.5), 2) + " (" + num (st.timingQuantile (0.05), 2) + " a " + num (st.timingQuantile (0.95), 2) + ")"
                            + " ms  ataque en fundido " + num (DetStats::pct (st.lateStarts, (int) st.timing.size())) + " %";
            std::vector<std::pair<int, int>> inv;
            for (int c = 0; c < numDrumClasses; ++c) if (st.invented[(size_t) c] > 0) inv.push_back ({ st.invented[(size_t) c], c });
            std::sort (inv.rbegin(), inv.rend());
            juce::String invText;
            for (size_t k = 0; k < juce::jmin ((size_t) 3, inv.size()); ++k) invText << " " << getClassName ((DrumClass) inv[k].second) << " " << inv[k].first;
            std::cout << "  " << line << (invText.isNotEmpty() ? "  [inventa:" + invText + "]" : juce::String()) << std::endl;
            md << "| " << sc << " | " << num (DetStats::pct (st.found, st.events)) << " % | " << num (DetStats::pct (st.falseSlices, st.slices)) << " % | "
               << num (st.microF1() * 100.0) << " | " << st.totalInvented() << " | " << num (st.timingQuantile (0.5), 2) << " (" << num (st.timingQuantile (0.05), 2) << " a "
               << num (st.timingQuantile (0.95), 2) << ") | " << num (DetStats::pct (st.lateStarts, (int) st.timing.size())) << " % |\n";
        }

        const auto& kh = byScenario["kick+hat"];
        const auto& gh = byScenario["fantasmas"];
        md << "\nKick + hat a la vez: hat reconocido en " << num (DetStats::pct (kh.kickHatHat, kh.kickHatEvents)) << " % de los golpes dobles, kick en "
           << num (DetStats::pct (kh.kickHatKick, kh.kickHatEvents)) << " %; kicks solos con un hat inventado: "
           << num (DetStats::pct (kh.kickOnlyHat, kh.kickOnly)) << " %.  \nNotas fantasma: encontradas " << num (DetStats::pct (gh.ghostFound, gh.ghosts))
           << " %, reconocidas como caja " << num (DetStats::pct (gh.ghostAsSnare, gh.ghosts)) << " %.\n";
        std::cout << "  kick+hat: hat " << num (DetStats::pct (kh.kickHatHat, kh.kickHatEvents)) << " %  kick " << num (DetStats::pct (kh.kickHatKick, kh.kickHatEvents)) << " %  hat inventado en kick solo " << num (DetStats::pct (kh.kickOnlyHat, kh.kickOnly))
                  << " %   fantasmas: encontradas " << num (DetStats::pct (gh.ghostFound, gh.ghosts)) << " %  como caja " << num (DetStats::pct (gh.ghostAsSnare, gh.ghosts)) << " %\n";

        md << "\n| Familia | Precision | Recall | F1 | Inventados |\n|---|---|---|---|---|\n";
        for (int c = 0; c < numDrumClasses; ++c)
        {
            const int tp = all.tp[(size_t) c], fp = all.fp[(size_t) c], fn = all.fn[(size_t) c];
            if (tp + fp + fn == 0) continue;
            md << "| " << getClassName ((DrumClass) c) << " | " << num (DetStats::pct (tp, tp + fp)) << " % | " << num (DetStats::pct (tp, tp + fn)) << " % | "
               << num (all.f1 (c) * 100.0) << " | " << all.invented[(size_t) c] << " |\n";
            std::cout << "    " << juce::String (getClassName ((DrumClass) c)).paddedRight (' ', 12) << " P " << num (DetStats::pct (tp, tp + fp)).paddedLeft (' ', 5)
                      << "  R " << num (DetStats::pct (tp, tp + fn)).paddedLeft (' ', 5) << "  F1 " << num (all.f1 (c) * 100.0).paddedLeft (' ', 5)
                      << "  inventados " << all.invented[(size_t) c] << "\n";
        }
        md << "\n";
    }

    // --- Recorte y fundidos ---------------------------------------------------------------
    if (sections.contains ("recorte"))
    {
        std::vector<double> loss3, loss20;
        double sigE = 0, errE = 0;
        int hits = 0, bad3 = 0;
        for (const auto& loop : makeScenario ("mezcla", lib, acoustic, loopsPerScenario, r))
        {
            Session s;
            s.recording = loop.rec;
            auto res = DrumAnalyzer::analyze (loop.rec, opts);
            s.slices = res.slices;
            s.recording.layers = res.layers;
            s.pattern = PatternOps::makeOriginal (s.recording, s.slices);
            const auto out = Exporter::render (s, Groove {});
            const auto& in = *loop.rec.audio;
            const int n = juce::jmin (in.getNumSamples(), out.getNumSamples());
            for (int i = 0; i < n; ++i)
            {
                const double a = in.getSample (0, i), b = out.getSample (0, i);
                sigE += a * a; errE += (a - b) * (a - b);
            }
            for (const auto& e : loop.truth)
            {
                auto energy = [&] (const juce::AudioBuffer<float>& b, juce::int64 from, int len)
                {
                    double acc = 0;
                    for (int i = 0; i < len; ++i)
                    {
                        const auto idx = from + i;
                        if (idx >= 0 && idx < b.getNumSamples()) acc += (double) b.getSample (0, (int) idx) * b.getSample (0, (int) idx);
                    }
                    return acc;
                };
                const int w3 = (int) (0.003 * rate), w20 = (int) (0.020 * rate);
                const double i3 = energy (in, e.attack, w3), o3 = energy (out, e.attack, w3);
                const double i20 = energy (in, e.attack, w20), o20 = energy (out, e.attack, w20);
                if (i3 < 1.0e-9) continue;
                const double l3 = 10.0 * std::log10 ((o3 + 1e-12) / i3), l20 = 10.0 * std::log10 ((o20 + 1e-12) / (i20 + 1e-12));
                loss3.push_back (l3);
                loss20.push_back (l20);
                bad3 += l3 < -1.0 ? 1 : 0;
                ++hits;
            }
        }
        auto q = [] (std::vector<double> v, double p) { if (v.empty()) return 0.0; std::sort (v.begin(), v.end()); return v[(size_t) (p * (v.size() - 1))]; };
        const double snr = 10.0 * std::log10 (sigE / juce::jmax (1.0e-12, errE));
        std::cout << "  recorte: fidelidad del patron original " << num (snr) << " dB; ataque (3 ms): mediana " << num (q (loss3, 0.5), 2) << " dB, peor 5 % "
                  << num (q (loss3, 0.05), 2) << " dB, golpes con perdida > 1 dB: " << num (100.0 * bad3 / juce::jmax (1, hits)) << " %; 20 ms: mediana "
                  << num (q (loss20, 0.5), 2) << " dB\n";
        md << "### Recorte y fundidos (patron original renderizado frente a la entrada)\n\n| Fidelidad total (SNR) | Ataque 3 ms: mediana / peor 5 % | Golpes con perdida de ataque > 1 dB | Primeros 20 ms: mediana |\n|---|---|---|---|\n"
           << "| " << num (snr) << " dB | " << num (q (loss3, 0.5), 2) << " / " << num (q (loss3, 0.05), 2) << " dB | " << num (100.0 * bad3 / juce::jmax (1, hits))
           << " % de " << hits << " | " << num (q (loss20, 0.5), 2) << " dB |\n\n";
    }

    // --- Generador ---------------------------------------------------------------------------
    if (sections.contains ("generador"))
    {
        const auto s = generatorSession();
        md << "### Dado (24 tiradas por genero e intensidad, desde un groove grabado de 4 compases)\n\n"
           << "| Genero | Intens. | Ritmos distintos | Cambio medio | Distancia entre tiradas | Casi duplicados | Solo cambia el sample | Atascado (cadena) | Compases distintos (de 4) | Fills distintos | Fills solo de caja |\n"
           << "|---|---|---|---|---|---|---|---|---|---|---|\n";
        double sumDistinct = 0, sumSampleOnly = 0, sumNearDup = 0, sumStuck = 0, sumFills = 0;
        int n = 0;
        for (int st = 0; st < (int) StyleId::Count; ++st)
            for (float in : { 0.2f, 0.5f, 0.8f })
            {
                const auto g = evaluateGenerator (s, (StyleId) st, in, 24);
                sumDistinct += g.distinct; sumSampleOnly += g.sampleOnly; sumNearDup += g.nearDupPairs; sumStuck += g.chainStuck; sumFills += g.fillDistinct;
                ++n;
                md << "| " << getStyleName ((StyleId) st) << " | " << juce::roundToInt (in * 100) << " % | " << g.distinct << " / 24 | " << num (g.meanChange, 2) << " | "
                   << num (g.meanPairDist, 2) << " | " << num (g.nearDupPairs * 100.0) << " % | " << num (g.sampleOnly * 100.0) << " % | " << num (g.chainStuck * 100.0)
                   << " % | " << num (g.barVariety, 1) << " | " << g.fillDistinct << " / 24 | " << num (100.0 * g.fillSnareOnly / juce::jmax (1, g.fills)) << " % |\n";
            }
        const auto line = "medias: ritmos distintos " + num (sumDistinct / n) + "/24, solo sample " + num (100.0 * sumSampleOnly / n) + " %, casi duplicados "
                        + num (100.0 * sumNearDup / n) + " %, atascado " + num (100.0 * sumStuck / n) + " %, fills distintos " + num (sumFills / n) + "/24";
        std::cout << "  generador " << line << std::endl;
        md << "\n**" << line << "**\n\n";
    }

    if (mdOut != juce::File())
        mdOut.replaceWithText (md);
    return 0;
}
