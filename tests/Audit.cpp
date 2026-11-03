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
//   separacion Capa de kick (y de hat o caja) frente a lo que toco cada uno solo, banda
//              a banda (cuanto kick queda, cuanto del otro se cuela), en los golpes de
//              kick + hat y kick + caja; con --modos fast,hq compara los dos modos con
//              los mismos loops.
//   fillskit   Fills con grabaciones de seis kits (kick, caja y hat; con toms; con
//              crash; kick y caja; palmas; percusion) frente a fills reales tocados con
//              esos mismos instrumentos: duplicados, percusion, huecos, realismo.
//
// Uso: BeatShufflerAudit <catalog.csv> <29kSamplesDrumsDataset> [--secciones deteccion,recorte,generador]
//                        [--loops 40] [--md salida.md] [--etiqueta texto] [--modos fast,hq]
//                        [--escenarios kick+hat,mezcla] [--semilla 0] [--tiradas 10] [--motor demucs|larsnet]
//   --semilla cambia los loops de cajakick y separacion (para validar con loops que no
//   se usaron al ajustar); --tiradas, las tiradas por genero e intensidad de fillskit.

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_dsp/juce_dsp.h>
#include "dsp/DrumAnalyzer.h"
#include "gen/PatternGenerator.h"
#include "gen/GrooveLibrary.h"
#include "gen/FillMotifs.h"
#include "export/Exporter.h"
#include "model/Pattern.h"
#include "dsp/OnsetDetector.h"
#include "dsp/LayerSeparator.h"
#include "dsp/StemSeparator.h"
#include "dsp/ContinuousSeparator.h"
#include "dsp/OnsetNet.h"
#include "GmdFills.h"
#include <complex>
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
    bool inZone (double q, juce::Range<double> z) { return q >= z.getStart() - 1.0e-9 && q < z.getEnd() - 1.0e-9; }

    //==============================================================================
    // Sonidos de prueba

    struct Sound
    {
        std::vector<float> audio;
        DrumClass family = DrumClass::Count;
        int attack = 0;          // muestra donde empieza el ataque (primer valor > 3 % del pico)
        int mainAttack = 0;      // golpe principal (primer valor > 25 % del pico): algunos samples tienen un roce largo antes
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
        size_t main = first;
        while (main < m.size() && std::abs (m[main]) < 0.25f * peak) ++main;
        const size_t cut = first > keep ? first - keep : 0;
        s.audio = std::move (m);
        s.attack = (int) juce::jmin (first, keep);
        s.mainAttack = (int) (main - cut);
        return true;
    }

    //==============================================================================
    // Loops con verdad anotada

    struct Event
    {
        juce::int64 attack;      // muestra del ataque real
        juce::int64 mainAttack;  // golpe principal (puede llegar varios ms despues del roce inicial)
        Labels families = 0;
        bool ghost = false;
        float hatDb = 1000.0f;   // nivel del hat de este golpe (dB respecto al kick), si lo hay
        std::array<float, numDrumClasses> gainDb = filledLevels();   // nivel de cada familia en el golpe (1000 = no suena)
        std::array<juce::int64, numDrumClasses> at = filledTimes();  // ataque de cada familia (para medir desfases)
        static std::array<float, numDrumClasses> filledLevels() { std::array<float, numDrumClasses> a; a.fill (1000.0f); return a; }
        static std::array<juce::int64, numDrumClasses> filledTimes() { std::array<juce::int64, numDrumClasses> a; a.fill (-1); return a; }
    };

    /** Distancia de una posicion a un golpe real: 0 si cae entre el roce inicial y el golpe principal. */
    juce::int64 distanceTo (juce::int64 p, const Event& e)
    {
        const auto hi = juce::jmax (e.attack, e.mainAttack);
        return p < e.attack ? e.attack - p : p > hi ? p - hi : 0;
    }
    /** Donde se mide la posicion: el ataque, o el golpe principal si el roce previo es largo (> 5 ms). */
    juce::int64 refAttack (const Event& e)
    {
        return e.mainAttack - e.attack > (juce::int64) (0.005 * rate) ? e.mainAttack : e.attack;
    }
    struct Loop
    {
        Recording rec;
        std::vector<Event> truth;
        Labels present = 0;      // familias que suenan en el loop
        juce::String scenario;
        std::map<int, std::vector<float>> tracks;   // familia -> lo que toca sola (con la misma ganancia que la mezcla)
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
            auto& track = loop.tracks[(int) p.sound->family];
            if (track.empty()) track.assign (len, 0.0f);
            for (size_t i = 0; i < p.sound->audio.size() && (size_t) pos + i < len; ++i)
            {
                mix[(size_t) pos + i] += g * p.sound->audio[i];
                track[(size_t) pos + i] += g * p.sound->audio[i];
            }

            const auto attack = pos + p.sound->attack;
            const bool isHat = p.sound->family == DrumClass::ClosedHat || p.sound->family == DrumClass::OpenHat;
            loop.present |= bit (p.sound->family);
            bool merged = false;
            for (auto& [a, e] : events)
                if (std::abs (a - attack) < (juce::int64) (0.012 * rate))
                {
                    e.families |= bit (p.sound->family);
                    e.ghost = e.ghost && p.ghost;
                    if (isHat) e.hatDb = juce::jmin (e.hatDb, p.gainDb);
                    e.gainDb[(size_t) p.sound->family] = juce::jmin (e.gainDb[(size_t) p.sound->family], p.gainDb);
                    e.at[(size_t) p.sound->family] = attack;
                    merged = true;
                    break;
                }
            if (! merged)
            {
                Event e { attack, pos + p.sound->mainAttack, bit (p.sound->family), p.ghost, isHat ? p.gainDb : 1000.0f };
                e.gainDb[(size_t) p.sound->family] = p.gainDb;
                e.at[(size_t) p.sound->family] = attack;
                events[attack] = e;
            }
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
        for (auto& [fam, track] : loop.tracks)
            for (auto& v : track) v *= 0.9f / juce::jmax (1.0e-6f, peak);
        if (reverbWet > 0.0f)
            loop.tracks.clear();   // con reverb las pistas sueltas ya no suman la mezcla

        loop.rec.audio = std::make_shared<juce::AudioBuffer<float>> (1, (int) len);
        loop.rec.audio->copyFrom (0, 0, mix.data(), (int) len);
        loop.rec.sampleRate = rate;
        loop.rec.bpm = bpm;
        loop.rec.bars = bars;
        for (auto& [a, e] : events)
            loop.truth.push_back (e);
        return loop;
    }

    /** Parte de la energia por debajo de 250 Hz (cajas con mucho cuerpo grave). */
    float lowRatio (const Sound& s)
    {
        const float a = (float) std::exp (-2.0 * juce::MathConstants<double>::pi * 250.0 / rate);
        float y = 0.0f;
        double lo = 0.0, all = 1.0e-12;
        for (auto v : s.audio)
        {
            y = (1.0f - a) * v + a * y;
            lo += (double) y * y;
            all += (double) v * v;
        }
        return (float) (lo / all);
    }

    /** Parte de la energia de los primeros 40 ms por debajo de 90 Hz (el mismo filtro con
        el que el analizador comprueba si hay kick). */
    float deepShare (const std::vector<float>& audio, int mainAttack, double belowHz = 0.0)
    {
        auto lowPassed = [&audio] (double hz)
        {
            std::vector<float> x (audio);
            for (int pass = 0; pass < 2; ++pass)
            {
                juce::IIRFilter lp;
                lp.setCoefficients (juce::IIRCoefficients::makeLowPass (rate, hz, 0.7071));
                lp.processSamples (x.data(), (int) x.size());
            }
            return x;
        };
        const auto low = lowPassed (90.0);
        const auto ref = belowHz > 0.0 ? lowPassed (belowHz) : audio;
        const auto from = (size_t) juce::jmax (0, mainAttack - (int) (0.002 * rate));
        const auto to = juce::jmin (low.size(), from + (size_t) (0.04 * rate));
        double lo = 0.0, all = 1.0e-12;
        for (auto j = from; j < to; ++j)
        {
            lo += (double) low[j] * low[j];
            all += (double) ref[j] * ref[j];
        }
        return (float) (lo / all);
    }
    float deepShare (const Sound& s, double belowHz = 0.0) { return deepShare (s.audio, s.mainAttack, belowHz); }

    struct Library
    {
        std::vector<const Sound*> fatSnares;          // el 30 % de cajas con mas graves
        const Sound* pickFatSnare (juce::Random& r) const
        {
            return fatSnares.empty() ? nullptr : fatSnares[(size_t) r.nextInt ((int) fatSnares.size())];
        }
        void findFatSnares()
        {
            const auto it = byFamily.find ((int) DrumClass::Snare);
            if (it == byFamily.end()) return;
            std::vector<std::pair<float, const Sound*>> v;
            for (const auto& s : it->second) v.push_back ({ lowRatio (s), &s });
            std::sort (v.rbegin(), v.rend());
            for (size_t i = 0; i < v.size() * 3 / 10; ++i) fatSnares.push_back (v[i].second);
        }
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

            if (name == "hats-suaves")
            {
                // Hats a semicorcheas de -6 a -36 dB (frente al kick), a veces dobles (fusas),
                // y hat abierto en el ultimo contratiempo; kick y caja normales encima.
                auto open = L.pick (DrumClass::OpenHat, r);
                for (int st = 0; st < bars * 16; ++st)
                {
                    const int s16 = st % 16;
                    if (s16 == 0 || s16 == 8 || s16 == 10) pl.push_back ({ (double) st, kick, 0.0f, false });
                    if (s16 == 4 || s16 == 12) pl.push_back ({ (double) st, snare, -1.0f, false });
                    if (s16 == 14 && open != nullptr && r.nextDouble() < 0.5)
                        pl.push_back ({ (double) st, open, (float) (-24.0 + 14.0 * r.nextDouble()), false });
                    else
                        pl.push_back ({ (double) st, hat, (float) (-36.0 + 30.0 * r.nextDouble()), false });
                    if (r.nextDouble() < 0.12)
                        pl.push_back ({ st + 0.5, hat, (float) (-36.0 + 24.0 * r.nextDouble()), false });
                }
            }
            else if (name == "caja-grave")
            {
                // Cajas con mucho cuerpo grave; a veces kick y caja juntos; fantasmas de caja.
                auto fat = L.pickFatSnare (r);
                if (fat != nullptr) snare = fat;
                for (int st = 0; st < bars * 16; ++st)
                {
                    const int s16 = st % 16;
                    const bool together = s16 == 12 && r.nextDouble() < 0.4;
                    if (s16 == 0 || s16 == 8 || (s16 == 10 && r.nextDouble() < 0.6) || together) pl.push_back ({ (double) st, kick, 0.0f, false });
                    if (s16 == 4 || s16 == 12) pl.push_back ({ (double) st, snare, -1.0f, false });
                    if ((s16 == 7 || s16 == 15) && r.nextDouble() < 0.5) pl.push_back ({ (double) st, snare, (float) (-22.0 + 8.0 * r.nextDouble()), true });
                    if (s16 % 2 == 0) pl.push_back ({ (double) st, hat, -12.0f, false });
                }
            }
            else if (name == "caja-suave")
            {
                // Kick, caja en 2 y 4, hats a corcheas y cajas suaves (de -30 a -10 dB) en
                // semicorcheas entre los hats: el caso de las notas fantasma que acaban como hat.
                for (int st = 0; st < bars * 16; ++st)
                {
                    const int s16 = st % 16;
                    if (s16 == 0 || s16 == 8 || s16 == 10) pl.push_back ({ (double) st, kick, 0.0f, false });
                    if (s16 == 4 || s16 == 12) pl.push_back ({ (double) st, snare, -1.0f, false });
                    if (s16 % 2 == 0) pl.push_back ({ (double) st, hat, (float) (-10.0 + 6.0 * r.nextDouble()), false });
                    if ((s16 == 3 || s16 == 6 || s16 == 7 || s16 == 9 || s16 == 11 || s16 == 14 || s16 == 15) && r.nextDouble() < 0.5)
                        pl.push_back ({ (double) st, snare, (float) (-30.0 + 20.0 * r.nextDouble()), true });
                }
            }
            else if (name == "kick+hat-desfase")
            {
                // Kick en cada negra con un hat que llega de 15 ms antes a 15 ms despues
                // (golpes tocados, no cuantizados); hats sueltos en los contratiempos.
                for (int st = 0; st < bars * 16; ++st)
                {
                    if (st % 4 == 0)
                    {
                        pl.push_back ({ (double) st, kick, 0.0f, false });
                        const double shiftMs = -15.0 + 30.0 * r.nextDouble();
                        pl.push_back ({ st + shiftMs / 1000.0 * bpm / 15.0, hat, (float) (-12.0 + 10.0 * r.nextDouble()), false });
                    }
                    else if (st % 2 == 0)
                        pl.push_back ({ (double) st, hat, (float) (-12.0 + 10.0 * r.nextDouble()), false });
                    if (st % 16 == 4 || st % 16 == 12) pl.push_back ({ (double) st, snare, -1.0f, false });
                }
            }
            else if (name == "kick+hat")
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
                    if (distanceTo (st, e) < win && (best < 0 || distanceTo (st, e) < distanceTo (best, e)))
                        best = st;

                Labels pred = 0;
                if (best >= 0)
                {
                    ++found;
                    matchedStarts.insert (best);
                    for (const auto& s : sl)
                        if (s.start + attackOf (s, 0) == best)
                            pred |= bit (s.cls);
                    timing.push_back ((double) (best - refAttack (e)) / rate * 1000.0);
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
                    lateStarts += s->start + fadeInOf (*s) > refAttack (e) ? 1 : 0;
                }

                if (((e.families >> (int) DrumClass::Clap) & 1u) && ! ((pred >> (int) DrumClass::Clap) & 1u)
                    && juce::SystemStats::getEnvironmentVariable ("BS_CLAP_DEBUG", {}).isNotEmpty())
                {
                    juce::String near;
                    for (const auto& s : sl)
                        if (std::abs (s.start + attackOf (s, 0) - e.attack) < far * 2)
                            near << getClassName (s.cls) << (s.isLayer() ? "(capa)" : "") << " a " << num ((double) (s.start + attackOf (s, 0) - e.attack) / rate * 1000.0, 1) << " ms; ";
                    std::cout << "    PALMA PERDIDA " << loop.scenario << " a " << num ((double) e.attack / rate, 3) << " s: " << (near.isEmpty() ? juce::String ("(nada)") : near) << "\n";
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
                    if ((pred & bit (DrumClass::Kick)) == 0 && juce::SystemStats::getEnvironmentVariable ("BS_KH_DEBUG", {}).isNotEmpty())
                    {
                        juce::String got;
                        for (int c = 0; c < numDrumClasses; ++c) if ((pred >> c) & 1u) got << getClassName ((DrumClass) c) << "+";
                        std::cout << "    KICK PERDIDO en kick+hat -> " << (got.isEmpty() ? juce::String ("(nada)") : got) << "\n";
                    }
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
                for (const auto& e : loop.truth) near = near || distanceTo (st, e) < far;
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

    //==============================================================================
    // Golpe a golpe: lo que se detecto en cada golpe real (el recorte mas cercano)

    std::vector<Labels> predictions (const Loop& loop, const std::vector<Slice>& sl)
    {
        std::vector<Labels> out;
        const auto win = (juce::int64) (0.015 * rate);
        std::map<juce::int64, Labels> byPos;
        for (const auto& s : sl) byPos[s.start + attackOf (s, 0)] |= bit (s.cls);
        for (const auto& e : loop.truth)
        {
            juce::int64 best = -1;
            for (const auto& [p, l] : byPos)
                if (distanceTo (p, e) < win && (best < 0 || distanceTo (p, e) < distanceTo (best, e)))
                    best = p;
            out.push_back (best >= 0 ? byPos[best] : 0);
        }
        return out;
    }

    // --- Hats: en que etapa se pierden los suaves ---------------------------------
    struct HatStats
    {
        // Tramos de nivel (dB frente al kick): 0: -6 a -18, 1: -18 a -27, 2: -27 a -36
        std::array<int, 3> n {}, detector {}, survived {}, recognised {};
        int underN = 0, underRecognised = 0;     // hats que suenan con kick o caja
        int falseHat = 0, nonHatEvents = 0;      // golpes sin hat que salen con hat
        int slices = 0, loops = 0;
        static int bin (float db) { return db > -18.0f ? 0 : db > -27.0f ? 1 : 2; }
    };

    const Labels hatBits = bit (DrumClass::ClosedHat) | bit (DrumClass::OpenHat) | bit (DrumClass::Shaker);

    void addHats (HatStats& h, const Loop& loop, const std::vector<Slice>& sl, float detectorSensitivity)
    {
        std::vector<float> mono ((size_t) loop.rec.audio->getNumSamples());
        for (int i = 0; i < (int) mono.size(); ++i) mono[(size_t) i] = loop.rec.audio->getSample (0, i);
        const auto cand = OnsetDetector::detect (mono, rate, detectorSensitivity);
        const auto preds = predictions (loop, sl);
        const auto win = (juce::int64) (0.015 * rate), ms1 = (juce::int64) (0.001 * rate);
        h.slices += (int) sl.size();
        ++h.loops;
        for (size_t i = 0; i < loop.truth.size(); ++i)
        {
            const auto& e = loop.truth[i];
            if ((e.families & hatBits) == 0) { ++h.nonHatEvents; h.falseHat += (preds[i] & hatBits) != 0; continue; }
            if ((e.families & ~hatBits) != 0) { ++h.underN; h.underRecognised += (preds[i] & hatBits) != 0; continue; }
            const int b = HatStats::bin (e.hatDb);
            ++h.n[(size_t) b];
            bool det = false;
            for (auto c : cand) det = det || distanceTo (c + ms1, e) < win;
            h.detector[(size_t) b] += det ? 1 : 0;
            h.survived[(size_t) b] += preds[i] != 0 ? 1 : 0;
            h.recognised[(size_t) b] += (preds[i] & hatBits) != 0 ? 1 : 0;
        }
    }

    // --- Caja y kick: kicks inventados y lo que la caja deja en el stem de kick -------
    struct KickSnareStats
    {
        int snareOnly = 0, phantomKick = 0, contaminated = 0;
        double leak = 0, snareE = 0;      // cajas solas: energia de la caja real que aparece en el stem de kick
        double kickErr = 0, kickE = 0;    // golpes de kick solo: diferencia con el kick real
        double bothErr = 0, bothE = 0;    // kick y caja juntos
        double loopK = 0, loopErr = 0, loopSnareIn = 0, loopHatIn = 0;   // todo el loop (como BSS eval, sin filtros)
        int snareEvents = 0, phantomAfterSnare = 0, both = 0, bothLost = 0;
        static double db (double a, double b) { return 10.0 * std::log10 ((a + 1.0e-12) / (b + 1.0e-12)); }
    };

    const Labels snareBits = bit (DrumClass::Snare) | bit (DrumClass::Clap) | bit (DrumClass::Rim);

    void addKickSnare (KickSnareStats& k, const Loop& loop, const AnalysisResult& res, const AnalysisTrace* trace = nullptr)
    {
        const auto preds = predictions (loop, res.slices);
        const Labels kickBit = bit (DrumClass::Kick);

        Session s;
        s.recording = loop.rec;
        s.recording.layers = res.layers;
        s.slices = res.slices;
        s.pattern = PatternOps::makeOriginal (s.recording, s.slices);
        const auto stem = Exporter::render (s, Groove {}, (int) DrumClass::Kick);
        const int n = stem.getNumSamples();
        auto trackOf = [&] (DrumClass c) -> const std::vector<float>*
        {
            const auto it = loop.tracks.find ((int) c);
            return it != loop.tracks.end() ? &it->second : nullptr;
        };
        const auto* K = trackOf (DrumClass::Kick);
        const auto* S = trackOf (DrumClass::Snare);

        for (size_t i = 0; i < loop.truth.size(); ++i)
        {
            const auto& e = loop.truth[i];
            const bool hasK = (e.families & kickBit) != 0, hasS = (e.families & snareBits) != 0;
            k.snareEvents += hasS ? 1 : 0;
            const auto next = i + 1 < loop.truth.size() ? loop.truth[i + 1].attack : (juce::int64) n;
            const auto from = juce::jmax ((juce::int64) 0, e.attack - (juce::int64) (0.002 * rate));
            const auto to = juce::jmin ((juce::int64) n, juce::jmin (e.attack + (juce::int64) (0.06 * rate), next - (juce::int64) (0.002 * rate)));
            double err = 0, ek = 0, es = 0, cross = 0;
            for (auto j = from; j < to; ++j)
            {
                const double kv = K != nullptr && j < (juce::int64) K->size() ? (*K)[(size_t) j] : 0.0;
                const double sv = S != nullptr && j < (juce::int64) S->size() ? (*S)[(size_t) j] : 0.0;
                const double d = stem.getSample (0, (int) j) - kv;
                err += d * d; ek += kv * kv; es += sv * sv;
                cross += d * sv;   // la parte del error que es la caja
            }
            if (hasS && ! hasK)
            {
                ++k.snareOnly;
                k.phantomKick += (preds[i] & kickBit) != 0 ? 1 : 0;
                if ((preds[i] & kickBit) != 0 && juce::SystemStats::getEnvironmentVariable ("BS_KS_DEBUG", {}).isNotEmpty())
                {
                    juce::String what;
                    for (const auto& sl : res.slices)
                        if (distanceTo (sl.start + attackOf (sl, 0), e) < (juce::int64) (0.015 * rate))
                            what << getClassName (sl.cls) << (sl.isLayer() ? "(capa)" : "") << " " << num (sl.confidence, 2) << " grupo " << sl.group << "; ";
                    juce::String fams;
                    for (int c = 0; c < numDrumClasses; ++c) if ((e.families >> c) & 1u) fams << getClassName ((DrumClass) c) << "+";
                    std::cout << "    KICK EN CAJA " << loop.scenario << " a " << num ((double) e.attack / rate, 3) << " s: real " << fams << " -> " << what << "\n";
                    if (trace != nullptr)
                        for (const auto& t : trace->slices)
                            if (std::abs (t.start + t.attack - e.attack) < (juce::int64) (0.015 * rate))
                            {
                                std::cout << "      etapas: red kick " << num (t.net[(size_t) DrumClass::Kick], 2) << " caja " << num (t.net[(size_t) DrumClass::Snare], 2)
                                          << " hat " << num (t.net[(size_t) DrumClass::ClosedHat], 2) << " | propio " << getClassName (t.own)
                                          << " | grupo " << t.cluster << " de " << t.clusterSize << " (" << getClassName (t.clusterDecision) << ")"
                                          << " | final " << getClassName (t.cls) << ": " << t.why << " | separacion: " << t.separation
                                          << " | parecido del resto con el kick " << num (t.residualMatch, 2) << "\n";
                                for (const auto& l : t.layers)
                                    std::cout << "        capa " << (l.cls == DrumClass::Count ? juce::String ("-") : getClassName (l.cls)) << ": " << l.why
                                              << " valor " << num (l.value, 2) << " parecido " << num (l.match, 2) << (l.added ? " ANADIDA" : "") << "\n";
                            }
                }
                // Energia de la caja dentro del stem de kick: proyeccion del error sobre la caja real.
                const double snareIn = es > 1.0e-12 ? cross * cross / es : 0.0;
                if (es > 1.0e-9 && snareIn > 0.01 * es && juce::SystemStats::getEnvironmentVariable ("BS_KS_DEBUG", {}).isNotEmpty())
                {
                    // Que trozos de kick cubren esta caja y desde cuando (ms antes de la caja)
                    juce::String what;
                    for (const auto& sl : res.slices)
                        if (sl.cls == DrumClass::Kick && sl.start <= e.attack && e.attack < sl.start + sl.length)
                            what << (sl.isLayer() ? "capa" : "principal") << " desde " << num ((double) (e.attack - sl.start - sl.attack) * 1000.0 / rate, 0)
                                 << " ms, conf " << num (sl.confidence, 2) << "; ";
                    std::cout << "    CAJA EN KICK " << loop.scenario << " a " << num ((double) e.attack / rate, 3) << " s: "
                              << num (KickSnareStats::db (snareIn, es), 1) << " dB, energia " << num (KickSnareStats::db (es, 1.0), 1)
                              << " dB, kick: " << (what.isEmpty() ? juce::String ("(ninguno)") : what) << "\n";
                }
                k.leak += snareIn;
                k.snareE += es;
                k.contaminated += (es > 1.0e-9 && snareIn > 0.01 * es) ? 1 : 0;
            }
            else if (hasK && ! hasS) { k.kickErr += err; k.kickE += ek; }
            else if (hasK && hasS)
            {
                k.bothErr += err; k.bothE += ek; ++k.both; k.bothLost += (preds[i] & kickBit) == 0 ? 1 : 0;
                if ((preds[i] & kickBit) == 0 && juce::SystemStats::getEnvironmentVariable ("BS_KS_DEBUG", {}).isNotEmpty())
                {
                    juce::String what;
                    for (const auto& sl : res.slices)
                        if (distanceTo (sl.start + attackOf (sl, 0), e) < (juce::int64) (0.015 * rate))
                            what << getClassName (sl.cls) << (sl.isLayer() ? "(capa)" : "") << " " << num (sl.confidence, 2) << "; ";
                    juce::String fams;
                    for (int c = 0; c < numDrumClasses; ++c) if ((e.families >> c) & 1u) fams << getClassName ((DrumClass) c) << "+";
                    std::cout << "    KICK PERDIDO " << loop.scenario << ": real " << fams << " -> " << (what.isEmpty() ? juce::String ("(nada)") : what) << "\n";
                }
                // Lo que midio la prueba del kick bajo la caja en los kick + caja de verdad
                if (trace != nullptr && juce::SystemStats::getEnvironmentVariable ("BS_KS_DEBUG", {}).isNotEmpty())
                    for (const auto& t : trace->slices)
                        if (std::abs (t.start + t.attack - e.attack) < (juce::int64) (0.015 * rate))
                            for (const auto& l : t.layers)
                                if (l.why.startsWith ("kick bajo caja: grave"))
                                    std::cout << "    KICK+CAJA REAL " << loop.scenario << " (" << ((preds[i] & kickBit) != 0 ? "con kick" : "sin kick") << "): " << l.why << "\n";
            }
        }

        // Todo el loop: cuanto del error del stem de kick es caja y cuanto hat.
        {
            const auto* H = trackOf (DrumClass::ClosedHat);
            double eK = 0, eErr = 0, cS = 0, eS = 0, cH = 0, eH = 0;
            for (int j = 0; j < n; ++j)
            {
                const double kv = K != nullptr && j < (int) K->size() ? (*K)[(size_t) j] : 0.0;
                const double sv = S != nullptr && j < (int) S->size() ? (*S)[(size_t) j] : 0.0;
                const double hv = H != nullptr && j < (int) H->size() ? (*H)[(size_t) j] : 0.0;
                const double d = stem.getSample (0, j) - kv;
                eK += kv * kv; eErr += d * d; cS += d * sv; eS += sv * sv; cH += d * hv; eH += hv * hv;
            }
            k.loopK += eK; k.loopErr += eErr;
            k.loopSnareIn += eS > 1.0e-12 ? cS * cS / eS : 0.0;
            k.loopHatIn += eH > 1.0e-12 ? cH * cH / eH : 0.0;
        }

        // Trozos que no son ningun golpe real, entre 20 y 250 ms despues de una caja.
        std::set<juce::int64> positions;
        for (const auto& sl : res.slices) positions.insert (sl.start + attackOf (sl, 0));
        for (auto p : positions)
        {
            bool near = false;
            for (const auto& e : loop.truth) near = near || distanceTo (p, e) < (juce::int64) (0.025 * rate);
            if (near) continue;
            for (const auto& e : loop.truth)
                if ((e.families & snareBits) != 0 && p > e.attack + (juce::int64) (0.02 * rate) && p < e.attack + (juce::int64) (0.25 * rate))
                {
                    ++k.phantomAfterSnare;
                    if (juce::SystemStats::getEnvironmentVariable ("BS_PH_DEBUG", {}).isNotEmpty())
                        for (const auto& sl : res.slices)
                            if (sl.start + attackOf (sl, 0) == p)
                            {
                                std::cout << "    FANTASMA " << loop.scenario << ": " << getClassName (sl.cls) << (sl.isLayer() ? "(capa)" : "")
                                          << " a " << num ((double) (p - e.attack) / rate * 1000.0, 0) << " ms de la caja, vel " << sl.velocity << " | cerca:";
                                for (const auto& o : loop.truth)
                                    if (std::abs (o.attack - p) < (juce::int64) (0.15 * rate))
                                    {
                                        juce::String fams;
                                        for (int c = 0; c < numDrumClasses; ++c) if ((o.families >> c) & 1u) fams << getClassName ((DrumClass) c) << "+";
                                        std::cout << " " << fams << " a " << num ((double) (o.attack - p) / rate * 1000.0, 1) << " ms (principal "
                                                  << num ((double) (o.mainAttack - p) / rate * 1000.0, 1) << ");";
                                    }
                                std::cout << "\n";
                            }
                    break;
                }
        }
    }

    juce::String kickSnareLine (const KickSnareStats& k)
    {
        return "kick inventado en caja sola " + num (DetStats::pct (k.phantomKick, k.snareOnly)) + " %  |  caja en el stem de kick (cajas solas) "
             + num (KickSnareStats::db (k.leak, k.snareE)) + " dB  |  kick perdido en kick + caja " + num (DetStats::pct (k.bothLost, k.both)) + " %  |  cajas contaminadas (> -20 dB) " + num (DetStats::pct (k.contaminated, k.snareOnly))
             + " %  |  stem de kick: SDR " + num (KickSnareStats::db (k.loopK, k.loopErr)) + " dB, SIR caja " + num (KickSnareStats::db (k.loopK, k.loopSnareIn))
             + " dB, SIR hat " + num (KickSnareStats::db (k.loopK, k.loopHatIn)) + " dB  |  kick + caja: SDR " + num (KickSnareStats::db (k.bothE, k.bothErr))
             + " dB  |  fantasmas tras caja " + num (100.0 * k.phantomAfterSnare / juce::jmax (1, k.snareEvents)) + " por 100";
    }

    // --- Separacion por bandas: kick y hat que suenan a la vez ------------------------
    // En cada golpe real de kick + hat (sin caja) se compara la capa de kick con lo que
    // toco el kick solo, banda a banda: la capa se ajusta (minimos cuadrados) como
    // a * kick real + c * hat real + resto. a: cuanto kick real queda (0 dB = todo, el
    // caracter del kick); c: cuanto hat se cuela. Lo mismo con la capa de hat.
    struct SepStats
    {
        static constexpr int numBands = 6;
        static constexpr double edges[numBands + 1] = { 20.0, 60.0, 150.0, 500.0, 2000.0, 6000.0, 20000.0 };
        static constexpr const char* names[numBands] = { "sub", "grave", "cuerpo", "medio", "clic", "agudo" };
        std::array<double, numBands> kk {}, kKeep {}, hatInKick {}, kErr {}, hh {}, hKeep {}, kickInHat {}, hErr {};
        double kE = 0, kErrE = 0, hE = 0, hErrE = 0, attE = 0, attErr = 0;
        double soloE = 0, soloErr = 0;   // kicks solos (sin hat ni caja): la capa no debe estropearlos
        int events = 0, separated = 0;
    };

    void addSeparation (SepStats& st, const Loop& loop, const AnalysisResult& res, DrumClass partner = DrumClass::ClosedHat)
    {
        Session s;
        s.recording = loop.rec;
        s.recording.layers = res.layers;
        s.slices = res.slices;
        s.pattern = PatternOps::makeOriginal (s.recording, s.slices);
        const auto kickStem = Exporter::render (s, Groove {}, (int) DrumClass::Kick);
        const auto hatStem = Exporter::render (s, Groove {}, (int) partner);
        const int n = kickStem.getNumSamples();
        auto trackOf = [&] (DrumClass c) -> const std::vector<float>*
        {
            const auto it = loop.tracks.find ((int) c);
            return it != loop.tracks.end() ? &it->second : nullptr;
        };
        const auto* K = trackOf (DrumClass::Kick);
        const auto* H = trackOf (partner);
        if (K == nullptr)
            return;
        auto at = [n] (const std::vector<float>* v, juce::int64 j) { return v != nullptr && j < (juce::int64) v->size() && j < n ? (double) (*v)[(size_t) j] : 0.0; };

        const auto preds = predictions (loop, res.slices);
        constexpr int order = 13, size = 1 << order;
        juce::dsp::FFT fft (order);
        std::array<std::vector<float>, 4> spec;
        for (auto& v : spec) v.assign ((size_t) size * 2, 0.0f);

        const Labels kh = bit (DrumClass::Kick) | bit (partner);
        for (size_t i = 0; i < loop.truth.size(); ++i)
        {
            const auto& e = loop.truth[i];
            const auto next = i + 1 < loop.truth.size() ? loop.truth[i + 1].attack : (juce::int64) n;
            const auto from = juce::jmax ((juce::int64) 0, e.attack - (juce::int64) (0.002 * rate));
            const auto to = juce::jmin ((juce::int64) n, juce::jmin (e.attack + (juce::int64) (0.08 * rate), next - (juce::int64) (0.002 * rate)));
            if (to - from < (juce::int64) (0.01 * rate))
                continue;

            if (e.families == bit (DrumClass::Kick))
            {
                double eK = 0, eErr = 0;
                for (auto j = from; j < to; ++j)
                {
                    const double d = kickStem.getSample (0, (int) j) - at (K, j);
                    eK += at (K, j) * at (K, j);
                    eErr += d * d;
                }
                st.soloE += eK;
                st.soloErr += eErr;
                if (juce::SystemStats::getEnvironmentVariable ("BS_SEP_DEBUG", {}).isNotEmpty() && eErr > 0.05 * eK)
                {
                    juce::String what;
                    for (const auto& sl : res.slices)
                        if (std::abs (sl.start + attackOf (sl, 0) - e.attack) < (juce::int64) (0.03 * rate))
                            what << getClassName (sl.cls) << (sl.isLayer() ? "(capa)" : "") << " " << num (sl.confidence, 2)
                                 << " a " << num ((double) (sl.start + attackOf (sl, 0) - e.attack) / rate * 1000.0, 1) << " ms; ";
                    std::cout << "    KICK SOLO " << loop.scenario << " SDR " << num (KickSnareStats::db (eK, eErr)) << " dB -> " << what << "\n";
                }
                continue;
            }
            if (e.families != kh || H == nullptr)
                continue;

            ++st.events;
            st.separated += (preds[i] & kh) == kh ? 1 : 0;
            const auto attTo = juce::jmin (to, e.attack + (juce::int64) (0.01 * rate));
            for (auto j = from; j < to; ++j)
            {
                const double k = at (K, j), h = at (H, j);
                const double dk = kickStem.getSample (0, (int) j) - k, dh = hatStem.getSample (0, (int) j) - h;
                st.kE += k * k; st.kErrE += dk * dk;
                st.hE += h * h; st.hErrE += dh * dh;
                if (j < attTo) { st.attE += k * k; st.attErr += dk * dk; }
            }

            // Espectros del tramo: capa de kick, kick real, hat real, capa de hat
            const int len = (int) juce::jmin ((juce::int64) size, to - from);
            for (auto& v : spec) std::fill (v.begin(), v.end(), 0.0f);
            for (int j = 0; j < len; ++j)
            {
                spec[0][(size_t) j] = kickStem.getSample (0, (int) from + j);
                spec[1][(size_t) j] = (float) at (K, from + j);
                spec[2][(size_t) j] = (float) at (H, from + j);
                spec[3][(size_t) j] = hatStem.getSample (0, (int) from + j);
            }
            for (auto& v : spec) fft.performRealOnlyForwardTransform (v.data(), true);

            for (int b = 0; b < SepStats::numBands; ++b)
            {
                const int b0 = juce::jmax (1, (int) std::ceil (SepStats::edges[b] * size / rate));
                const int b1 = juce::jmin (size / 2, (int) (SepStats::edges[b + 1] * size / rate));
                // Productos de cada par de senales en la banda (Parseval)
                double KK = 0, HH = 0, KH = 0, EK = 0, EH = 0, FK = 0, FH = 0, EKerr = 0, FHerr = 0;
                for (int q = b0; q <= b1; ++q)
                {
                    const std::complex<double> E (spec[0][(size_t) (2 * q)], spec[0][(size_t) (2 * q + 1)]);
                    const std::complex<double> Kq (spec[1][(size_t) (2 * q)], spec[1][(size_t) (2 * q + 1)]);
                    const std::complex<double> Hq (spec[2][(size_t) (2 * q)], spec[2][(size_t) (2 * q + 1)]);
                    const std::complex<double> F (spec[3][(size_t) (2 * q)], spec[3][(size_t) (2 * q + 1)]);
                    KK += std::norm (Kq); HH += std::norm (Hq); KH += (Kq * std::conj (Hq)).real();
                    EK += (E * std::conj (Kq)).real(); EH += (E * std::conj (Hq)).real();
                    FK += (F * std::conj (Kq)).real(); FH += (F * std::conj (Hq)).real();
                    EKerr += std::norm (E - Kq); FHerr += std::norm (F - Hq);
                }
                // E ~ a K + c H  y  F ~ d H + g K
                const double det = KK * HH - KH * KH;
                if (det <= 1.0e-18 * (KK * HH + 1.0e-30))
                    continue;
                const double a = (EK * HH - EH * KH) / det, c = (EH * KK - EK * KH) / det;
                const double d = (FH * KK - FK * KH) / det, g = (FK * HH - FH * KH) / det;
                st.kk[(size_t) b] += KK;
                st.kKeep[(size_t) b] += a * KK;
                st.hatInKick[(size_t) b] += c * c * HH;
                st.kErr[(size_t) b] += EKerr;
                st.hh[(size_t) b] += HH;
                st.hKeep[(size_t) b] += d * HH;
                st.kickInHat[(size_t) b] += g * g * KK;
                st.hErr[(size_t) b] += FHerr;
            }
        }
    }

    juce::String separationLine (const SepStats& st)
    {
        auto db = [] (double a, double b) { return KickSnareStats::db (a, b); };
        juce::String s = "kick+hat " + juce::String (st.events) + " golpes, separados " + num (DetStats::pct (st.separated, st.events))
                       + " %  |  capa de kick: SDR " + num (db (st.kE, st.kErrE)) + " dB, ataque (10 ms) " + num (db (st.attE, st.attErr))
                       + " dB  |  capa de hat: SDR " + num (db (st.hE, st.hErrE)) + " dB  |  kick solo: SDR " + num (db (st.soloE, st.soloErr)) + " dB";
        s << "\n      banda             ";
        for (auto* nm : SepStats::names) s << juce::String (nm).paddedLeft (' ', 8);
        s << "\n      kick conservado dB";
        for (int b = 0; b < SepStats::numBands; ++b) s << num (20.0 * std::log10 (juce::jmax (1.0e-6, st.kKeep[(size_t) b] / juce::jmax (1.0e-30, st.kk[(size_t) b])))).paddedLeft (' ', 8);
        s << "\n      hat en el kick dB ";
        for (int b = 0; b < SepStats::numBands; ++b) s << num (-db (st.kk[(size_t) b], st.hatInKick[(size_t) b])).paddedLeft (' ', 8);
        s << "\n      SDR kick dB       ";
        for (int b = 0; b < SepStats::numBands; ++b) s << num (db (st.kk[(size_t) b], st.kErr[(size_t) b])).paddedLeft (' ', 8);
        s << "\n      hat conservado dB ";
        for (int b = 0; b < SepStats::numBands; ++b) s << num (20.0 * std::log10 (juce::jmax (1.0e-6, st.hKeep[(size_t) b] / juce::jmax (1.0e-30, st.hh[(size_t) b])))).paddedLeft (' ', 8);
        s << "\n      kick en el hat dB ";
        for (int b = 0; b < SepStats::numBands; ++b) s << num (-db (st.hh[(size_t) b], st.kickInHat[(size_t) b])).paddedLeft (' ', 8);
        s << "\n      SDR hat dB        ";
        for (int b = 0; b < SepStats::numBands; ++b) s << num (db (st.hh[(size_t) b], st.hErr[(size_t) b])).paddedLeft (' ', 8);
        return s;
    }


    //==============================================================================
    // Diagnostico por etapas (ronda 5): para cada golpe real, que vio el detector, que
    // trozo salio, que dijo la red, que decidio el grupo, que capas se buscaron, como se
    // separo y cuanto del otro instrumento queda en el audio. Sirve para saber en que
    // etapa empieza cada error, no solo si el resultado final esta mal.

    enum Fam { FamKick, FamSnare, FamHat, FamOther, NumFams };
    int famOf (DrumClass c)
    {
        switch (c)
        {
            case DrumClass::Kick: return FamKick;
            case DrumClass::Snare: case DrumClass::Clap: case DrumClass::Rim: return FamSnare;
            case DrumClass::ClosedHat: case DrumClass::OpenHat: case DrumClass::Shaker: return FamHat;
            default: return FamOther;
        }
    }
    const char* famName (int f) { return f == FamKick ? "kick" : f == FamSnare ? "caja" : f == FamHat ? "hat" : "otro"; }
    int famBits (Labels l)
    {
        int b = 0;
        for (int c = 0; c < numDrumClasses; ++c)
            if ((l >> c) & 1u) b |= 1 << famOf ((DrumClass) c);
        return b;
    }
    juce::String famSet (int b)
    {
        if (b == 0) return "nada";
        juce::String s;
        for (int f = 0; f < NumFams; ++f)
            if ((b >> f) & 1) s << (s.isEmpty() ? "" : "+") << famName (f);
        return s;
    }

    /** Energia de la capa de kick en un tramo, separada (minimos cuadrados por bandas) en
        kick real, hat real y resto; graves (< 2 kHz) y agudos (>= 2 kHz) por separado. */
    struct KickHatBands { double kkLo = 0, keepLo = 0, leakLo = 0, kkHi = 0, keepHi = 0, leakHi = 0, hhHi = 0, eeHi = 0; };
    KickHatBands kickHatBands (const juce::AudioBuffer<float>& stem, const std::vector<float>& K, const std::vector<float>& H,
                               juce::int64 from, juce::int64 to)
    {
        KickHatBands r;
        constexpr int order = 13, size = 1 << order;
        static juce::dsp::FFT fft (order);
        std::array<std::vector<float>, 3> spec;
        for (auto& v : spec) v.assign ((size_t) size * 2, 0.0f);
        const int len = (int) juce::jmin ((juce::int64) size, to - from);
        for (int j = 0; j < len; ++j)
        {
            const auto t = from + j;
            spec[0][(size_t) j] = t < stem.getNumSamples() ? stem.getSample (0, (int) t) : 0.0f;
            spec[1][(size_t) j] = t < (juce::int64) K.size() ? K[(size_t) t] : 0.0f;
            spec[2][(size_t) j] = t < (juce::int64) H.size() ? H[(size_t) t] : 0.0f;
        }
        for (auto& v : spec) fft.performRealOnlyForwardTransform (v.data(), true);
        const double edges[] = { 20.0, 60.0, 150.0, 500.0, 2000.0, 6000.0, 20000.0 };
        for (int b = 0; b < 6; ++b)
        {
            const int b0 = juce::jmax (1, (int) std::ceil (edges[b] * size / rate));
            const int b1 = juce::jmin (size / 2, (int) (edges[b + 1] * size / rate));
            double KK = 0, HH = 0, KH = 0, EK = 0, EH = 0, EE = 0;
            for (int q = b0; q <= b1; ++q)
            {
                const std::complex<double> E (spec[0][(size_t) (2 * q)], spec[0][(size_t) (2 * q + 1)]);
                const std::complex<double> Kq (spec[1][(size_t) (2 * q)], spec[1][(size_t) (2 * q + 1)]);
                const std::complex<double> Hq (spec[2][(size_t) (2 * q)], spec[2][(size_t) (2 * q + 1)]);
                KK += std::norm (Kq); HH += std::norm (Hq); KH += (Kq * std::conj (Hq)).real();
                EK += (E * std::conj (Kq)).real(); EH += (E * std::conj (Hq)).real(); EE += std::norm (E);
            }
            if (b >= 4) r.eeHi += EE;
            const double det = KK * HH - KH * KH;
            if (det <= 1.0e-18 * (KK * HH + 1.0e-30))
                continue;
            const double a = (EK * HH - EH * KH) / det, c = (EH * KK - EK * KH) / det;
            const bool hi = b >= 4;
            (hi ? r.kkHi : r.kkLo) += KK;
            (hi ? r.keepHi : r.keepLo) += a * KK;
            (hi ? r.leakHi : r.leakLo) += c * c * HH;
            if (hi) r.hhHi += HH;
        }
        return r;
    }

    struct DiagStats
    {
        // Matriz de confusion por golpe real: fila = lo que sonaba, columna = familias detectadas
        std::map<juce::String, std::map<juce::String, int>> confusion;

        // Kick + hat a la vez: por resultado
        struct Group { int n = 0; double hatDb = 0, netHat = 0, hp = 0, hpMatch = 0; int hpN = 0; KickHatBands b; int offsetN = 0; double offsetMs = 0;
                       double kickHfVsHat = 0, kickHfVsHatLate = 0; int kickHfN = 0; };
        std::map<juce::String, Group> kickHat;
        int kickTemplates = 0, kickTemplatesWithHat = 0, loops = 0;
        int hatTemplates = 0, hatTemplatesWithOther = 0;
        std::vector<float> resMatchKick, resMatchNoKick;   // kick = lo que no es el hat: parecido del resto con el kick
        std::map<juce::String, int> missedWhy;   // kick + hat sin hat: por que no se probo o no se acepto

        // Cajas suaves: en que etapa se pierden
        struct SoftRow { int n = 0, detector = 0, slice = 0, asSnare = 0, asHat = 0, asOther = 0;
                         int netSnare = 0, ownSnare = 0, groupHat = 0, inHatGroup = 0; double netSnareSum = 0, netHatSum = 0; };
        std::map<juce::String, SoftRow> soft;   // por nivel
        std::map<juce::String, int> softHatWhy;   // por que acabaron como hat
        std::map<juce::String, std::map<juce::String, int>> softMissedGhost;   // no vistas por el detector: que dijo la busqueda de fantasmas
        std::map<juce::String, std::map<juce::String, int>> softWhere;         // no vistas: dentro de que trozo quedo su audio
    };

    juce::String levelBin (float db)
    {
        return db > -6.0f ? "0/-6 dB" : db > -12.0f ? "-6/-12 dB" : db > -18.0f ? "-12/-18 dB" : db > -24.0f ? "-18/-24 dB" : "-24/-30 dB";
    }

    void addDiagnosis (DiagStats& st, const Loop& loop, const AnalysisResult& res, const AnalysisTrace& trace, float detectorSensitivity)
    {
        ++st.loops;
        const auto preds = predictions (loop, res.slices);
        const auto win = (juce::int64) (0.015 * rate);

        // Stem de kick renderizado como en el plugin
        Session s;
        s.recording = loop.rec;
        s.recording.layers = res.layers;
        s.slices = res.slices;
        s.pattern = PatternOps::makeOriginal (s.recording, s.slices);
        const auto kickStem = Exporter::render (s, Groove {}, (int) DrumClass::Kick);
        const auto itK = loop.tracks.find ((int) DrumClass::Kick);
        const auto itH = loop.tracks.find ((int) DrumClass::ClosedHat);

        std::vector<float> mono ((size_t) loop.rec.audio->getNumSamples());
        for (int i = 0; i < (int) mono.size(); ++i) mono[(size_t) i] = loop.rec.audio->getSample (0, i);
        const auto cand = OnsetDetector::detect (mono, rate, detectorSensitivity);

        auto traceAt = [&] (const Event& e) -> const SliceTrace*
        {
            const SliceTrace* best = nullptr;
            juce::int64 bestD = win;
            for (const auto& t : trace.slices)
            {
                const auto d = distanceTo (t.start + t.attack, e);
                if (d < bestD) { bestD = d; best = &t; }
            }
            return best;
        };

        // Plantillas de hat con otro instrumento real dentro
        for (const auto& t : trace.slices)
            if (t.separation.startsWith ("plantilla de Closed Hat"))
            {
                ++st.hatTemplates;
                for (const auto& e : loop.truth)
                    if (distanceTo (t.start + t.attack, e) < win && (e.families & ~(bit (DrumClass::ClosedHat))) != 0)
                        { ++st.hatTemplatesWithOther; break; }
            }

        // Plantillas de kick con un hat real dentro
        for (const auto& t : trace.slices)
            if (t.separation.startsWith ("plantilla de Kick"))
            {
                ++st.kickTemplates;
                for (const auto& e : loop.truth)
                    if (distanceTo (t.start + t.attack, e) < win && (e.families & (bit (DrumClass::ClosedHat) | bit (DrumClass::OpenHat))) != 0)
                        { ++st.kickTemplatesWithHat; break; }
            }

        // Kick = lo que no es el hat: parecido del resto con el kick, con y sin kick real
        for (const auto& t : trace.slices)
            if (t.residualMatch >= 0.0f)
            {
                bool kick = false;
                for (const auto& e : loop.truth)
                    kick = kick || (distanceTo (t.start + t.attack, e) < win && (e.families & bit (DrumClass::Kick)) != 0);
                (kick ? st.resMatchKick : st.resMatchNoKick).push_back (t.residualMatch);
            }

        for (size_t i = 0; i < loop.truth.size(); ++i)
        {
            const auto& e = loop.truth[i];
            const int trueF = famBits (e.families), predF = famBits (preds[i]);

            // Fila de la matriz: lo que sonaba (con el nivel de la caja si va sola)
            juce::String row = famSet (trueF);
            if (trueF == (1 << FamSnare))
                row << " (" << levelBin (e.gainDb[(size_t) DrumClass::Snare]) << ")";
            ++st.confusion[row][famSet (predF)];

            const auto* t = traceAt (e);

            // Caja sola (fantasmas incluidas): etapa a etapa
            if (trueF == (1 << FamSnare))
            {
                auto& r = st.soft[levelBin (e.gainDb[(size_t) DrumClass::Snare])];
                ++r.n;
                bool det = false;
                for (auto c : cand) det = det || distanceTo (c + (juce::int64) (0.001 * rate), e) < win;
                r.detector += det ? 1 : 0;
                r.slice += predF != 0 ? 1 : 0;
                if (! det)
                {
                    juce::String verdict = "ninguna busqueda la encontro";
                    for (const auto& gh : trace.ghosts)
                        if (distanceTo (gh.at + (juce::int64) (0.001 * rate), e) < win)
                            { verdict = gh.verdict; break; }
                    ++st.softMissedGhost[levelBin (e.gainDb[(size_t) DrumClass::Snare])][verdict];
                    // Su audio queda dentro del trozo que empezo antes
                    juce::String where = "ninguno";
                    for (const auto& sl : res.slices)
                        if (! sl.isLayer() && sl.start <= e.attack && e.attack < sl.start + sl.length)
                            where = famName (famOf (sl.cls));
                    ++st.softWhere[levelBin (e.gainDb[(size_t) DrumClass::Snare])][where];
                }
                const bool asSnare = (predF & (1 << FamSnare)) != 0, asHat = (predF & (1 << FamHat)) != 0;
                r.asSnare += asSnare ? 1 : 0;
                r.asHat += asHat && ! asSnare ? 1 : 0;
                r.asOther += predF != 0 && ! asSnare && ! asHat ? 1 : 0;
                if (t != nullptr)
                {
                    float netSnare = 0.0f, netHat = 0.0f;
                    for (auto c : { DrumClass::Snare, DrumClass::Clap, DrumClass::Rim }) netSnare = juce::jmax (netSnare, t->net[(size_t) c]);
                    for (auto c : { DrumClass::ClosedHat, DrumClass::OpenHat, DrumClass::Shaker }) netHat = juce::jmax (netHat, t->net[(size_t) c]);
                    r.netSnareSum += netSnare;
                    r.netHatSum += netHat;
                    r.netSnare += netSnare >= 0.5f ? 1 : 0;
                    r.ownSnare += famOf (t->own) == FamSnare ? 1 : 0;
                    r.inHatGroup += t->clusterSize >= 2 && famOf (t->clusterDecision) == FamHat ? 1 : 0;
                    if (asHat && ! asSnare)
                    {
                        juce::String why = t->why;
                        why << " | red sola: " << (famOf (t->own) == FamSnare ? "caja" : famName (famOf (t->own)))
                            << " | grupo de " << t->clusterSize << " (" << getClassName (t->clusterDecision) << ")";
                        ++st.softHatWhy[why];
                    }
                }
            }

            // Kick y hat a la vez (o casi): que paso y cuanto hat queda en el kick
            const auto kh = bit (DrumClass::Kick) | bit (DrumClass::ClosedHat);
            if ((e.families & kh) == kh && (e.families & ~kh) == 0 && itK != loop.tracks.end() && itH != loop.tracks.end())
            {
                juce::String outcome;
                const bool k = (predF & (1 << FamKick)) != 0, h = (predF & (1 << FamHat)) != 0;
                if (k && h)
                {
                    juce::String how = t != nullptr ? t->separation : juce::String();
                    outcome = how.contains ("LarsNet") ? "kick + hat separados (LarsNet)"
                            : how.contains ("con plantillas") ? "kick + hat separados (plantillas)" : "kick + hat (dos trozos)";
                }
                else if (k)
                {
                    outcome = "solo kick: el hat queda dentro del kick";
                    juce::String why = t == nullptr ? "sin trozo" : "trozo de " + getClassName (t->cls);
                    bool tested = false;
                    if (t != nullptr)
                        for (const auto& l : t->layers)
                            if (l.cls == DrumClass::ClosedHat || l.cls == DrumClass::Count)
                            {
                                tested = true;
                                why << " | " << l.why;
                                if (! l.why.startsWith ("no "))
                                    why << ": " << (l.match >= 0.8f ? "parecido >= 0,8, nivel bajo" : "parecido < 0,8");
                                break;
                            }
                    if (! tested) why << " | no se probo el hat (ninguna capa candidata)";
                    if (t != nullptr)
                    {
                        juce::String layers;
                        for (const auto& l : t->layers) if (l.added) layers << getClassName (l.cls) << " ";
                        if (layers.isNotEmpty()) why << " | capas: " << layers.trim();
                    }
                    ++st.missedWhy[why];
                }
                else if (h) outcome = "solo hat: el kick queda dentro del hat";
                else outcome = predF == 0 ? "nada" : "otro: " + famSet (predF);
                auto& g = st.kickHat[outcome];
                ++g.n;
                g.hatDb += e.hatDb;
                if (t != nullptr)
                {
                    g.netHat += t->net[(size_t) DrumClass::ClosedHat];
                    for (const auto& l : t->layers)
                        if (l.cls == DrumClass::ClosedHat && l.why.startsWith ("agudo"))
                        {
                            g.hp += l.value;
                            g.hpMatch += l.match;
                            ++g.hpN;
                        }
                }
                if (e.at[(size_t) DrumClass::Kick] >= 0 && e.at[(size_t) DrumClass::ClosedHat] >= 0)
                {
                    g.offsetMs += std::abs ((double) (e.at[(size_t) DrumClass::ClosedHat] - e.at[(size_t) DrumClass::Kick])) / rate * 1000.0;
                    ++g.offsetN;
                }
                const auto next = i + 1 < loop.truth.size() ? loop.truth[i + 1].attack : (juce::int64) kickStem.getNumSamples();
                const auto from = juce::jmax ((juce::int64) 0, e.attack - (juce::int64) (0.002 * rate));
                const auto to = juce::jmin ((juce::int64) kickStem.getNumSamples(), juce::jmin (e.attack + (juce::int64) (0.08 * rate), next - (juce::int64) (0.002 * rate)));
                if (to - from > (juce::int64) (0.01 * rate))
                {
                    // Agudos propios del kick (5-16 kHz) frente a los del hat, en los 25 ms del ataque
                    {
                        juce::IIRFilter hpK, hpH;
                        hpK.setCoefficients (juce::IIRCoefficients::makeHighPass (rate, 5000.0, 0.7071));
                        hpH.setCoefficients (juce::IIRCoefficients::makeHighPass (rate, 5000.0, 0.7071));
                        double eK = 0, eH = 0, lK = 0, lH = 0;
                        const auto end = juce::jmin (to, e.attack + (juce::int64) (0.045 * rate));
                        const auto early = e.attack + (juce::int64) (0.025 * rate), late = e.attack + (juce::int64) (0.015 * rate);
                        for (auto j = from; j < end; ++j)
                        {
                            const float k = hpK.processSingleSampleRaw (j < (juce::int64) itK->second.size() ? itK->second[(size_t) j] : 0.0f);
                            const float hh = hpH.processSingleSampleRaw (j < (juce::int64) itH->second.size() ? itH->second[(size_t) j] : 0.0f);
                            if (j < early) { eK += (double) k * k; eH += (double) hh * hh; }
                            if (j >= late) { lK += (double) k * k; lH += (double) hh * hh; }
                        }
                        g.kickHfVsHat += KickSnareStats::db (eK, eH);
                        g.kickHfVsHatLate += KickSnareStats::db (lK, lH);
                        ++g.kickHfN;
                    }
                    const auto b = kickHatBands (kickStem, itK->second, itH->second, from, to);
                    g.b.kkLo += b.kkLo; g.b.keepLo += b.keepLo; g.b.leakLo += b.leakLo;
                    g.b.kkHi += b.kkHi; g.b.keepHi += b.keepHi; g.b.leakHi += b.leakHi; g.b.hhHi += b.hhHi; g.b.eeHi += b.eeHi;
                }
            }
        }
    }

    juce::String diagnosisReport (const DiagStats& st, const juce::String& title)
    {
        auto db = [] (double a, double b) { return KickSnareStats::db (a, b); };
        juce::String s;
        s << "#### " << title << "\n\n";

        // Matriz de confusion
        std::set<juce::String> cols;
        for (const auto& [row, m] : st.confusion)
            for (const auto& [c, n] : m) cols.insert (c);
        s << "Matriz de confusion (golpes reales; filas: lo que sonaba; columnas: lo que detecto el plugin en ese sitio, % de la fila):\n\n| Sonaba | Golpes |";
        for (const auto& c : cols) s << " " << c << " |";
        s << "\n|---|---|";
        for (size_t k = 0; k < cols.size(); ++k) s << "---|";
        s << "\n";
        for (const auto& [row, m] : st.confusion)
        {
            int n = 0;
            for (const auto& [c, k] : m) n += k;
            s << "| " << row << " | " << n << " |";
            for (const auto& c : cols)
            {
                const auto it = m.find (c);
                const int k = it != m.end() ? it->second : 0;
                s << " " << (k > 0 ? num (100.0 * k / n) + " %" : juce::String ("")) << " |";
            }
            s << "\n";
        }

        if (! st.soft.empty())
        {
            s << "\nCajas solas por nivel (frente al kick), etapa a etapa:\n\n| Nivel | Golpes | Las ve el detector | Hay trozo | Salen como caja | Salen como hat | Otra cosa | La red les da caja >= 0,5 | Red: caja / hat (media) | Su golpe solo diria caja | En un grupo que decide hat |\n|---|---|---|---|---|---|---|---|---|---|---|\n";
            for (const auto& [lvl, r] : st.soft)
            {
                const double n = juce::jmax (1, r.n);
                s << "| " << lvl << " | " << r.n << " | " << num (100.0 * r.detector / n) << " % | " << num (100.0 * r.slice / n) << " % | "
                  << num (100.0 * r.asSnare / n) << " % | " << num (100.0 * r.asHat / n) << " % | " << num (100.0 * r.asOther / n) << " % | "
                  << num (100.0 * r.netSnare / n) << " % | " << num (r.netSnareSum / n, 2) << " / " << num (r.netHatSum / n, 2) << " | "
                  << num (100.0 * r.ownSnare / n) << " % | " << num (100.0 * r.inHatGroup / n) << " % |\n";
            }
            if (! st.softMissedGhost.empty())
            {
                s << "\nCajas solas que el detector no vio: que dijo la busqueda de notas fantasma, y en que carril quedo su audio:\n\n";
                for (const auto& [lvl, m] : st.softMissedGhost)
                {
                    s << "- " << lvl << ":";
                    for (const auto& [v, n] : m) s << " " << v << " " << n << ";";
                    s << "  audio dentro de un trozo de:";
                    if (auto it = st.softWhere.find (lvl); it != st.softWhere.end())
                        for (const auto& [w, n] : it->second) s << " " << w << " " << n << ";";
                    s << "\n";
                }
            }
            if (! st.softHatWhy.empty())
            {
                s << "\nCajas solas que acabaron como hat, por que:\n\n";
                for (const auto& [why, n] : st.softHatWhy) s << "- " << n << " x " << why << "\n";
            }
        }

        if (! st.kickHat.empty())
        {
            s << "\nKick y hat a la vez, por resultado (capa de kick frente al kick real, en dB). «Hat que queda en el kick»: parte del hat real que acaba en el carril del kick (0 dB = todo):\n\n| Resultado | Golpes | Hat (dB frente al kick) | Agudos del kick frente a los del hat (5-16 kHz): 0-25 ms / 15-45 ms | Desfase kick-hat (ms) | Red: hat en el trozo | Agudo sobre grave: nivel / parecido | Hat que queda en el kick (agudos) | Hat en el kick frente al kick (agudos) | Kick conservado, agudos | Kick conservado, graves | Energia aguda de la capa / del kick real |\n|---|---|---|---|---|---|---|---|---|---|---|---|\n";
            for (const auto& [o, g] : st.kickHat)
            {
                const double n = juce::jmax (1, g.n);
                s << "| " << o << " | " << g.n << " | " << num (g.hatDb / n) << " | " << (g.kickHfN > 0 ? num (g.kickHfVsHat / g.kickHfN) + " / " + num (g.kickHfVsHatLate / g.kickHfN) : juce::String ("-")) << " | "
                  << (g.offsetN > 0 ? num (g.offsetMs / g.offsetN) : juce::String ("-")) << " | "
                  << num (g.netHat / n, 2) << " | " << (g.hpN > 0 ? num (g.hp / g.hpN, 2) + " / " + num (g.hpMatch / g.hpN, 2) : juce::String ("-")) << " | "
                  << num (-db (g.b.hhHi, g.b.leakHi)) << " | " << num (-db (g.b.kkHi, g.b.leakHi)) << " | "
                  << num (20.0 * std::log10 (juce::jmax (1.0e-6, g.b.keepHi / juce::jmax (1.0e-30, g.b.kkHi)))) << " | "
                  << num (20.0 * std::log10 (juce::jmax (1.0e-6, g.b.keepLo / juce::jmax (1.0e-30, g.b.kkLo)))) << " | "
                  << num (db (g.b.eeHi, g.b.kkHi)) << " |\n";
            }
            s << "\nPlantillas de kick (golpes «limpios» que se usan para separar): " << st.kickTemplates << ", de ellas con un hat real dentro: "
              << st.kickTemplatesWithHat << " (" << num (DetStats::pct (st.kickTemplatesWithHat, st.kickTemplates)) << " %)\n";
            s << "Plantillas de hat: " << st.hatTemplates << ", de ellas con otro instrumento real dentro: " << st.hatTemplatesWithOther
              << " (" << num (DetStats::pct (st.hatTemplatesWithOther, st.hatTemplates)) << " %)\n";
            auto spread = [] (std::vector<float> v)
            {
                if (v.empty()) return juce::String ("-");
                std::sort (v.begin(), v.end());
                auto q = [&] (double p) { return num (v[(size_t) std::lround (p * (double) (v.size() - 1))], 2); };
                return juce::String ((int) v.size()) + " golpes: min " + q (0.0) + ", p5 " + q (0.05) + ", mediana " + q (0.5) + ", max " + q (1.0);
            };
            s << "Kick = todo lo que no es el hat, parecido del resto con el kick (por debajo de 5 kHz): con kick real "
              << spread (st.resMatchKick) << "  |  sin kick real " << spread (st.resMatchNoKick) << "\n";
            if (! st.missedWhy.empty())
            {
                s << "\nKick + hat sin hat detectado, por que:\n\n";
                for (const auto& [why, n] : st.missedWhy) s << "- " << n << " x " << why << "\n";
            }
        }
        return s + "\n";
    }


    //==============================================================================
    // Separacion con la respuesta correcta ("oraculo"): a cada golpe de kick + hat se le
    // dice que lleva kick y hat, y se separa con distintas plantillas del kick (o con
    // LarsNet). Asi se mide la etapa de separacion sola, sin los errores de deteccion.

    struct OracleStats
    {
        std::map<juce::String, KickHatBands> bands;
        std::map<juce::String, int> events;
        // Deteccion: valor de cada criterio en golpes de kick con hat (true) y sin hat (false)
        std::map<juce::String, std::vector<std::pair<float, bool>>> detect;
    };

    /** Area bajo la curva ROC: probabilidad de que un golpe con hat puntue mas que uno sin hat. */
    double auc (std::vector<std::pair<float, bool>> v)
    {
        std::sort (v.begin(), v.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
        double pos = 0, neg = 0, rankSum = 0;
        for (size_t i = 0; i < v.size();)
        {
            size_t j = i;
            while (j < v.size() && v[j].first == v[i].first) ++j;
            const double rank = (i + j + 1) / 2.0;   // rango medio (empates)
            for (size_t k = i; k < j; ++k)
                if (v[k].second) { rankSum += rank; ++pos; } else ++neg;
            i = j;
        }
        if (pos == 0 || neg == 0) return 0.5;
        return (rankSum - pos * (pos + 1) / 2.0) / (pos * neg);
    }

    /** Aciertos con el mejor umbral (para dar una idea en %): con hat detectados y sin hat sin falsos. */
    std::pair<double, double> bestOperating (std::vector<std::pair<float, bool>> v)
    {
        double bestScore = -1, tpr = 0, fpr = 0;
        std::set<float> thresholds;
        for (const auto& p : v) thresholds.insert (p.first);
        for (float t : thresholds)
        {
            double tp = 0, fp = 0, pos = 0, neg = 0;
            for (const auto& [x, y] : v)
            {
                if (y) { ++pos; tp += x >= t ? 1 : 0; } else { ++neg; fp += x >= t ? 1 : 0; }
            }
            const double a = pos > 0 ? tp / pos : 0, b = neg > 0 ? fp / neg : 0;
            if (b <= 0.05 && a > bestScore) { bestScore = a; tpr = a; fpr = b; }
        }
        return { tpr, fpr };
    }

    void addOracle (OracleStats& st, const Loop& loop, bool withLarsNet)
    {
        const auto itK = loop.tracks.find ((int) DrumClass::Kick);
        const auto itH = loop.tracks.find ((int) DrumClass::ClosedHat);
        if (itK == loop.tracks.end() || itH == loop.tracks.end())
            return;
        const auto& mix = *loop.rec.audio;
        const auto pre = (juce::int64) (0.001 * rate);
        const Labels k = bit (DrumClass::Kick), h = bit (DrumClass::ClosedHat);
        const int len0 = mix.getNumSamples();

        // La mezcla y, detras, la pista del kick sola: las plantillas salen de la mezcla y cada
        // criterio de deteccion se mide en el golpe (con hat) y en el mismo kick sin el hat.
        juce::AudioBuffer<float> audio (1, 2 * len0);
        audio.clear();
        audio.copyFrom (0, 0, mix, 0, 0, len0);
        for (int j = 0; j < len0 && j < (int) itK->second.size(); ++j)
            audio.setSample (0, len0 + j, itK->second[(size_t) j]);

        // Plantillas: hat de los hats solos; kick de los kicks solos (limpio), de todos los
        // kicks (como si no se supiera cuales llevan hat) o robusta (percentil, todos).
        LayerSeparator clean (audio, rate), contaminated (audio, rate), robust (audio, rate);
        int cleanKicks = 0;
        for (size_t i = 0; i < loop.truth.size(); ++i)
        {
            const auto& e = loop.truth[i];
            const auto next = i + 1 < loop.truth.size() ? loop.truth[i + 1].attack : (juce::int64) len0;
            const auto start = e.attack - pre, length = next - start;
            if (length < (juce::int64) (0.05 * rate))
                continue;
            if (e.families == h)
                for (auto* s : { &clean, &contaminated, &robust })
                    s->addTemplate (DrumClass::ClosedHat, start, length);
            if (e.families == k)
            {
                clean.addTemplate (DrumClass::Kick, start, length);
                ++cleanKicks;
            }
            if ((e.families & k) != 0 && (e.families & ~(k | h)) == 0)
            {
                contaminated.addTemplate (DrumClass::Kick, start, length);
                robust.addBodyHit (DrumClass::Kick, start, length);
            }
        }
        robust.buildBodyTemplate (DrumClass::Kick);

        StemSeparator::Stems stems;
        const bool haveStems = withLarsNet && StemSeparator::separate (mix, rate, stems);

        const int n = len0;
        for (size_t i = 0; i < loop.truth.size(); ++i)
        {
            const auto& e = loop.truth[i];
            // Deteccion: cada kick + hat (con hat) y el mismo kick en la pista sola (sin hat)
            if (e.families == (k | h) && e.attack - pre >= 0)
                for (const bool withHat : { true, false })
            {
                const auto st0 = e.attack - pre + (withHat ? 0 : (juce::int64) len0);
                if (contaminated.hasTemplate (DrumClass::ClosedHat))
                {
                    const auto a = contaminated.highPresence (st0, DrumClass::ClosedHat);
                    st.detect["actual: agudo frente a la plantilla del hat (nivel)"].push_back ({ a.level, withHat });
                    st.detect["actual: agudo frente a la plantilla del hat (parecido)"].push_back ({ a.match, withHat });
                    st.detect["actual: nivel si parecido >= 0,8"].push_back ({ a.match >= 0.8f ? a.level : 0.0f, withHat });
                }
                if (robust.hasBodyTemplate (DrumClass::Kick) && robust.hasTemplate (DrumClass::ClosedHat))
                {
                    const auto p = robust.presence (st0, (juce::int64) (0.05 * rate), { DrumClass::Kick, DrumClass::ClosedHat });
                    st.detect["ajuste conjunto kick robusto + hat (presencia)"].push_back ({ p.size() == 2 ? p[1] : 0.0f, withHat });
                }
                if (cleanKicks > 0 && clean.hasTemplate (DrumClass::ClosedHat))
                {
                    const auto p = clean.presence (st0, (juce::int64) (0.05 * rate), { DrumClass::Kick, DrumClass::ClosedHat });
                    st.detect["ajuste conjunto kick limpio + hat (solo loops con kicks solos)"].push_back ({ p.size() == 2 ? p[1] : 0.0f, withHat });
                }
            }

            if (e.families != (k | h))
                continue;
            const auto next = i + 1 < loop.truth.size() ? loop.truth[i + 1].attack : (juce::int64) n;
            const auto start = e.attack - pre;
            const auto span = (int) juce::jmin ((juce::int64) n - start, next - start);
            const auto from = juce::jmax ((juce::int64) 0, e.attack - (juce::int64) (0.002 * rate));
            const auto to = juce::jmin ((juce::int64) n, juce::jmin (e.attack + (juce::int64) (0.08 * rate), next - (juce::int64) (0.002 * rate)));
            if (start < 0 || span < (int) (0.02 * rate) || to - from < (juce::int64) (0.01 * rate))
                continue;

            auto measure = [&] (const juce::String& name, const juce::AudioBuffer<float>& layer, juce::int64 layerStart)
            {
                juce::AudioBuffer<float> full (1, n);
                full.clear();
                const int len = juce::jmin (layer.getNumSamples(), n - (int) layerStart);
                if (len > 0)
                    full.copyFrom (0, (int) layerStart, layer, 0, 0, len);
                const auto b = kickHatBands (full, itK->second, itH->second, from, to);
                auto& acc = st.bands[name];
                acc.kkLo += b.kkLo; acc.keepLo += b.keepLo; acc.leakLo += b.leakLo;
                acc.kkHi += b.kkHi; acc.keepHi += b.keepHi; acc.leakHi += b.leakHi; acc.hhHi += b.hhHi;
                ++st.events[name];
            };

            // Sin separar (el golpe entero en el kick): referencia del peor caso
            {
                juce::AudioBuffer<float> whole (1, span);
                whole.copyFrom (0, 0, mix, 0, (int) start, span);
                measure ("sin separar", whole, start);
            }
            const std::vector<DrumClass> classes { DrumClass::Kick, DrumClass::ClosedHat };
            if (cleanKicks > 0 && clean.hasTemplate (DrumClass::ClosedHat))
                if (auto parts = clean.separate (start, span, classes); parts.size() == 2)
                    measure ("plantilla de kicks solos (limpia)", parts[0].audio, start);
            if (contaminated.hasTemplate (DrumClass::Kick) && contaminated.hasTemplate (DrumClass::ClosedHat))
                if (auto parts = contaminated.separate (start, span, classes); parts.size() == 2)
                    measure ("plantilla de todos los kicks (con hat)", parts[0].audio, start);
            if (robust.hasBodyTemplate (DrumClass::Kick) && robust.hasTemplate (DrumClass::ClosedHat))
                if (auto parts = robust.separate (start, span, classes); parts.size() == 2)
                    measure ("plantilla robusta (percentil)", parts[0].audio, start);
            {
                // Kick sin plantilla: hat ajustado en 5-16 kHz y el kick es lo que sobra
                LayerSeparator residual (audio, rate);
                for (size_t j = 0; j < loop.truth.size(); ++j)
                    if (loop.truth[j].families == h)
                    {
                        const auto nx = j + 1 < loop.truth.size() ? loop.truth[j + 1].attack : (juce::int64) n;
                        residual.addTemplate (DrumClass::ClosedHat, loop.truth[j].attack - pre, nx - loop.truth[j].attack + pre);
                    }
                if (residual.hasTemplate (DrumClass::ClosedHat))
                    if (auto parts = residual.separate (start, span, classes); parts.size() == 2)
                        measure ("kick sin plantilla (lo que no es hat)", parts[0].audio, start);
            }
            if (haveStems)
            {
                juce::AudioBuffer<float> kickStem (1, span);
                kickStem.copyFrom (0, 0, *stems[StemSeparator::Kick], 0, (int) start, span);
                measure ("LarsNet: pista de kick", kickStem, start);
                juce::AudioBuffer<float> minusHat (1, span);
                for (int j = 0; j < span; ++j)
                    minusHat.setSample (0, j, mix.getSample (0, (int) start + j) - stems[StemSeparator::HiHat]->getSample (0, (int) start + j));
                measure ("LarsNet: golpe menos pista de hat", minusHat, start);
            }
        }
    }

    juce::String oracleReport (const OracleStats& st, const juce::String& title)
    {
        auto db = [] (double a, double b) { return KickSnareStats::db (a, b); };
        juce::String s;
        s << "#### " << title << "\n\n| Separacion (sabiendo que hay kick y hat) | Golpes | Hat que queda en el kick (agudos) | Kick conservado, agudos | Kick conservado, graves | Hat en el kick, graves |\n|---|---|---|---|---|---|\n";
        for (const auto& [name, b] : st.bands)
            s << "| " << name << " | " << st.events.at (name) << " | " << num (-db (b.hhHi, b.leakHi)) << " | "
              << num (20.0 * std::log10 (juce::jmax (1.0e-6, b.keepHi / juce::jmax (1.0e-30, b.kkHi)))) << " | "
              << num (20.0 * std::log10 (juce::jmax (1.0e-6, b.keepLo / juce::jmax (1.0e-30, b.kkLo)))) << " | "
              << num (-db (b.kkLo, b.leakLo)) << " |\n";
        if (! st.detect.empty())
        {
            s << "\n| Criterio para ver un hat debajo de un kick | Kicks con hat / sin hat | AUC (1 = perfecto, 0,5 = azar) | Hats vistos con <= 5 % de falsos |\n|---|---|---|---|\n";
            for (const auto& [name, v] : st.detect)
            {
                int pos = 0;
                for (const auto& p : v) pos += p.second ? 1 : 0;
                const auto [tpr, fpr] = bestOperating (v);
                s << "| " << name << " | " << pos << " / " << (int) v.size() - pos << " | " << num (auc (v), 3) << " | "
                  << num (100.0 * tpr) << " % (falsos " << num (100.0 * fpr) << " %) |\n";
            }
        }
        return s + "\n";
    }

    //==============================================================================
    // Fills frente a fills reales (Groove MIDI Dataset, partes de prueba y validacion)

    /** Rasgos de un fill de un compas (posiciones en 1/24 de negra, 0..95). */
    std::vector<float> fillFeatures (const std::vector<gmd::Hit>& hits)
    {
        auto group = [] (char line) { return line == 'K' ? 0 : (line == 'S' || line == 'I') ? 1 : line == 'T' ? 2 : (line == 'H' || line == 'O') ? 3 : 4; };
        std::vector<float> f (20 + 9, 0.0f);
        int triplets = 0, fusas = 0, accents = 0, ghosts = 0, snare = 0, lastBeat = 0;
        std::set<int> groups;
        int tomPairs = 0, tomDown = 0;
        char prevTom = 0;
        for (const auto& h : hits)
        {
            const int beat = juce::jlimit (0, 3, h.pos / 24);
            f[(size_t) (beat * 5 + group (h.line))] += 1.0f / 4.0f;
            groups.insert (group (h.line));
            triplets += (h.pos % 6 != 0 && h.pos % 4 == 0) ? 1 : 0;
            fusas += (h.pos % 6 != 0 && h.pos % 3 == 0) ? 1 : 0;
            accents += h.level == 2 ? 1 : 0;
            ghosts += h.level == 0 ? 1 : 0;
            snare += group (h.line) == 1 ? 1 : 0;
            lastBeat += beat == 3 ? 1 : 0;
            if (h.line == 'T' && h.pitch != 0)
            {
                if (prevTom != 0) { ++tomPairs; tomDown += (h.pitch == prevTom || (prevTom == 'h') || (prevTom == 'm' && h.pitch == 'l')) ? 1 : 0; }
                prevTom = h.pitch;
            }
        }
        const float n = (float) juce::jmax ((size_t) 1, hits.size());
        f[20] = 2.0f * triplets / n;
        f[21] = 2.0f * fusas / n;
        f[22] = 2.0f * accents / n;
        f[23] = 2.0f * ghosts / n;
        f[24] = 2.0f * snare / n;
        f[25] = (float) groups.size() / 2.5f;
        f[26] = tomPairs > 0 ? 2.0f * tomDown / tomPairs : 1.0f;
        f[27] = lastBeat / 4.0f;
        f[28] = n / 12.0f;
        return f;
    }

    /** El fill que genero el dado (ultimo compas), en el mismo formato que los reales. */
    std::vector<gmd::Hit> fillFromPattern (const Session& s, const Pattern& p, double zoneStart)
    {
        // Tono de los toms: por su frecuencia entre los toms de la sesion
        std::vector<float> tomPitches;
        for (const auto& sl : s.slices)
            if (getRole (sl.cls) == Role::Tom) tomPitches.push_back (sl.pitchHz);
        std::sort (tomPitches.begin(), tomPitches.end());

        std::vector<gmd::Hit> out;
        for (const auto& h : p.hits)
        {
            if (h.ppq < zoneStart - 1.0e-6 || h.ppq >= zoneStart + 4.0 - 1.0e-6 || ! juce::isPositiveAndBelow (h.sliceIndex, (int) s.slices.size()))
                continue;
            const auto& sl = s.slices[(size_t) h.sliceIndex];
            gmd::Hit g;
            g.pos = juce::jlimit (0, 95, (int) std::lround ((h.ppq - zoneStart) * 24.0));
            switch (getRole (sl.cls))
            {
                case Role::Kick:      g.line = 'K'; break;
                case Role::Back:      g.line = sl.cls == DrumClass::Rim ? 'I' : 'S'; break;
                case Role::HatClosed: g.line = 'H'; break;
                case Role::HatOpen:   g.line = 'O'; break;
                case Role::Cymbal:    g.line = sl.cls == DrumClass::Crash ? 'Y' : 'R'; break;
                default:              g.line = 'T'; break;
            }
            if (g.line == 'T' && ! tomPitches.empty())
            {
                const auto rank = (float) (std::lower_bound (tomPitches.begin(), tomPitches.end(), sl.pitchHz) - tomPitches.begin()) / (float) tomPitches.size();
                g.pitch = rank >= 0.66f ? 'h' : rank >= 0.33f ? 'm' : 'l';
            }
            const float level = h.gain * (float) sl.velocity / 127.0f;
            g.level = level >= 0.85f ? 2 : level < 0.45f ? 0 : 1;
            out.push_back (g);
        }
        std::sort (out.begin(), out.end(), [] (const gmd::Hit& a, const gmd::Hit& b) { return a.pos < b.pos; });
        return out;
    }

    /** Familia del dataset que deberia parecerse a cada genero (vacia: sin datos reales). */
    /** Familias que se parecen tanto que no se distinguen por sus fills se juntan. */
    juce::String coarseFamily (const juce::String& f)
    {
        if (f == "punk" || f == "country") return "rock";
        if (f == "soul" || f == "gospel") return "funk";
        return f;
    }

    juce::String expectedFamily (StyleId s)
    {
        switch (s)
        {
            case StyleId::Rock: case StyleId::Indie: case StyleId::Metal: case StyleId::Punk: return "rock";
            case StyleId::Pop: case StyleId::Disco: case StyleId::Funk: case StyleId::Afrobeat: case StyleId::Blues: return "funk";
            case StyleId::HipHop: return "hiphop";
            case StyleId::Jazz: return "jazz";
            case StyleId::Reggae: case StyleId::Dancehall: return "reggae";
            case StyleId::Salsa: case StyleId::ChaChaCha: case StyleId::BossaNova: case StyleId::Samba: case StyleId::Bolero: return "latin";
            default: return {};
        }
    }

    bool isSnareRoll (const std::vector<gmd::Hit>& hits)
    {
        int snare = 0, run = 0, best = 0, last = -100;
        for (const auto& h : hits)
            if (h.line == 'S')
            {
                ++snare;
                run = h.pos - last <= 6 ? run + 1 : 1;
                best = juce::jmax (best, run);
                last = h.pos;
            }
        return hits.size() >= 6 && snare >= 0.7 * (double) hits.size() && best >= 6;
    }

    void auditFills (const juce::File& gmdRoot, juce::String& md)
    {
        const auto all = gmd::load (gmdRoot);
        std::vector<std::pair<std::vector<float>, juce::String>> eval;
        int train = 0;
        for (const auto& f : all)
            if (f.split == "train") ++train;
            else eval.push_back ({ fillFeatures (f.hits), coarseFamily (f.family) });
        if (eval.empty())
        {
            std::cout << "  fills: no se encontro el Groove MIDI Dataset en " << gmdRoot.getFullPathName() << "\n";
            return;
        }

        // Estandarizar con los fills reales de evaluacion
        const size_t dims = eval.front().first.size();
        std::vector<float> mean (dims, 0.0f), sd (dims, 0.0f);
        for (const auto& [v, fam] : eval) for (size_t d = 0; d < dims; ++d) mean[d] += v[d] / (float) eval.size();
        for (const auto& [v, fam] : eval) for (size_t d = 0; d < dims; ++d) sd[d] += (v[d] - mean[d]) * (v[d] - mean[d]) / (float) eval.size();
        for (auto& x : sd) x = std::sqrt (x) + 0.05f;
        auto dist = [&] (const std::vector<float>& a, const std::vector<float>& b)
        {
            double s = 0;
            for (size_t d = 0; d < dims; ++d) { const double x = (a[d] - b[d]) / sd[d]; s += x * x; }
            return std::sqrt (s);
        };
        auto classify = [&] (const std::vector<float>& v, int skip = -1)
        {
            std::vector<std::pair<double, int>> nn;
            for (int i = 0; i < (int) eval.size(); ++i) if (i != skip) nn.push_back ({ dist (v, eval[(size_t) i].first), i });
            std::partial_sort (nn.begin(), nn.begin() + 5, nn.end());
            std::map<juce::String, double> votes;
            for (int k = 0; k < 5; ++k) votes[eval[(size_t) nn[(size_t) k].second].second] += 1.0 / (1.0 + nn[(size_t) k].first);
            return std::max_element (votes.begin(), votes.end(), [] (auto& a, auto& b) { return a.second < b.second; })->first;
        };

        // Techo del metodo: fills reales clasificados con los demas reales. Y lo cerca que
        // esta un fill real de otro real (el 75 % de los reales esta a esta distancia o menos).
        int ok = 0;
        std::map<juce::String, std::pair<int, int>> okFamily;   // reconocidos, total
        std::vector<double> realNearest;
        for (int i = 0; i < (int) eval.size(); ++i)
        {
            const bool right = classify (eval[(size_t) i].first, i) == eval[(size_t) i].second;
            ok += right ? 1 : 0;
            okFamily[eval[(size_t) i].second].first += right ? 1 : 0;
            ++okFamily[eval[(size_t) i].second].second;
            double best = 1.0e9;
            for (int j = 0; j < (int) eval.size(); ++j) if (j != i) best = juce::jmin (best, dist (eval[(size_t) i].first, eval[(size_t) j].first));
            realNearest.push_back (best);
        }
        std::sort (realNearest.begin(), realNearest.end());
        const double realLike = realNearest[(size_t) (0.75 * (double) (realNearest.size() - 1))];
        std::cout << "  fills reales: " << train << " de entrenamiento, " << eval.size() << " de evaluacion; un fill real se reconoce por su estilo en el "
                  << num (100.0 * ok / (double) eval.size()) << " % de los casos (techo del metodo)\n";
        juce::String perFamily;
        for (const auto& [fam, c] : okFamily)
            perFamily << (perFamily.isEmpty() ? "" : ", ") << fam << " " << num (DetStats::pct (c.first, c.second)) << " % (" << c.second << ")";
        std::cout << "    techo por familia (fills reales de evaluacion): " << perFamily << "\n";
        md << "### Fills frente a fills reales\n\nFills reales del Groove MIDI Dataset (partes de prueba y validacion, " << (int) eval.size()
           << "). Familias: rock (con punk y country), funk (con soul, gospel y New Orleans), hip hop, jazz, latino, reggae. Un fill real se reconoce por su estilo en el " << num (100.0 * ok / (double) eval.size()) << " % de los casos (techo del metodo; por familia: " << perFamily << "); 'parece un fill real' = esta tan cerca de algun fill real como el 75 % de los reales entre si.\n\n"
           << "| Genero | Familia real | Reconocido como su estilo | Parece un fill real | Distancia al fill real mas cercano de su estilo | Fills distintos | Redobles de caja |\n|---|---|---|---|---|---|---|\n";

        const auto s = generatorSession();
        double sumAcc = 0, sumDist = 0, sumRoll = 0, sumLike = 0;
        int nGenres = 0;
        for (int st = 1; st < (int) StyleId::Count; ++st)
        {
            const auto fam = expectedFamily ((StyleId) st);
            if (fam.isEmpty()) continue;
            GeneratorSettings set;
            set.style = (StyleId) st;
            set.mode = GenMode::Fill;
            set.fillLength = FillLength::OneBar;
            int right = 0, total = 0, rolls = 0, likeReal = 0;
            double nearest = 0;
            std::set<std::vector<std::pair<int, char>>> distinct;
            for (float in : { 0.3f, 0.6f, 0.9f })
            {
                set.intensity = in;
                std::vector<Pattern> recent;
                for (int k = 0; k < 16; ++k)
                {
                    const auto p = roll (s, s.pattern, set, (juce::uint32) (700 + k + (int) (in * 100)), recent);
                    const auto hits = fillFromPattern (s, p, 12.0);
                    if (hits.empty()) continue;
                    const auto v = fillFeatures (hits);
                    right += classify (v) == fam ? 1 : 0;
                    double best = 1.0e9, any = 1.0e9;
                    for (const auto& [e, f] : eval)
                    {
                        const double d = dist (v, e);
                        any = juce::jmin (any, d);
                        if (f == fam) best = juce::jmin (best, d);
                    }
                    nearest += best;
                    likeReal += any <= realLike ? 1 : 0;
                    rolls += isSnareRoll (hits) ? 1 : 0;
                    std::vector<std::pair<int, char>> sig;
                    for (const auto& h : hits) sig.push_back ({ h.pos, h.line });
                    distinct.insert (sig);
                    ++total;
                }
            }
            const double acc = DetStats::pct (right, total), d = nearest / juce::jmax (1, total), roll = DetStats::pct (rolls, total), like = DetStats::pct (likeReal, total);
            sumAcc += acc; sumDist += d; sumRoll += roll; sumLike += like; ++nGenres;
            std::cout << "    " << juce::String (getStyleName ((StyleId) st)).paddedRight (' ', 22) << " como " << fam.paddedRight (' ', 7)
                      << num (acc).paddedLeft (' ', 5) << " %   parece real " << num (like).paddedLeft (' ', 5) << " %   distancia " << num (d, 2)
                      << "   distintos " << (int) distinct.size() << "/" << total << "   redobles de caja " << num (roll) << " %\n";
            md << "| " << getStyleName ((StyleId) st) << " | " << fam << " | " << num (acc) << " % | " << num (like) << " % | " << num (d, 2) << " | "
               << (int) distinct.size() << " / " << total << " | " << num (roll) << " % |\n";
        }
        const auto line = "fills (medias): reconocidos como su estilo " + num (sumAcc / juce::jmax (1, nGenres)) + " %, parecen fills reales "
                        + num (sumLike / juce::jmax (1, nGenres)) + " %, distancia al fill real mas cercano de su estilo "
                        + num (sumDist / juce::jmax (1, nGenres), 2) + ", redobles de caja " + num (sumRoll / juce::jmax (1, nGenres)) + " %";
        std::cout << "  " << line << "\n";
        md << "\n**" << line << "**\n\n";
    }

    //==============================================================================
    // Se distinguen lo generado y lo real? Prueba de dos muestras con vecinos: se mezclan
    // los dos grupos y cada uno se adivina por sus 5 vecinos mas cercanos (sin el mismo).
    // 50 % = no se distinguen (lo generado se parece a lo real en conjunto, tambien en su
    // variedad); 100 % = se distinguen siempre. Y la variedad: distancia media entre dos
    // generados frente a la de dos reales (1 = la misma variedad).
    template <typename Dist>
    std::pair<double, double> twoSample (const std::vector<std::vector<float>>& gen, const std::vector<std::vector<float>>& real, Dist dist)
    {
        if (gen.size() < 6 || real.size() < 6)
            return { 0.0, 0.0 };
        std::vector<std::pair<const std::vector<float>*, bool>> all;
        for (const auto& g : gen) all.push_back ({ &g, true });
        for (size_t i = 0; i < real.size() && i < gen.size() * 2; ++i) all.push_back ({ &real[i], false });
        int right = 0;
        for (size_t i = 0; i < all.size(); ++i)
        {
            std::vector<std::pair<double, bool>> nn;
            for (size_t j = 0; j < all.size(); ++j)
                if (j != i) nn.push_back ({ dist (*all[i].first, *all[j].first), all[j].second });
            std::partial_sort (nn.begin(), nn.begin() + 5, nn.end());
            int votesGen = 0;
            for (int k = 0; k < 5; ++k) votesGen += nn[(size_t) k].second ? 1 : 0;
            right += (votesGen >= 3) == all[i].second ? 1 : 0;
        }
        auto spread = [&] (const std::vector<std::vector<float>>& v)
        {
            double s = 0;
            int n = 0;
            for (size_t i = 0; i < v.size() && i < 96; ++i)
                for (size_t j = i + 1; j < v.size() && j < 96; ++j) { s += dist (v[i], v[j]); ++n; }
            return n > 0 ? s / n : 0.0;
        };
        const double sr = spread (real);
        return { 100.0 * right / (double) all.size(), sr > 0.0 ? spread (gen) / sr : 0.0 };
    }

    //==============================================================================
    // Fills con solo los instrumentos grabados: grabaciones con kits concretos (kick, caja
    // y hat; con toms; con crash; kick y caja; palmas; percusion). Mide si el fill usa
    // algo que no esta en la grabacion, golpes duplicados (mismo sonido en el mismo sitio),
    // huecos, y si se parece a los fills reales tocados con esos mismos instrumentos
    // (fills del GMD de evaluacion que solo usan esas lineas).

    int kitRolls = 10;   // tiradas por genero e intensidad en fillskit (--tiradas)
    int seedOffset = 0;  // --semilla: otros loops en cajakick y separacion (validar sin los loops con los que se ajusto)

    Session kitSession (const std::vector<DrumClass>& kit)
    {
        Session ss;
        ss.recording.audio = std::make_shared<juce::AudioBuffer<float>> (1, 44100 * 8);
        ss.recording.audio->clear();
        ss.recording.sampleRate = 44100.0;
        ss.recording.bpm = 120.0;
        ss.recording.bars = 4;
        std::map<DrumClass, int> first;
        for (auto c : kit)
        {
            first[c] = (int) ss.slices.size();
            for (int k = 0; k < 3; ++k)
            {
                Slice s;
                s.start = (juce::int64) (ss.slices.size() * 4000);
                s.length = 3000;
                s.cls = c;
                s.velocity = 60 + 25 * k;
                s.pitchHz = 80.0f + 60.0f * (float) k + 5.0f * (float) c;
                s.group = (int) c;
                ss.slices.push_back (s);
            }
        }
        auto has = [&] (DrumClass c) { return first.count (c) != 0; };
        auto put = [&] (DrumClass c, int k, double q, float g = 1.0f)
        {
            if (! has (c)) return;
            PatternHit h; h.id = ss.pattern.nextId++; h.sliceIndex = first[c] + k; h.ppq = q; h.gain = g; ss.pattern.hits.push_back (h);
        };
        const auto back = has (DrumClass::Snare) ? DrumClass::Snare : DrumClass::Clap;
        for (int bar = 0; bar < 4; ++bar)
        {
            const double b = bar * 4.0;
            put (DrumClass::Kick, 2, b);
            put (DrumClass::Kick, 2, b + 2.5);
            if (bar % 2 == 1) put (DrumClass::Kick, 1, b + 3.25);
            put (back, 2, b + 1.0);
            put (back, 2, b + 3.0);
            put (back, 0, b + 1.75, 0.6f);
            for (int e = 0; e < 8; ++e) put (DrumClass::ClosedHat, e % 2 == 0 ? 2 : 1, b + e * 0.5);
            if (bar == 3) put (DrumClass::OpenHat, 1, b + 3.5);
            if (bar == 0) put (DrumClass::Crash, 2, b);
            put (DrumClass::Conga, 1, b + 1.5);
            put (DrumClass::Conga, 0, b + 3.5);
        }
        return ss;
    }

    /** Fills de evaluacion de la biblioteca MIDI (fills_eval.tsv, que el plugin no lleva):
        como mucho 15 por carpeta. */
    std::vector<std::vector<gmd::Hit>> libraryEvalFills (const juce::File& evalDir)
    {
        std::vector<std::vector<gmd::Hit>> out;
        juce::StringArray rows;
        evalDir.getChildFile ("fills_eval.tsv").readLines (rows);
        if (rows.size() < 2)
            return out;
        rows.remove (0);
        std::map<juce::String, int> perGroup;
        for (const auto& row : rows)
        {
            const auto p = juce::StringArray::fromTokens (row, "\t", "");
            if (p.size() < 4 || ++perGroup[p[0] + p[3].upToLastOccurrenceOf ("/", false, false)] > 15)
                continue;
            std::vector<gmd::Hit> hits;
            for (const auto& t : juce::StringArray::fromTokens (p[2], " ", ""))
            {
                const auto q = juce::StringArray::fromTokens (t, ":", "");
                if (q.size() != 4)
                    continue;
                gmd::Hit h;
                h.pos = juce::jlimit (0, 95, q[0].getIntValue());
                h.line = q[1][0];
                h.pitch = q[2] == "-" ? 0 : (char) q[2][0];
                h.level = q[3].getIntValue();
                hits.push_back (h);
            }
            std::sort (hits.begin(), hits.end(), [] (const gmd::Hit& a, const gmd::Hit& b) { return a.pos < b.pos; });
            out.push_back (hits);
        }
        return out;
    }

    void auditFillKits (const juce::File& gmdRoot, const juce::File& midiEval, juce::String& md)
    {
        const auto all = gmd::load (gmdRoot);
        std::vector<gmd::Fill> evalFills;
        for (const auto& f : all)
            if (f.split != "train") evalFills.push_back (f);
        for (auto& hits : libraryEvalFills (midiEval))
        {
            gmd::Fill f;
            f.hits = std::move (hits);
            evalFills.push_back (f);
        }
        if (evalFills.empty())
        {
            std::cout << "  fills por kit: no se encontraron fills reales\n";
            return;
        }

        struct Kit { const char* name; std::vector<DrumClass> classes; const char* lines; };
        using D = DrumClass;
        const std::vector<Kit> kits {
            { "kick + caja + hat", { D::Kick, D::Snare, D::ClosedHat }, "KSHOR" },
            { "kick + caja + hat + toms", { D::Kick, D::Snare, D::ClosedHat, D::Tom }, "KSHORT" },
            { "kick + caja + hat + abierto + crash", { D::Kick, D::Snare, D::ClosedHat, D::OpenHat, D::Crash }, "KSHORY" },
            { "kick + caja", { D::Kick, D::Snare }, "KS" },
            { "kick + palmas + hats", { D::Kick, D::Clap, D::ClosedHat, D::OpenHat }, "KSCHOR" },
            { "kick + caja + hat + percusion", { D::Kick, D::Snare, D::ClosedHat, D::Conga, D::Bongo, D::Cowbell }, "KSHOR" },
        };
        const StyleId styles[] = { StyleId::Rock, StyleId::Pop, StyleId::Funk, StyleId::HipHop, StyleId::Reggae, StyleId::Jazz,
                                   StyleId::Salsa, StyleId::House, StyleId::Trap, StyleId::None };

        md << "### Fills con los instrumentos grabados\n\nCada kit con 10 generos (rock, pop, funk, hip hop, reggae, jazz, salsa, house, trap, sin genero), "
              "intensidad 30/60/90 % y " << kitRolls << " tiradas. Referencia: fills reales de evaluacion (GMD y biblioteca MIDI, que el plugin no lleva) "
              "tocados solo con los instrumentos de ese kit (hat abierto y ride cuentan como hat; palmas como caja).\n\n"
              "| Kit | Fills | Percusion por fill | Duplicados por fill | Golpes por tiempo (reales) | Hueco mayor, semicorcheas (reales) | Caja (reales) | Parece real | Se distingue de los reales |"
#if BS_FILL_NOTES
              " Notas sin instrumento (no suenan) | Notas juntadas | En otro de su familia |"
#endif
              "\n|---|---|---|---|---|---|---|---|---|"
#if BS_FILL_NOTES
              "---|---|---|"
#endif
              "\n";

        for (const auto& kit : kits)
        {
            const juce::String allowed (kit.lines);
            auto lineOk = [&] (char l) { return allowed.containsChar (l); };
            // Reales con esas lineas (hat abierto y ride como hat si el kit no los tiene)
            std::vector<std::vector<gmd::Hit>> real;
            for (const auto& f : evalFills)
            {
                bool ok = f.hits.size() >= 2;
                for (const auto& h : f.hits) ok = ok && lineOk (h.line);
                if (! ok) continue;
                auto hits = f.hits;
                for (auto& h : hits)
                {
                    if ((h.line == 'O' || h.line == 'R') && ! std::count (kit.classes.begin(), kit.classes.end(), h.line == 'O' ? D::OpenHat : D::Ride)) h.line = 'H';
                    if (h.line == 'C') h.line = 'S';
                }
                real.push_back (hits);
            }

            auto stats = [] (const std::vector<gmd::Hit>& hits, double& density, double& gap, double& snare)
            {
                density = (double) hits.size() / 4.0;
                int last = 0, g = 0, sn = 0;
                for (const auto& h : hits) { g = juce::jmax (g, h.pos - last); last = h.pos; sn += (h.line == 'S' || h.line == 'I') ? 1 : 0; }
                g = juce::jmax (g, 96 - last);
                gap = g / 6.0;   // en semicorcheas
                snare = hits.empty() ? 0.0 : (double) sn / (double) hits.size();
            };

            std::vector<std::vector<float>> realF, genF;
            double rD = 0, rG = 0, rS = 0;
            for (const auto& r : real)
            {
                double d, g, sn; stats (r, d, g, sn); rD += d; rG += g; rS += sn;
                realF.push_back (fillFeatures (r));
            }
            const double nr = juce::jmax ((size_t) 1, real.size());

            // Distancia estandarizada con los reales del kit; 'parece real' = tan cerca de un real
            // como el 75 % de los reales entre si.
            const size_t dims = realF.empty() ? 0 : realF.front().size();
            std::vector<float> mean (dims, 0.0f), sd (dims, 0.0f);
            for (const auto& v : realF) for (size_t d = 0; d < dims; ++d) mean[d] += v[d] / (float) realF.size();
            for (const auto& v : realF) for (size_t d = 0; d < dims; ++d) sd[d] += (v[d] - mean[d]) * (v[d] - mean[d]) / (float) realF.size();
            for (auto& x : sd) x = std::sqrt (x) + 0.05f;
            auto dist = [&] (const std::vector<float>& a, const std::vector<float>& b)
            {
                double s = 0;
                for (size_t d = 0; d < dims; ++d) { const double x = (a[d] - b[d]) / sd[d]; s += x * x; }
                return std::sqrt (s);
            };
            std::vector<double> nearest;
            for (size_t i = 0; i < realF.size(); ++i)
            {
                double best = 1.0e9;
                for (size_t j = 0; j < realF.size(); ++j) if (j != i) best = juce::jmin (best, dist (realF[i], realF[j]));
                nearest.push_back (best);
            }
            std::sort (nearest.begin(), nearest.end());
            const double realLike = nearest.empty() ? 0.0 : nearest[(size_t) (0.75 * (double) (nearest.size() - 1))];

            const auto s = kitSession (kit.classes);
            std::set<DrumClass> present (kit.classes.begin(), kit.classes.end());
            int fills = 0, foreign = 0, dups = 0, like = 0;
            double gD = 0, gG = 0, gS = 0;
            int notes = 0, dropped = 0, merged = 0, other = 0;
            for (auto style : styles)
            {
                GeneratorSettings set;
                set.style = style;
                set.mode = GenMode::Fill;
                set.fillLength = FillLength::OneBar;
                for (float in : { 0.3f, 0.6f, 0.9f })
                {
                    set.intensity = in;
                    std::vector<Pattern> recent;
                    for (int k = 0; k < kitRolls; ++k)
                    {
                        const auto seed = (juce::uint32) (900 + k + (int) (in * 100) + 37 * (int) style);
                        GenerationReport rep;
                        const auto p = PatternGenerator::generate (s, s.pattern, set, 0, 0, seed, &rep);
                        juce::ignoreUnused (recent);
#if BS_FILL_NOTES
                        for (const auto& f : rep.fills) { notes += f.notes; dropped += f.dropped; merged += f.merged; other += f.otherInstrument; }
#endif
                        std::vector<const PatternHit*> zone;
                        for (const auto& h : p.hits)
                            if (h.ppq >= 12.0 - 1.0e-6 && juce::isPositiveAndBelow (h.sliceIndex, (int) s.slices.size()))
                                zone.push_back (&h);
                        for (auto* h : zone)
                        {
                            const auto c = s.slices[(size_t) h->sliceIndex].cls;
                            foreign += present.count (c) == 0 || c == D::Conga || c == D::Bongo || c == D::Cowbell ? 1 : 0;
                        }
                        for (size_t a = 0; a < zone.size(); ++a)
                            for (size_t b = a + 1; b < zone.size(); ++b)
                                dups += s.slices[(size_t) zone[a]->sliceIndex].cls == s.slices[(size_t) zone[b]->sliceIndex].cls
                                        && std::abs (zone[a]->ppq - zone[b]->ppq) < 0.03 ? 1 : 0;
                        const auto hits = fillFromPattern (s, p, 12.0);
                        double d, g, sn; stats (hits, d, g, sn); gD += d; gG += g; gS += sn;
                        const auto v = fillFeatures (hits);
                        double best = 1.0e9;
                        for (const auto& r : realF) best = juce::jmin (best, dist (v, r));
                        like += best <= realLike ? 1 : 0;
                        genF.push_back (v);
                        ++fills;
                    }
                }
            }
            juce::ignoreUnused (notes, dropped, merged, other);
            const auto [twoS, variety] = twoSample (genF, realF, dist);
            juce::ignoreUnused (variety);
            const double nf = juce::jmax (1, fills);
            juce::String row;
            row << "| " << kit.name << " | " << fills << " | " << num (foreign / nf, 2) << " | " << num (dups / nf, 2) << " | " << num (gD / nf, 2) << " (" << num (rD / nr, 2) << ") | "
                << num (gG / nf, 1) << " (" << num (rG / nr, 1) << ") | " << num (100.0 * gS / nf) << " % (" << num (100.0 * rS / nr) << " %) | "
                << num (100.0 * like / nf) << " % | " << num (twoS) << " % (" << (int) real.size() << " reales) |";
#if BS_FILL_NOTES
            row << " " << num (DetStats::pct (dropped, notes)) << " % | " << num (DetStats::pct (merged, notes)) << " % | " << num (DetStats::pct (other, notes)) << " % |";
#endif
            std::cout << "  " << row << std::endl;
            md << row << "\n";
        }
        md << "\n";
    }

    //==============================================================================
    // Fills del dado frente a fills reales de la biblioteca MIDI que el plugin no ve
    // (fills_eval.tsv): una segunda referencia, ademas del Groove MIDI Dataset.

    void auditLibraryFills (const juce::File& evalDir, juce::String& md)
    {
        juce::StringArray rows;
        evalDir.getChildFile ("fills_eval.tsv").readLines (rows);
        if (rows.size() < 2)
        {
            std::cout << "  fills de la biblioteca: no se encontro fills_eval.tsv en " << evalDir.getFullPathName() << "\n";
            return;
        }
        // Como mucho 200 por estilo y 15 por carpeta (una carpeta de fills tiene muchos
        // distintos), repartidos entre bibliotecas.
        struct Real { juce::String style, group; std::vector<float> f; };
        std::vector<Real> real;
        std::map<juce::String, int> perStyle, perGroup;
        rows.remove (0);
        std::sort (rows.begin(), rows.end(), [] (const juce::String& a, const juce::String& b)
                   { return a.fromLastOccurrenceOf ("\t", false, false).hashCode64() < b.fromLastOccurrenceOf ("\t", false, false).hashCode64(); });
        for (int i = 0; i < rows.size(); ++i)
        {
            const auto p = juce::StringArray::fromTokens (rows[i], "\t", "");
            if (p.size() < 4 || findStyle (p[0]) == StyleId::None || perStyle[p[0]] >= 200)
                continue;
            if (++perGroup[p[0] + p[3].upToLastOccurrenceOf ("/", false, false)] > 15)
                continue;
            std::vector<gmd::Hit> hits;
            for (const auto& t : juce::StringArray::fromTokens (p[2], " ", ""))
            {
                const auto q = juce::StringArray::fromTokens (t, ":", "");
                if (q.size() == 4)
                {
                    gmd::Hit h;
                    h.pos = juce::jlimit (0, 95, q[0].getIntValue());
                    h.line = q[1][0] == 'I' ? 'I' : q[1][0];
                    h.pitch = q[2] == "-" ? 0 : (char) q[2][0];
                    h.level = q[3].getIntValue();
                    hits.push_back (h);
                }
            }
            if (hits.size() < 3)
                continue;
            std::sort (hits.begin(), hits.end(), [] (const gmd::Hit& a, const gmd::Hit& b) { return a.pos < b.pos; });
            ++perStyle[p[0]];
            real.push_back ({ p[0], p[3].upToLastOccurrenceOf ("/", false, false), fillFeatures (hits) });
        }

        const size_t dims = real.front().f.size();
        std::vector<float> mean (dims, 0.0f), sd (dims, 0.0f);
        for (const auto& r : real) for (size_t d = 0; d < dims; ++d) mean[d] += r.f[d] / (float) real.size();
        for (const auto& r : real) for (size_t d = 0; d < dims; ++d) sd[d] += (r.f[d] - mean[d]) * (r.f[d] - mean[d]) / (float) real.size();
        for (auto& x : sd) x = std::sqrt (x) + 0.05f;
        auto dist = [&] (const std::vector<float>& a, const std::vector<float>& b)
        {
            double s = 0;
            for (size_t d = 0; d < dims; ++d) { const double x = (a[d] - b[d]) / sd[d]; s += x * x; }
            return std::sqrt (s);
        };
        auto classify = [&] (const std::vector<float>& v, int skip = -1)
        {
            std::vector<std::pair<double, int>> nn;
            for (int i = 0; i < (int) real.size(); ++i)
                if (skip < 0 || real[(size_t) i].group != real[(size_t) skip].group)
                    nn.push_back ({ dist (v, real[(size_t) i].f), i });
            std::partial_sort (nn.begin(), nn.begin() + 5, nn.end());
            std::map<juce::String, double> votes;
            for (int k = 0; k < 5; ++k) votes[real[(size_t) nn[(size_t) k].second].style] += 1.0 / (1.0 + nn[(size_t) k].first);
            return std::max_element (votes.begin(), votes.end(), [] (auto& a, auto& b) { return a.second < b.second; })->first;
        };
        std::map<juce::String, std::pair<int, int>> ceiling;
        std::vector<double> realNearest;
        for (int i = 0; i < (int) real.size(); ++i)
        {
            ceiling[real[(size_t) i].style].first += classify (real[(size_t) i].f, i) == real[(size_t) i].style ? 1 : 0;
            ++ceiling[real[(size_t) i].style].second;
            double best = 1.0e9;
            for (int j = 0; j < (int) real.size(); ++j)
                if (real[(size_t) j].group != real[(size_t) i].group) best = juce::jmin (best, dist (real[(size_t) i].f, real[(size_t) j].f));
            realNearest.push_back (best);
        }
        std::sort (realNearest.begin(), realNearest.end());
        const double realLike = realNearest[(size_t) (0.75 * (double) (realNearest.size() - 1))];
        int okAll = 0;
        for (const auto& [st, c] : ceiling) okAll += c.first;
        std::cout << "  fills reales de la biblioteca (evaluacion): " << real.size() << "; se reconocen por su estilo el " << num (DetStats::pct (okAll, (int) real.size())) << " % (techo)\n";
        md << "### Fills frente a fills reales de la biblioteca MIDI\n\n| Genero | Fills reales | Techo | Reconocido | Parece real | Distancia | Distintos | Se distingue de los reales (50 = no) | Variedad frente a la real |\n|---|---|---|---|---|---|---|---|---|\n";

        const auto s = generatorSession();
        double sumAcc = 0, sumLike = 0, sumDist = 0, sumApart = 0, sumVariety = 0;
        int nStyles = 0;
        for (const auto& [key, count] : perStyle)
        {
            if (count < 10)
                continue;
            const auto style = findStyle (key);
            GeneratorSettings set;
            set.style = style;
            set.mode = GenMode::Fill;
            set.fillLength = FillLength::OneBar;
            int right = 0, total = 0, like = 0;
            double nearest = 0;
            std::set<std::vector<std::pair<int, char>>> distinct;
            std::vector<std::vector<float>> genF;
            for (float in : { 0.3f, 0.6f, 0.9f })
            {
                set.intensity = in;
                std::vector<Pattern> recent;
                for (int k = 0; k < 16; ++k)
                {
                    const auto p = roll (s, s.pattern, set, (juce::uint32) (700 + k + (int) (in * 100)), recent);
                    const auto hits = fillFromPattern (s, p, 12.0);
                    if (hits.empty()) continue;
                    const auto v = fillFeatures (hits);
                    genF.push_back (v);
                    right += classify (v) == key ? 1 : 0;
                    double best = 1.0e9, any = 1.0e9;
                    for (const auto& r : real)
                    {
                        const double d = dist (v, r.f);
                        any = juce::jmin (any, d);
                        if (r.style == key) best = juce::jmin (best, d);
                    }
                    nearest += best;
                    like += any <= realLike ? 1 : 0;
                    std::vector<std::pair<int, char>> sig;
                    for (const auto& h : hits) sig.push_back ({ h.pos, h.line });
                    distinct.insert (sig);
                    ++total;
                }
            }
            const double acc = DetStats::pct (right, total), lk = DetStats::pct (like, total), d = nearest / juce::jmax (1, total);
            std::vector<std::vector<float>> realF;
            for (const auto& r : real) if (r.style == key) realF.push_back (r.f);
            const auto [apart, variety] = twoSample (genF, realF, dist);
            sumAcc += acc; sumLike += lk; sumDist += d; sumApart += apart; sumVariety += variety; ++nStyles;
            std::cout << "    " << juce::String (getStyleName (style)).paddedRight (' ', 22) << " reales " << juce::String (count).paddedLeft (' ', 3)
                      << "  techo " << num (DetStats::pct (ceiling[key].first, ceiling[key].second)).paddedLeft (' ', 5) << " %   reconocido " << num (acc).paddedLeft (' ', 5)
                      << " %   parece real " << num (lk).paddedLeft (' ', 5) << " %   distancia " << num (d, 2) << "   distintos " << (int) distinct.size() << "/" << total
                      << "   se distingue del real " << num (apart).paddedLeft (' ', 5) << " %   variedad " << num (variety, 2) << "\n";
            md << "| " << getStyleName (style) << " | " << count << " | " << num (DetStats::pct (ceiling[key].first, ceiling[key].second)) << " % | " << num (acc) << " % | "
               << num (lk) << " % | " << num (d, 2) << " | " << (int) distinct.size() << " / " << total << " | " << num (apart) << " % | " << num (variety, 2) << " |\n";
        }
        const auto line = "fills frente a la biblioteca (medias): reconocidos " + num (sumAcc / juce::jmax (1, nStyles)) + " %, parecen reales "
                        + num (sumLike / juce::jmax (1, nStyles)) + " %, distancia " + num (sumDist / juce::jmax (1, nStyles), 2)
                        + ", se distinguen de los reales " + num (sumApart / juce::jmax (1, nStyles)) + " % (50 = no), variedad " + num (sumVariety / juce::jmax (1, nStyles), 2);
        std::cout << "  " << line << "\n";
        md << "\n**" << line << "**\n\n";
    }

    //==============================================================================
    // Grooves del dado frente a grooves reales de la biblioteca MIDI que el plugin no ve
    // (tools/midilib/exportar.py los aparta: grooves_eval.tsv).

    struct GrooveHit { int bar, pos, role, level; };   // pos en 1/24 de negra (0..95); papel 0..7

    int grooveRole (char line)
    {
        switch (line)
        {
            case 'K': return 0;
            case 'S': case 'C': case 'I': return 1;
            case 'H': case 'Z': return 2;
            case 'O': return 3;
            case 'R': return 4;
            case 'Y': return 5;
            case 'T': return 6;
            default:  return 7;   // P B W V A: percusion
        }
    }

    /** Rasgos de un groove: donde caen kick, backbeat y hat en las 16 semicorcheas (fraccion
        de compases), golpes por compas de cada papel, fantasmas de caja, swing y sincopa. */
    std::vector<float> grooveFeatures (const std::vector<GrooveHit>& hits, int bars)
    {
        std::vector<float> f (48 + 8 + 3, 0.0f);
        const float nb = (float) juce::jmax (1, bars);
        std::set<std::tuple<int, int, int>> cells;
        int snare = 0, ghosts = 0, off8 = 0, offTrip = 0, kick = 0, kickOdd = 0;
        for (const auto& h : hits)
        {
            const int cell = juce::jlimit (0, 15, (int) std::lround (h.pos / 6.0) % 16);
            if (h.role <= 2)
                cells.insert ({ h.bar, h.role, cell });
            f[(size_t) (48 + h.role)] += 1.0f / nb / 8.0f;
            if (h.role == 1) { ++snare; ghosts += h.level == 0 ? 1 : 0; }
            if (h.role >= 2 && h.role <= 4)
            {
                const int inBeat = h.pos % 24;
                off8 += (inBeat >= 10 && inBeat < 14) ? 1 : 0;
                offTrip += (inBeat >= 14 && inBeat <= 18) ? 1 : 0;
            }
            if (h.role == 0) { ++kick; kickOdd += (cell % 2 == 1) ? 1 : 0; }
        }
        for (const auto& [bar, role, cell] : cells)
            f[(size_t) (role * 16 + cell)] += 1.0f / nb;
        f[56] = snare > 0 ? (float) ghosts / snare : 0.0f;
        f[57] = off8 + offTrip > 0 ? (float) offTrip / (off8 + offTrip) : 0.0f;
        f[58] = kick > 0 ? (float) kickOdd / kick : 0.0f;
        return f;
    }

    void auditGrooves (const juce::File& evalDir, juce::String& md)
    {
        juce::StringArray rows;
        evalDir.getChildFile ("grooves_eval.tsv").readLines (rows);
        if (rows.size() < 2)
        {
            std::cout << "  grooves: no se encontro grooves_eval.tsv en " << evalDir.getFullPathName() << "\n";
            return;
        }

        // Grooves reales de evaluacion: como mucho 200 por estilo y 8 por carpeta (cancion o
        // seccion), repartidos entre bibliotecas (orden por huella de la ruta, siempre el mismo).
        struct Real { juce::String style; std::vector<float> f; juce::String group; };
        std::vector<Real> real;
        std::map<juce::String, int> perStyle, perGroup;
        rows.remove (0);
        std::sort (rows.begin(), rows.end(), [] (const juce::String& a, const juce::String& b)
                   { return a.fromLastOccurrenceOf ("\t", false, false).hashCode64() < b.fromLastOccurrenceOf ("\t", false, false).hashCode64(); });
        for (int i = 0; i < rows.size(); ++i)
        {
            const auto p = juce::StringArray::fromTokens (rows[i], "\t", "");
            if (p.size() < 5 || findStyle (p[0]) == StyleId::None || perStyle[p[0]] >= 200)
                continue;
            if (++perGroup[p[0] + p[4].upToLastOccurrenceOf ("/", false, false)] > 8)
                continue;
            std::vector<GrooveHit> hits;
            for (const auto& t : juce::StringArray::fromTokens (p[3], " ", ""))
            {
                const auto q = juce::StringArray::fromTokens (t, ":", "");
                if (q.size() == 4)
                    hits.push_back ({ q[0].getIntValue(), q[1].getIntValue(), grooveRole (q[2][0]), q[3].getIntValue() });
            }
            if (hits.size() < 4)
                continue;
            ++perStyle[p[0]];
            real.push_back ({ p[0], grooveFeatures (hits, p[2].getIntValue()), p[4].upToLastOccurrenceOf ("/", false, false) });
        }

        const size_t dims = real.front().f.size();
        std::vector<float> mean (dims, 0.0f), sd (dims, 0.0f);
        for (const auto& r : real) for (size_t d = 0; d < dims; ++d) mean[d] += r.f[d] / (float) real.size();
        for (const auto& r : real) for (size_t d = 0; d < dims; ++d) sd[d] += (r.f[d] - mean[d]) * (r.f[d] - mean[d]) / (float) real.size();
        for (auto& x : sd) x = std::sqrt (x) + 0.05f;
        auto dist = [&] (const std::vector<float>& a, const std::vector<float>& b)
        {
            double s = 0;
            for (size_t d = 0; d < dims; ++d) { const double x = (a[d] - b[d]) / sd[d]; s += x * x; }
            return std::sqrt (s);
        };
        // skip: un groove real se clasifica sin los de su misma cancion o seccion.
        auto classify = [&] (const std::vector<float>& v, int skip = -1)
        {
            std::vector<std::pair<double, int>> nn;
            for (int i = 0; i < (int) real.size(); ++i)
                if (skip < 0 || real[(size_t) i].group != real[(size_t) skip].group)
                    nn.push_back ({ dist (v, real[(size_t) i].f), i });
            std::partial_sort (nn.begin(), nn.begin() + 5, nn.end());
            std::map<juce::String, double> votes;
            for (int k = 0; k < 5; ++k) votes[real[(size_t) nn[(size_t) k].second].style] += 1.0 / (1.0 + nn[(size_t) k].first);
            return std::max_element (votes.begin(), votes.end(), [] (auto& a, auto& b) { return a.second < b.second; })->first;
        };

        // Techo: grooves reales clasificados con los de otras canciones; y "parece real"
        // (percentil 75 de la distancia de un groove real al real mas cercano de otra cancion).
        std::map<juce::String, std::pair<int, int>> ceiling;
        std::vector<double> realNearest;
        for (int i = 0; i < (int) real.size(); ++i)
        {
            ceiling[real[(size_t) i].style].first += classify (real[(size_t) i].f, i) == real[(size_t) i].style ? 1 : 0;
            ++ceiling[real[(size_t) i].style].second;
            double best = 1.0e9;
            for (int j = 0; j < (int) real.size(); ++j)
                if (real[(size_t) j].group != real[(size_t) i].group) best = juce::jmin (best, dist (real[(size_t) i].f, real[(size_t) j].f));
            realNearest.push_back (best);
        }
        std::sort (realNearest.begin(), realNearest.end());
        const double realLike = realNearest[(size_t) (0.75 * (double) (realNearest.size() - 1))];
        int okAll = 0;
        for (const auto& [st, c] : ceiling) okAll += c.first;
        std::cout << "  grooves reales de evaluacion: " << real.size() << " de " << ceiling.size() << " estilos; se reconocen por su estilo el "
                  << num (DetStats::pct (okAll, (int) real.size())) << " % (techo del metodo)\n";
        md << "### Grooves frente a grooves reales (biblioteca MIDI)\n\nGrooves reales apartados (" << (int) real.size() << ", hasta 200 por estilo). Un groove real se reconoce por su estilo el "
           << num (DetStats::pct (okAll, (int) real.size())) << " % de las veces (techo del metodo).\n\n"
           << "| Genero | Grooves reales | Techo | Reconocido como su estilo | Parece un groove real | Distancia al real mas cercano de su estilo | Distintos | Se distingue de los reales (50 = no) | Variedad frente a la real |\n|---|---|---|---|---|---|---|---|---|\n";

        const auto s = generatorSession();
        auto toHits = [&] (const Pattern& p)
        {
            std::vector<GrooveHit> out;
            for (const auto& h : p.hits)
            {
                if (! juce::isPositiveAndBelow (h.sliceIndex, (int) s.slices.size()) || h.gain <= 0.0f)
                    continue;
                const auto& sl = s.slices[(size_t) h.sliceIndex];
                char line = 'P';
                switch (getRole (sl.cls))
                {
                    case Role::Kick:      line = 'K'; break;
                    case Role::Back:      line = 'S'; break;
                    case Role::HatClosed: line = 'H'; break;
                    case Role::HatOpen:   line = 'O'; break;
                    case Role::Cymbal:    line = sl.cls == DrumClass::Crash ? 'Y' : 'R'; break;
                    case Role::Tom:       line = 'T'; break;
                    default:              line = 'P'; break;
                }
                const float level = h.gain * (float) sl.velocity / 127.0f;
                const int x = (int) std::lround (h.ppq * 24.0);
                out.push_back ({ x / 96, x % 96, grooveRole (line), level >= 0.85f ? 2 : level < 0.45f ? 0 : 1 });
            }
            return out;
        };

        double sumAcc = 0, sumLike = 0, sumDist = 0, sumApart = 0, sumVariety = 0;
        int nStyles = 0;
        for (const auto& [key, count] : perStyle)
        {
            const auto style = findStyle (key);
            if (count < 10)
                continue;
            GeneratorSettings set;
            set.style = style;
            set.mode = GenMode::Variation;
            int right = 0, total = 0, like = 0, barsAll = 0, barsLib = 0;
            double nearest = 0;
            std::set<std::vector<std::tuple<int, int, int>>> distinct;
            std::vector<std::vector<float>> genF;
            for (float in : { 0.3f, 0.6f, 0.9f })
            {
                set.intensity = in;
                std::vector<Pattern> recent;
                for (int k = 0; k < 16; ++k)
                {
                    GenerationReport rep;
                    const auto p = PatternGenerator::generateDistinct (s, s.pattern, set, 0, 0, (juce::uint32) (500 + k + (int) (in * 100)), recent, &rep);
                    recent.push_back (p);
                    if (recent.size() > 6) recent.erase (recent.begin());
                    for (const auto& b : rep.bars)
                        if (juce::isPositiveAndBelow (b.groove, (int) getLibrary (style).grooves.size()))
                        {
                            ++barsAll;
                            barsLib += juce::String (getLibrary (style).grooves[(size_t) b.groove].family).startsWith ("lib:") ? 1 : 0;
                        }
                    const auto hits = toHits (p);
                    const auto v = grooveFeatures (hits, 4);
                    genF.push_back (v);
                    if (k == 0 && juce::SystemStats::getEnvironmentVariable ("BS_GR_DEBUG", {}) == key)
                    {
                        // Rejilla del groove generado (2 compases) para revisarlo a mano, y los
                        // grooves de la biblioteca que uso (el mismo generate con informe).
                        GenerationReport rep;
                        PatternGenerator::generate (s, s.pattern, set, 0, 0, (juce::uint32) (500 + k + (int) (in * 100)), &rep);
                        juce::String used;
                        for (const auto& b : rep.bars)
                            if (juce::isPositiveAndBelow (b.groove, (int) getLibrary (style).grooves.size()))
                                used << getLibrary (style).grooves[(size_t) b.groove].name << " / " << getLibrary (style).grooves[(size_t) juce::jmax (0, b.decor)].name << "; ";
                        std::cout << "    -- " << key << " " << num (in * 100) << " %  (generate: " << used << ")\n";
                        for (int role = 0; role <= 4; ++role)
                        {
                            juce::String row;
                            for (int c = 0; c < 32; ++c)
                            {
                                char ch = '.';
                                for (const auto& h : hits)
                                    if (h.role == role && h.bar * 16 + juce::jlimit (0, 15, (int) std::lround (h.pos / 6.0) % 16) == c)
                                        ch = h.pos % 6 == 0 ? (h.level == 2 ? 'X' : h.level == 1 ? 'x' : 'g') : 't';
                                row << ch << (c == 15 ? "|" : "");
                            }
                            std::cout << "       " << "KSHOR"[role] << " " << row << "\n";
                        }
                    }
                    right += classify (v) == key ? 1 : 0;
                    double best = 1.0e9, any = 1.0e9;
                    for (const auto& r : real)
                    {
                        const double d = dist (v, r.f);
                        any = juce::jmin (any, d);
                        if (r.style == key) best = juce::jmin (best, d);
                    }
                    nearest += best;
                    like += any <= realLike ? 1 : 0;
                    std::vector<std::tuple<int, int, int>> sig;
                    for (const auto& h : hits) sig.push_back ({ h.bar, h.pos, h.role });
                    std::sort (sig.begin(), sig.end());
                    distinct.insert (sig);
                    ++total;
                }
            }
            const double acc = DetStats::pct (right, total), lk = DetStats::pct (like, total), d = nearest / juce::jmax (1, total);
            const auto& c = ceiling[key];
            std::vector<std::vector<float>> realF;
            for (const auto& r : real) if (r.style == key) realF.push_back (r.f);
            const auto [apart, variety] = twoSample (genF, realF, dist);
            if (juce::SystemStats::getEnvironmentVariable ("BS_GR_DIFF", {}) == key)
            {
                // Rasgos en los que mas se separan lo generado y lo real (en desviaciones tipicas).
                std::vector<std::pair<double, int>> diff;
                for (size_t dd = 0; dd < dims; ++dd)
                {
                    double g = 0, rr = 0;
                    for (const auto& x : genF) g += x[dd] / genF.size();
                    for (const auto& x : realF) rr += x[dd] / realF.size();
                    diff.push_back ({ (g - rr) / sd[dd], (int) dd });
                }
                std::sort (diff.begin(), diff.end(), [] (auto& a, auto& b) { return std::abs (a.first) > std::abs (b.first); });
                auto name = [] (int dd) -> juce::String
                {
                    if (dd < 48) return juce::String::charToString ("KSH"[dd / 16]) + " casilla " + juce::String (dd % 16);
                    if (dd < 56) return juce::String ("golpes/compas ") + "KSHORYTP"[dd - 48];
                    return dd == 56 ? "fantasmas de caja" : dd == 57 ? "swing" : "kick en semicorchea impar";
                };
                for (int k = 0; k < 10; ++k)
                    std::cout << "      " << name (diff[(size_t) k].second) << ": " << num (diff[(size_t) k].first, 2) << "\n";
            }
            sumAcc += acc; sumLike += lk; sumDist += d; sumApart += apart; sumVariety += variety; ++nStyles;
            int written = 0, played = 0;
            for (const auto& g : getLibrary (style).grooves) (juce::String (g.family).startsWith ("lib:") ? played : written) += 1;
            std::cout << "    " << juce::String (getStyleName (style)).paddedRight (' ', 22) << " grooves " << written << "+" << played
                      << " reales " << juce::String (count).paddedLeft (' ', 3)
                      << "  techo " << num (DetStats::pct (c.first, c.second)).paddedLeft (' ', 5) << " %   reconocido " << num (acc).paddedLeft (' ', 5)
                      << " %   parece real " << num (lk).paddedLeft (' ', 5) << " %   distancia " << num (d, 2) << "   distintos " << (int) distinct.size() << "/" << total
                      << "   se distingue del real " << num (apart).paddedLeft (' ', 5) << " %   variedad " << num (variety, 2)
                      << "   compases de la biblioteca " << num (DetStats::pct (barsLib, barsAll)) << " %\n";
            md << "| " << getStyleName (style) << " | " << count << " | " << num (DetStats::pct (c.first, c.second)) << " % | " << num (acc) << " % | " << num (lk) << " % | "
               << num (d, 2) << " | " << (int) distinct.size() << " / " << total << " | " << num (apart) << " % | " << num (variety, 2) << " |\n";
        }
        const auto line = "grooves (medias): reconocidos como su estilo " + num (sumAcc / juce::jmax (1, nStyles)) + " %, parecen grooves reales "
                        + num (sumLike / juce::jmax (1, nStyles)) + " %, distancia al real mas cercano de su estilo " + num (sumDist / juce::jmax (1, nStyles), 2)
                        + ", se distinguen de los reales " + num (sumApart / juce::jmax (1, nStyles)) + " % (50 = no), variedad " + num (sumVariety / juce::jmax (1, nStyles), 2);
        std::cout << "  " << line << "\n";
        md << "\n**" << line << "**\n\n";
    }

    //==============================================================================
    // Sin genero frente a caos: diversidad y coherencia

    struct CreativeStats
    {
        double change = 0, anchors = 0, sync = 0, density = 0, repetition = 0, collisions = 0;
        int distinct = 0, rolls = 0;
    };

    CreativeStats creative (const Session& s, StyleId style, GenMode mode, float intensity)
    {
        CreativeStats c;
        GeneratorSettings set;
        set.style = style;
        set.mode = mode;
        set.intensity = intensity;
        const juce::Range<double> zone (0.0, s.recording.lengthInQuarters());

        // Apoyos de lo grabado: kick en el 1 de cada compas y backbeat en 2 y 4
        auto anchorsOf = [&] (const Pattern& p)
        {
            std::set<std::pair<int, int>> a;
            for (const auto& h : p.hits)
            {
                const auto role = getRole (s.slices[(size_t) h.sliceIndex].cls);
                const int step = (int) std::lround (h.ppq * 4.0);
                if ((role == Role::Kick && step % 16 == 0) || (role == Role::Back && (step % 16 == 4 || step % 16 == 12)))
                    a.insert ({ (int) role, step });
            }
            return a;
        };
        const auto baseAnchors = anchorsOf (s.pattern);
        std::vector<Pattern> recent;
        std::set<std::set<std::pair<int, int>>> uniq;
        for (int k = 0; k < 24; ++k)
        {
            const auto p = roll (s, s.pattern, set, (juce::uint32) (4000 + k), recent);
            c.change += PatternGenerator::rhythmDistance (s, p, s.pattern, zone);
            const auto a = anchorsOf (p);
            int kept = 0;
            for (const auto& x : baseAnchors) kept += (int) a.count (x);
            c.anchors += baseAnchors.empty() ? 1.0 : (double) kept / (double) baseAnchors.size();

            int strong = 0, weak = 0, coll = 0;
            std::map<int, std::vector<double>> byRole;
            std::set<std::pair<int, int>> sig;
            std::array<std::set<std::pair<int, int>>, 4> bars;
            for (const auto& h : p.hits)
            {
                const auto role = (int) getRole (s.slices[(size_t) h.sliceIndex].cls);
                byRole[role].push_back (h.ppq);
                const int step48 = (int) std::lround (h.ppq * 12.0);
                sig.insert ({ role, step48 });
                bars[(size_t) juce::jlimit (0, 3, (int) (h.ppq / 4.0))].insert ({ role, step48 % 48 });
                if (role == (int) Role::Kick || role == (int) Role::Back)
                    ((step48 % 6 == 0) ? strong : weak)++;
            }
            for (auto& [role, qs] : byRole)
            {
                std::sort (qs.begin(), qs.end());
                for (size_t i = 1; i < qs.size(); ++i) coll += qs[i] - qs[i - 1] < 0.12 && qs[i] - qs[i - 1] > 1.0e-6 && role != (int) Role::HatClosed ? 1 : 0;
            }
            c.sync += (double) weak / juce::jmax (1, strong + weak);
            c.density += (double) p.hits.size() / juce::jmax ((size_t) 1, s.pattern.hits.size());
            c.collisions += coll;
            double rep = 0;
            for (int b = 1; b < 4; ++b)
            {
                int inter = 0;
                for (const auto& x : bars[(size_t) b]) inter += (int) bars[0].count (x);
                const int uni = (int) bars[0].size() + (int) bars[(size_t) b].size() - inter;
                rep += uni > 0 ? (double) inter / uni : 1.0;
            }
            c.repetition += rep / 3.0;
            uniq.insert (sig);
            ++c.rolls;
        }
        const double n = juce::jmax (1, c.rolls);
        c.change /= n; c.anchors /= n; c.sync /= n; c.density /= n; c.repetition /= n; c.collisions /= n;
        c.distinct = (int) uniq.size();
        return c;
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
    juce::File gmdRoot ("C:/Users/YinYan/BeatShufflerTraining/gmd/groove");
    juce::File demoDir;
    juce::StringArray onlyScenarios;   // deteccion: solo estos escenarios (vacio = todos)
    juce::File midiEval ("C:/Users/YinYan/BeatShufflerTraining/midi/eval");   // grooves y fills apartados de la biblioteca MIDI
    std::vector<SeparationMode> kickSnareModes { SeparationMode::Off, SeparationMode::Fast, SeparationMode::HQ };
    AnalysisOptions opts;
    opts.separation = SeparationMode::Fast;   // la opcion por defecto del plugin
    // Variantes de los stems continuos (pruebas)
    opts.continuousStems = juce::SystemStats::getEnvironmentVariable ("BS_CONT_PLUGIN", "1").getIntValue() != 0;
    opts.stemOptions.enforceHigh = juce::SystemStats::getEnvironmentVariable ("BS_CONT_ENFORCE_HIGH", "1").getIntValue() != 0;
    opts.stemOptions.enforceSnare = juce::SystemStats::getEnvironmentVariable ("BS_CONT_ENFORCE_SNARE", "1").getIntValue() != 0;
    opts.stemOptions.snareCut = juce::SystemStats::getEnvironmentVariable ("BS_CONT_SNARECUT", "90").getDoubleValue();
    opts.stemOptions.tailT60 = juce::SystemStats::getEnvironmentVariable ("BS_CONT_T60", "0.75").getDoubleValue();
    opts.stemOptions.iterations = juce::SystemStats::getEnvironmentVariable ("BS_CONT_PLUGIN_ITER", "15").getIntValue();
    for (int i = 3; i + 1 < argc; i += 2)
    {
        const juce::String k (argv[i]), v (argv[i + 1]);
        if (k == "--secciones") sections = juce::StringArray::fromTokens (v, ",", "");
        else if (k == "--loops") loopsPerScenario = v.getIntValue();
        else if (k == "--tiradas") kitRolls = v.getIntValue();
        else if (k == "--semilla") seedOffset = v.getIntValue();
        else if (k == "--motor") StemSeparator::setEngine (v == "larsnet" ? StemSeparator::Engine::LarsNet : StemSeparator::Engine::Demucs);   // red del modo HQ
        else if (k == "--md") mdOut = juce::File (v);
        else if (k == "--etiqueta") tag = v;
        else if (k == "--gmd") gmdRoot = juce::File (v);
        else if (k == "--demos") demoDir = juce::File (v);
        else if (k == "--escenarios") onlyScenarios = juce::StringArray::fromTokens (v, ",", "");
        else if (k == "--midieval") midiEval = juce::File (v);
#ifndef BS_AUDIT_R1
        else if (k == "--kickgrave") opts.kickPresence = (float) v.getDoubleValue();
        else if (k == "--kickcapa") opts.kickLayer = (float) v.getDoubleValue();
#endif
        else if (k == "--modos") { kickSnareModes.clear(); for (auto m : juce::StringArray::fromTokens (v, ",", "")) kickSnareModes.push_back (m == "off" ? SeparationMode::Off : m == "hq" ? SeparationMode::HQ : SeparationMode::Fast); }
#ifndef BS_AUDIT_R1   // opcion que la version 88d0f41 no tenia
        else if (k == "--fillsreales") PatternGenerator::setRealFillShare ((float) v.getDoubleValue());
#endif
        else if (k == "--sensibilidad") opts.sensitivity = (float) v.getDoubleValue();
        else if (k == "--crudo") useDistinct = v != "1";
        else if (k == "--stem") stemMode = v == "1";
        else if (k == "--descartar") opts.notHitThreshold = (float) v.getDoubleValue();
#ifndef BS_AUDIT_LEGACY   // opciones que la version anterior no tenia
        else if (k == "--presencia") opts.layerPresence = (float) v.getDoubleValue();
        else if (k == "--golpes-red") opts.learnedOnsets = v.getIntValue() != 0;
        else if (k == "--capas-red") opts.learnedLayers = v.getIntValue() != 0;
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
    if (sections.contains ("deteccion") || sections.contains ("recorte") || sections.contains ("hats") || sections.contains ("cajakick") || sections.contains ("separacion") || sections.contains ("diagnostico") || sections.contains ("oraculo") || sections.contains ("sensibilidad") || sections.contains ("demos") || sections.contains ("graves") || sections.contains ("continua"))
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
        lib.findFatSnares();
        acoustic.findFatSnares();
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
            if (! onlyScenarios.isEmpty() && ! onlyScenarios.contains (sc))
                continue;   // los loops se crean igual: los demas escenarios no cambian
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
                        std::cout << "TRUTH @" << e.attack << " " << e.mainAttack << " " << fams << std::endl;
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

    // --- Hats suaves: en que etapa se pierden --------------------------------------------
    auto hatLines = [&] (const HatStats& h, const juce::String& label)
    {
        juce::String s = label;
        static const char* bins[] = { "-6/-18 dB", "-18/-27 dB", "-27/-36 dB" };
        for (int b = 0; b < 3; ++b)
            s << "\n      " << bins[b] << ": detector " << num (DetStats::pct (h.detector[(size_t) b], h.n[(size_t) b])) << " %, quedan "
              << num (DetStats::pct (h.survived[(size_t) b], h.n[(size_t) b])) << " %, como hat " << num (DetStats::pct (h.recognised[(size_t) b], h.n[(size_t) b]))
              << " % (" << h.n[(size_t) b] << ")";
        s << "\n      hat con kick o caja: como hat " << num (DetStats::pct (h.underRecognised, h.underN)) << " % (" << h.underN
          << ")   golpes sin hat que salen con hat: " << num (DetStats::pct (h.falseHat, h.nonHatEvents)) << " %   trozos por loop "
          << num ((double) h.slices / juce::jmax (1, h.loops), 1);
        return s;
    };
    auto detectorSensOf = [] (const AnalysisOptions& o)   // la que recibe el detector dentro de DrumAnalyzer
    {
#ifdef BS_AUDIT_R1
        return juce::jmin (1.0f, o.sensitivity + 0.2f);
#else
        return DrumAnalyzer::detectorSensitivity (o);
#endif
    };
    const float detectorSens = detectorSensOf (opts);

    if (sections.contains ("hats"))
    {
        HatStats h;
        for (const auto& loop : makeScenario ("hats-suaves", lib, acoustic, loopsPerScenario, r))
            addHats (h, loop, DrumAnalyzer::analyze (loop.rec, opts).slices, detectorSens);
        const auto s = hatLines (h, "hats suaves (sensibilidad " + num (opts.sensitivity, 2) + ")");
        std::cout << "  " << s << "\n";
        md << "### Hats suaves\n\n```\n" << s << "\n```\n\n";
    }

    // --- Caja y kick ----------------------------------------------------------------------
    // --- Grave profundo de cada familia (para el umbral de "hay kick") -----------------------
    if (sections.contains ("graves"))
    {
        auto show = [] (const juce::String& name, std::vector<float> v)
        {
            if (v.empty()) return;
            std::sort (v.begin(), v.end());
            auto q = [&v] (double p) { return v[(size_t) (p * (double) (v.size() - 1))]; };
            std::cout << "  grave < 90 Hz  " << name.paddedRight (' ', 18) << " (" << (int) v.size() << ")  p5 " << num (q (0.05), 3) << "  p25 " << num (q (0.25), 3)
                      << "  mediana " << num (q (0.5), 3) << "  p75 " << num (q (0.75), 3) << "  p95 " << num (q (0.95), 3) << "\n";
        };
        for (double below : { 0.0, 2000.0 })
        {
            std::cout << (below > 0.0 ? "  frente a la energia por debajo de 2 kHz:\n" : "  frente a toda la energia:\n");
            for (const auto* l : { &lib, &acoustic })
                for (auto c : { DrumClass::Kick, DrumClass::Snare, DrumClass::Clap, DrumClass::Rim, DrumClass::Tom })
                    if (auto it = l->byFamily.find ((int) c); it != l->byFamily.end())
                    {
                        std::vector<float> v;
                        for (const auto& s : it->second) v.push_back (deepShare (s, below));
                        show (juce::String (getClassName (c)) + (l == &lib ? "" : " acust."), v);
                    }
            std::vector<float> fat, kickHat;
            for (const auto* s : lib.fatSnares) fat.push_back (deepShare (*s, below));
            show ("Snare (grave)", fat);
            // Kick con un hat cerrado encima (de -6 a 0 dB respecto al kick)
            juce::Random rk (5);
            for (int k = 0; k < 300; ++k)
            {
                const auto* kick = lib.pick (DrumClass::Kick, rk);
                const auto* hat = lib.pick (DrumClass::ClosedHat, rk);
                if (kick == nullptr || hat == nullptr) break;
                auto peakOf = [] (const std::vector<float>& x) { float p = 1.0e-6f; for (auto v : x) p = juce::jmax (p, std::abs (v)); return p; };
                std::vector<float> mix (kick->audio);
                const int shift = kick->mainAttack - hat->mainAttack;
                const float g = peakOf (kick->audio) / peakOf (hat->audio) * juce::Decibels::decibelsToGain (-6.0f * rk.nextFloat());
                for (size_t j = 0; j < hat->audio.size(); ++j)
                    if (const auto t = (int) j + shift; t >= 0 && t < (int) mix.size())
                        mix[(size_t) t] += g * hat->audio[j];
                kickHat.push_back (deepShare (mix, kick->mainAttack, below));
            }
            show ("Kick + hat", kickHat);
        }
    }

    if (sections.contains ("cajakick"))
    {
        md << "### Caja y kick\n\n```\n";
        for (auto sc : { "caja-grave", "mezcla", "fantasmas", "stem-caja", "stem-kick" })
            for (auto sep : kickSnareModes)
            {
                if (! onlyScenarios.isEmpty() && ! onlyScenarios.contains (sc))
                    continue;
                auto o = opts;
                o.separation = sep;
                KickSnareStats k;
                juce::Random rs (11 + seedOffset);
                for (const auto& loop : makeScenario (sc, lib, acoustic, juce::String (sc).startsWith ("stem") ? loopsPerScenario / 2 : loopsPerScenario, rs))
                {
                    AnalysisTrace trace;
                    auto ot = o;
                    if (juce::SystemStats::getEnvironmentVariable ("BS_KS_DEBUG", {}).isNotEmpty())
                        ot.trace = &trace;
                    const auto res = DrumAnalyzer::analyze (loop.rec, ot);
                    addKickSnare (k, loop, res, ot.trace);
                }
                const auto s = juce::String (sc).paddedRight (' ', 11) + " " + getSeparationName (sep).paddedRight (' ', 5) + kickSnareLine (k);
                std::cout << "  " << s << "\n";
                md << s << "\n";
            }
        md << "```\n\n";
    }

    // --- Separacion por bandas (FAST frente a HQ, mismos loops) -----------------------------
    if (sections.contains ("separacion"))
    {
        md << "### Separacion de kick y hat por bandas\n\n```\n";
        for (auto sc : { "kick+hat", "mezcla", "caja-grave" })
            for (auto sep : kickSnareModes)
            {
                if (! onlyScenarios.isEmpty() && ! onlyScenarios.contains (sc))
                    continue;
                auto o = opts;
                o.separation = sep;
                SepStats st, ks;
                juce::Random rs (23 + seedOffset);
                for (const auto& loop : makeScenario (sc, lib, acoustic, loopsPerScenario, rs))
                {
                    const auto res = DrumAnalyzer::analyze (loop.rec, o);
                    addSeparation (st, loop, res);
                    addSeparation (ks, loop, res, DrumClass::Snare);
                }
                auto s = juce::String (sc).paddedRight (' ', 11) + " " + getSeparationName (sep).paddedRight (' ', 5) + separationLine (st);
                if (ks.events > 0)
                    s << "\n    con caja en lugar de hat: " << separationLine (ks).replace ("kick+hat", "kick+caja").replace ("hat", "caja");
                std::cout << "  " << s << std::endl;
                md << s << "\n";
            }
        md << "```\n\n";
    }

    // --- Stems: recortes frente a separacion continua ---------------------------------------
    if (sections.contains ("continua"))
    {
        md << "### Stems: recortes frente a separacion continua\n\n"
           << "SDR de cada stem en todo el loop frente a la pista real de ese instrumento (dB, mas es mejor). "
           << "Grave en el hat: lo que hay por debajo de 150 Hz en el stem del hat y no es hat, frente a la energia del hat. "
           << "Suma: los stems juntos frente a la mezcla.\n\n"
           << "| Escenario | Metodo | Kick | Caja | Hat | Tom | Platos | Grave en el hat | Suma |\n|---|---|---|---|---|---|---|---|---|\n";
        auto groupOf = [] (DrumClass c)
        {
            switch (c)
            {
                case DrumClass::Kick: return 0;
                case DrumClass::Snare: case DrumClass::Clap: case DrumClass::Rim: return 1;
                case DrumClass::ClosedHat: case DrumClass::OpenHat: case DrumClass::Shaker: return 2;
                case DrumClass::Tom: return 3;
                case DrumClass::Ride: case DrumClass::Crash: return 4;
                default: return 5;
            }
        };
        struct Acc { std::array<double, 6> e {}, err {}; double hatLow = 0, hatE = 0, sumErr = 0, mixE = 0; int loops = 0; };
        auto evaluate = [&] (Acc& a, const std::array<std::vector<float>, 6>& est, const std::array<std::vector<float>, 6>& truth, const std::vector<float>& mix)
        {
            const size_t N = mix.size();
            for (int g = 0; g < 6; ++g)
            {
                double e = 0, d = 0;
                for (size_t i = 0; i < N; ++i)
                {
                    e += (double) truth[(size_t) g][i] * truth[(size_t) g][i];
                    const double x = est[(size_t) g][i] - truth[(size_t) g][i];
                    d += x * x;
                }
                if (e > 1.0e-6) { a.e[(size_t) g] += e; a.err[(size_t) g] += d; }
            }
            std::vector<float> diff (N);
            for (size_t i = 0; i < N; ++i) diff[i] = est[2][i] - truth[2][i];
            for (int pass = 0; pass < 2; ++pass)
            {
                juce::IIRFilter lp;
                lp.setCoefficients (juce::IIRCoefficients::makeLowPass (rate, 150.0, 0.7071));
                lp.processSamples (diff.data(), (int) N);
            }
            for (size_t i = 0; i < N; ++i)
            {
                a.hatLow += (double) diff[i] * diff[i];
                a.hatE += (double) truth[2][i] * truth[2][i];
                double s = -mix[i];
                for (int g = 0; g < 6; ++g) s += est[(size_t) g][i];
                a.sumErr += s * s;
                a.mixE += (double) mix[i] * mix[i];
            }
            ++a.loops;
        };
        auto monoOf = [] (const juce::AudioBuffer<float>& b, size_t N)
        {
            std::vector<float> m (N, 0.0f);
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                for (size_t i = 0; i < N && i < (size_t) b.getNumSamples(); ++i)
                    m[i] += b.getSample (ch, (int) i) / (float) b.getNumChannels();
            return m;
        };
        ContinuousSeparator::Options co;
        if (juce::SystemStats::getEnvironmentVariable ("BS_CONT_FIXED", {}).isNotEmpty()) co.adaptTemplates = false;
        co.maskPower = (float) juce::SystemStats::getEnvironmentVariable ("BS_CONT_POWER", "2").getDoubleValue();
        co.iterations = juce::SystemStats::getEnvironmentVariable ("BS_CONT_ITER", "15").getIntValue();
        co.templateSeconds = juce::SystemStats::getEnvironmentVariable ("BS_CONT_SECONDS", "0.5").getDoubleValue();
        co.highCut = juce::SystemStats::getEnvironmentVariable ("BS_CONT_HIGHCUT", "200").getDoubleValue();
        co.snareCut = juce::SystemStats::getEnvironmentVariable ("BS_CONT_SNARECUT", "90").getDoubleValue();
        co.enforceHigh = juce::SystemStats::getEnvironmentVariable ("BS_CONT_ENFORCE_HIGH", "1").getIntValue() != 0;
        co.enforceSnare = juce::SystemStats::getEnvironmentVariable ("BS_CONT_ENFORCE_SNARE", "1").getIntValue() != 0;
        const int layerSpread = juce::SystemStats::getEnvironmentVariable ("BS_CONT_LAYERSPREAD", "4").getIntValue();

        for (auto sc : { "mezcla", "kick+hat", "fantasmas", "reverb", "denso", "caja-grave" })
        {
            if (! onlyScenarios.isEmpty() && ! onlyScenarios.contains (sc))
                continue;
            Acc bySlices, continuous, oracle, larsnet, plusDetector, detectorOnly, plugin;
            juce::Random rs (41 + seedOffset);
            for (const auto& loop : makeScenario (sc, lib, acoustic, loopsPerScenario, rs))
            {
                const auto N = (size_t) loop.rec.audio->getNumSamples();
                const auto mix = monoOf (*loop.rec.audio, N);
                std::array<std::vector<float>, 6> truth;
                for (auto& t : truth) t.assign (N, 0.0f);
                for (const auto& [fam, track] : loop.tracks)
                    for (size_t i = 0; i < N && i < track.size(); ++i)
                        truth[(size_t) groupOf ((DrumClass) fam)][i] += track[i];

                // Los recortes de antes (sin stems continuos): sus golpes guian la separacion continua
                auto oldOpts = opts;
                oldOpts.continuousStems = false;
                const auto res = DrumAnalyzer::analyze (loop.rec, oldOpts);

                // Lo que exporta el plugin: un stem por tipo (con los recortes, y con los stems continuos)
                auto renderStems = [&] (const AnalysisResult& r, Acc& acc)
                {
                    Session s;
                    s.recording = loop.rec;
                    s.recording.layers = r.layers;
                    s.slices = r.slices;
                    s.pattern = PatternOps::makeOriginal (s.recording, s.slices);
                    std::array<std::vector<float>, 6> est;
                    for (auto& t : est) t.assign (N, 0.0f);
                    std::set<int> present;
                    for (const auto& sl : r.slices) present.insert ((int) sl.cls);
                    for (int c : present)
                    {
                        const auto m = monoOf (Exporter::render (s, Groove {}, c), N);
                        for (size_t i = 0; i < N; ++i) est[(size_t) groupOf ((DrumClass) c)][i] += m[i];
                    }
                    if (juce::SystemStats::getEnvironmentVariable ("BS_CONT_DEBUG", {}).isNotEmpty())
                    {
                        double e = 0, d = 0;
                        for (size_t i = 0; i < N; ++i)
                        {
                            double sum = -mix[i];
                            for (const auto& g : est) sum += g[i];
                            e += (double) mix[i] * mix[i]; d += sum * sum;
                        }
                        juce::String cls;
                        for (int c : present) cls << getClassName ((DrumClass) c) << " ";
                        std::cout << "    SUMA " << (r.continuousStems ? "continua" : "recortes") << " " << num (KickSnareStats::db (d, e)) << " dB: " << cls << std::endl;
                        if (r.continuousStems && r.layers != nullptr)
                            for (int c : present)
                            {
                                juce::int64 base = -1;
                                for (const auto& sl : r.slices)
                                    if ((int) sl.cls == c && sl.isLayer()) { base = sl.layerStart - sl.start % (juce::int64) N; break; }
                                if (base < 0) continue;
                                const auto lane = monoOf (Exporter::render (s, Groove {}, c), N);
                                double es = 0, ee = 0, worst = 0;
                                size_t at = 0;
                                for (size_t i = 0; i < N; ++i)
                                {
                                    double v = 0;
                                    for (int ch = 0; ch < r.layers->getNumChannels(); ++ch) v += r.layers->getSample (ch, (int) (base + (juce::int64) i)) / r.layers->getNumChannels();
                                    es += v * v;
                                    const double x = (lane[i] - v) * (lane[i] - v);
                                    ee += x;
                                    if (x > worst) { worst = x; at = i; }
                                }
                                int hitsOf = 0;
                                for (const auto& sl : r.slices) hitsOf += (int) sl.cls == c ? 1 : 0;
                                std::cout << "      " << getClassName ((DrumClass) c) << ": carril frente a su stem " << num (KickSnareStats::db (ee, es)) << " dB, peor en "
                                          << num ((double) at / rate, 3) << " s (" << hitsOf << " golpes)" << std::endl;
                                if (KickSnareStats::db (ee, es) > -45.0)
                                {
                                    juce::int64 first = (juce::int64) N;
                                    for (const auto& sl : r.slices) if ((int) sl.cls == c) first = juce::jmin (first, sl.start);
                                    double le = 0, se2 = 0, de2 = 0;
                                    for (juce::int64 i = 0; i < first; ++i)
                                    {
                                        double v = 0;
                                        for (int ch = 0; ch < r.layers->getNumChannels(); ++ch) v += r.layers->getSample (ch, (int) (base + i)) / r.layers->getNumChannels();
                                        le += (double) lane[(size_t) i] * lane[(size_t) i]; se2 += v * v; de2 += (lane[(size_t) i] - v) * (lane[(size_t) i] - v);
                                    }
                                    std::cout << "        antes del primer golpe (" << num ((double) first / rate, 3) << " s): carril " << num (KickSnareStats::db (le, 1.0)) << " dB, stem "
                                              << num (KickSnareStats::db (se2, 1.0)) << " dB, diferencia " << num (KickSnareStats::db (de2, 1.0)) << " dB" << std::endl;
                                }
                                if (KickSnareStats::db (ee, es) > -45.0)
                                    for (const auto& sl : r.slices)
                                        if ((int) sl.cls == c)
                                        {
                                            double se = 0, de = 0;
                                            for (auto i = sl.start; i < sl.start + sl.length && i < (juce::int64) N; ++i)
                                            {
                                                double v = 0;
                                                for (int ch = 0; ch < r.layers->getNumChannels(); ++ch) v += r.layers->getSample (ch, (int) (base + i)) / r.layers->getNumChannels();
                                                se += v * v; de += (lane[(size_t) i] - v) * (lane[(size_t) i] - v);
                                            }
                                            std::cout << "        golpe " << num ((double) sl.start / rate, 3) << " s, ataque " << sl.attack << ", largo " << num ((double) sl.length / rate, 3)
                                                      << " s, capa " << sl.layerStart << ": error " << num (KickSnareStats::db (de, se)) << " dB" << std::endl;
                                        }
                            }
                    }
                    evaluate (acc, est, truth, mix);
                };
                renderStems (res, bySlices);
                if (opts.continuousStems)
                    renderStems (DrumAnalyzer::analyze (loop.rec, opts), plugin);

                // Continua con los golpes que detecta el plugin, y con los golpes reales
                auto continuousStems = [&] (const std::vector<ContinuousSeparator::Hit>& hits, Acc& acc)
                {
                    std::array<std::vector<float>, 6> est;
                    for (auto& t : est) t.assign (N, 0.0f);
                    for (const auto& [c, b] : ContinuousSeparator::separate (*loop.rec.audio, rate, hits, co))
                    {
                        const auto m = monoOf (b, N);
                        for (size_t i = 0; i < N; ++i) est[(size_t) groupOf (c)][i] += m[i];
                    }
                    evaluate (acc, est, truth, mix);
                };
                std::vector<ContinuousSeparator::Hit> analyzerHits;
                {
                    std::set<juce::int64> layered;
                    for (const auto& sl : res.slices) if (sl.isLayer()) layered.insert (sl.start);
                    for (const auto& sl : res.slices)
                        analyzerHits.push_back ({ sl.start + attackOf (sl, 0), sl.cls, ! sl.isLayer() && layered.count (sl.start) == 0, sl.isLayer() ? layerSpread : 1 });
                    continuousStems (analyzerHits, continuous);
                }
                // Con el detector por instrumento: sus golpes que el plugin no tiene (en su familia),
                // o solo los suyos. Cada familia, con el tipo de la grabacion.
                if (juce::SystemStats::getEnvironmentVariable ("BS_CONT_DET", {}).isNotEmpty())
                {
                    auto mostCommon = [&] (std::initializer_list<DrumClass> options, DrumClass fallback)
                    {
                        int best = 0;
                        DrumClass out = fallback;
                        for (auto c : options)
                        {
                            const auto n = (int) std::count_if (res.slices.begin(), res.slices.end(), [c] (const Slice& s) { return s.cls == c; });
                            if (n > best) { best = n; out = c; }
                        }
                        return out;
                    };
                    const DrumClass famClass[] = { DrumClass::Kick, mostCommon ({ DrumClass::Snare, DrumClass::Clap, DrumClass::Rim }, DrumClass::Snare),
                                                   mostCommon ({ DrumClass::ClosedHat, DrumClass::OpenHat, DrumClass::Shaker }, DrumClass::ClosedHat),
                                                   DrumClass::Tom, mostCommon ({ DrumClass::Crash, DrumClass::Ride }, DrumClass::Crash) };
                    const auto onsets = OnsetNet::detect (mix.data(), (int) N, rate);
                    auto withDet = analyzerHits;
                    std::vector<ContinuousSeparator::Hit> detOnly;
                    for (const auto& o : onsets)
                    {
                        const auto cls = famClass[o.family];
                        juce::int64 at = o.sample + (juce::int64) (0.005 * rate);
                        int spread = 2;
                        juce::int64 bestD = (juce::int64) (0.025 * rate);
                        for (const auto& h : analyzerHits)
                            if (std::abs (h.attack - at) < bestD) { bestD = std::abs (h.attack - at); at = h.attack; spread = 1; }
                        const bool covered = std::any_of (analyzerHits.begin(), analyzerHits.end(), [&] (const auto& h)
                                                          { return groupOf (h.cls) == groupOf (cls) && std::abs (h.attack - at) < (juce::int64) (0.03 * rate); });
                        detOnly.push_back ({ at, cls, false, spread });
                        if (! covered)
                            withDet.push_back ({ at, cls, false, spread });
                    }
                    for (auto& h : detOnly)
                        h.clean = std::none_of (detOnly.begin(), detOnly.end(), [&] (const auto& o)
                                                { return &o != &h && std::abs (o.attack - h.attack) < (juce::int64) (0.03 * rate); });
                    continuousStems (withDet, plusDetector);
                    continuousStems (detOnly, detectorOnly);
                }
                {
                    std::vector<ContinuousSeparator::Hit> hits;
                    for (const auto& e : loop.truth)
                    {
                        int count = 0;
                        for (int c = 0; c < numDrumClasses; ++c) count += ((e.families >> c) & 1u) != 0 ? 1 : 0;
                        for (int c = 0; c < numDrumClasses; ++c)
                            if (((e.families >> c) & 1u) != 0)
                                hits.push_back ({ e.at[(size_t) c] > 0 ? e.at[(size_t) c] : e.attack, (DrumClass) c, count == 1 });
                    }
                    continuousStems (hits, oracle);
                }
                // LarsNet (red de separacion de bateria acustica), sus stems tal cual
                if (juce::SystemStats::getEnvironmentVariable ("BS_CONT_LARSNET", "1").getIntValue() != 0)
                {
                    StemSeparator::Stems stems;
                    if (StemSeparator::separate (*loop.rec.audio, rate, stems))
                    {
                        std::array<std::vector<float>, 6> est;
                        for (auto& t : est) t.assign (N, 0.0f);
                        const int groupOfStem[] = { 0, 1, 3, 2, 4 };
                        for (int k = 0; k < StemSeparator::NumStems; ++k)
                            if (stems[(size_t) k] != nullptr)
                            {
                                const auto m = monoOf (*stems[(size_t) k], N);
                                for (size_t i = 0; i < N; ++i) est[(size_t) groupOfStem[k]][i] += m[i];
                            }
                        evaluate (larsnet, est, truth, mix);
                    }
                }
            }
            auto row = [&] (const juce::String& method, const Acc& a)
            {
                juce::String line = "| " + juce::String (sc) + " | " + method + " | ";
                for (int g = 0; g < 5; ++g)
                    line << (a.e[(size_t) g] > 0 ? num (KickSnareStats::db (a.e[(size_t) g], a.err[(size_t) g])) : juce::String ("-")) << " | ";
                line << num (KickSnareStats::db (a.hatLow, a.hatE)) << " dB | " << num (KickSnareStats::db (a.sumErr, a.mixE)) << " dB |";
                std::cout << "  " << line << std::endl;
                md << line << "\n";
            };
            row ("recortes (antes)", bySlices);
            if (plugin.loops > 0)
                row ("plugin (stems continuos)", plugin);
            row ("continua", continuous);
            if (plusDetector.loops > 0)
            {
                row ("continua + detector", plusDetector);
                row ("continua, solo detector", detectorOnly);
            }
            row ("continua, golpes reales", oracle);
            if (larsnet.loops > 0)
                row ("LarsNet", larsnet);
        }
        md << "\n";
    }

    // --- Separacion con la respuesta correcta (oraculo) -------------------------------------
    if (sections.contains ("oraculo"))
    {
        md << "### Separacion de kick + hat sabiendo que suenan los dos" << "\n\n";
        for (auto sc : { "kick+hat", "kick+hat-desfase", "caja-suave", "fantasmas", "mezcla" })
        {
            if (! onlyScenarios.isEmpty() && ! onlyScenarios.contains (sc))
                continue;
            OracleStats st;
            juce::Random rs (31 + seedOffset);
            for (const auto& loop : makeScenario (sc, lib, acoustic, loopsPerScenario, rs))
                addOracle (st, loop, juce::SystemStats::getEnvironmentVariable ("BS_ORACLE_LARSNET", "1").getIntValue() != 0);
            const auto report = oracleReport (st, sc);
            std::cout << report << std::endl;
            md << report;
        }
    }

    // --- Diagnostico por etapas (FAST y HQ con los mismos loops) ----------------------------
    if (sections.contains ("diagnostico"))
    {
        md << "### Diagnostico por etapas\n\n";
        for (auto sc : { "kick+hat", "kick+hat-desfase", "caja-suave", "fantasmas", "mezcla", "hats-suaves", "stem-kick" })
        {
            if (! onlyScenarios.isEmpty() && ! onlyScenarios.contains (sc))
                continue;
            for (auto sep : kickSnareModes)
            {
                auto o = opts;
                o.separation = sep;
                DiagStats st;
                juce::Random rs (31 + seedOffset);
                for (const auto& loop : makeScenario (sc, lib, acoustic, loopsPerScenario, rs))
                {
                    AnalysisTrace trace;
                    o.trace = &trace;
                    const auto res = DrumAnalyzer::analyze (loop.rec, o);
                    addDiagnosis (st, loop, res, trace, detectorSensOf (o));
                }
                const auto report = diagnosisReport (st, juce::String (sc) + " - " + getSeparationName (sep));
                std::cout << report << std::endl;
                md << report;
            }
        }
    }

    // --- Perilla de sensibilidad (deteccion) ------------------------------------------------
    if (sections.contains ("sensibilidad"))
    {
        juce::Random r2 (77);
        const auto mez = makeScenario ("mezcla", lib, acoustic, loopsPerScenario / 2, r2);
        const auto soft = makeScenario ("hats-suaves", lib, acoustic, loopsPerScenario / 2, r2);
        const auto gh = makeScenario ("fantasmas", lib, acoustic, loopsPerScenario / 2, r2);
        md << "### Perilla de sensibilidad\n\n| Sensibilidad | Trozos por loop (mezcla) | Encontrados | Trozos falsos | F1 | Hats -18/-27 dB | Hats -27/-36 dB | Fantasmas encontradas |\n|---|---|---|---|---|---|---|---|\n";
        for (float sv : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
        {
            auto o = opts;
            o.sensitivity = sv;
            DetStats dm, dg;
            HatStats h;
            int slices = 0;
            for (const auto& loop : mez) { const auto res = DrumAnalyzer::analyze (loop.rec, o); dm.add (loop, res.slices); slices += (int) res.slices.size(); }
            for (const auto& loop : soft) addHats (h, loop, DrumAnalyzer::analyze (loop.rec, o).slices, detectorSensOf (o));
            for (const auto& loop : gh) dg.add (loop, DrumAnalyzer::analyze (loop.rec, o).slices);
            const double perLoop = (double) slices / juce::jmax ((size_t) 1, mez.size());
            std::cout << "  sensibilidad " << num (sv, 2) << ": trozos/loop " << num (perLoop, 1) << "  encontrados " << num (DetStats::pct (dm.found, dm.events))
                      << " %  falsos " << num (DetStats::pct (dm.falseSlices, dm.slices)) << " %  F1 " << num (dm.microF1() * 100.0) << "  hats -18/-27 "
                      << num (DetStats::pct (h.recognised[1], h.n[1])) << " %  -27/-36 " << num (DetStats::pct (h.recognised[2], h.n[2])) << " %  fantasmas "
                      << num (DetStats::pct (dg.ghostFound, dg.ghosts)) << " %\n";
            md << "| " << num (sv, 2) << " | " << num (perLoop, 1) << " | " << num (DetStats::pct (dm.found, dm.events)) << " % | " << num (DetStats::pct (dm.falseSlices, dm.slices))
               << " % | " << num (dm.microF1() * 100.0) << " | " << num (DetStats::pct (h.recognised[1], h.n[1])) << " % | " << num (DetStats::pct (h.recognised[2], h.n[2]))
               << " % | " << num (DetStats::pct (dg.ghostFound, dg.ghosts)) << " % |\n";
        }
        md << "\n";
    }

    // --- Perilla de intensidad (dado) --------------------------------------------------------
    if (sections.contains ("intensidad"))
    {
        const auto s = generatorSession();
        md << "### Perilla de intensidad\n\nCambio de ritmo frente a lo que sonaba (0 = igual, 1 = nada en comun) y golpes frente a los de antes, con 12 tiradas por valor.\n\n"
           << "| Genero | Modo | 0 % | 25 % | 50 % | 75 % | 100 % | Golpes 0 % | Golpes 100 % |\n|---|---|---|---|---|---|---|---|---|\n";
        for (auto style : { StyleId::None, StyleId::House, StyleId::Rock, StyleId::HipHop, StyleId::Salsa })
            for (auto mode : { GenMode::Variation, GenMode::Fill, GenMode::Chaos })
            {
                GeneratorSettings set;
                set.style = style;
                set.mode = mode;
                set.fillLength = FillLength::OneBar;
                juce::String row = "| " + getStyleName (style) + " | " + getModeName (mode) + " |";
                juce::String console = "  " + juce::String (getStyleName (style)).paddedRight (' ', 18) + getModeName (mode).paddedRight (' ', 10);
                std::array<double, 5> dens {}, fromZero {};
                std::vector<Pattern> atZero;
                {
                    auto z = set;
                    z.intensity = 0.0f;
                    for (int k = 0; k < 12; ++k) atZero.push_back (PatternGenerator::generate (s, s.pattern, z, 0, 0, (juce::uint32) (300 + k)));
                }
                int idx = 0;
                for (float in : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
                {
                    set.intensity = in;
                    const auto zone = PatternGenerator::getTargetZone (s, set, 0, 0);
                    double change = 0, density = 0, d0 = 0;
                    int baseHits = 0;
                    for (const auto& h : s.pattern.hits) baseHits += inZone (h.ppq, zone) ? 1 : 0;
                    for (int k = 0; k < 12; ++k)
                    {
                        const auto p = PatternGenerator::generate (s, s.pattern, set, 0, 0, (juce::uint32) (300 + k));
                        change += PatternGenerator::rhythmDistance (s, p, s.pattern, zone);
                        d0 += PatternGenerator::rhythmDistance (s, p, atZero[(size_t) k], zone);
                        int hits = 0;
                        for (const auto& h : p.hits) hits += inZone (h.ppq, zone) ? 1 : 0;
                        density += (double) hits / juce::jmax (1, baseHits);
                    }
                    fromZero[(size_t) idx] = d0 / 12.0;
                    dens[(size_t) idx++] = density / 12.0;
                    row << " " << num (change / 12.0, 2) << " |";
                    console << num (change / 12.0, 2).paddedLeft (' ', 6);
                }
                row << " " << num (dens[0], 2) << " | " << num (dens[4], 2) << " |\n";
                console << "   golpes " << num (dens[0], 2) << " -> " << num (dens[4], 2) << "   frente a 0 %:";
                for (auto v : fromZero) console << " " << num (v, 2);
                md << row;
                std::cout << console << "\n";
            }
        md << "\n";
    }

    // --- Fills frente a fills reales ---------------------------------------------------------
    if (sections.contains ("fills"))
        auditFills (gmdRoot, md);
    if (sections.contains ("fillskit"))
        auditFillKits (gmdRoot, midiEval, md);

    // --- Grooves frente a grooves reales de la biblioteca MIDI -------------------------------
    if (sections.contains ("grooves"))
        auditGrooves (midiEval, md);
    if (sections.contains ("fillsbib"))
        auditLibraryFills (midiEval, md);

    // --- Inventario de cada genero en el plugin (para docs/GENEROS_ESPECIFICACION.md) -------
    if (sections.contains ("catalogo"))
    {
        std::map<juce::String, int> libFills, gmdFills;
        for (int m = 0; m < getNumFillMotifs(); ++m)
            (juce::String (getFillMotif (m).style) == "lib" ? libFills : gmdFills)[getFillMotif (m).family] += 1;
        md << "### Inventario por genero\n\n| Genero | Key | Aprox. | Grooves escritos | Grooves de la biblioteca | Fills escritos | Fills de la biblioteca | Estado |\n|---|---|---|---|---|---|---|---|\n";
        for (int i = 1; i < (int) StyleId::Count; ++i)
        {
            const auto id = (StyleId) i;
            const auto& st = getStyle (id);
            int written = 0, played = 0;
            for (const auto& g : getLibrary (id).grooves) (juce::String (g.family).startsWith ("lib:") ? played : written) += 1;
            const auto* pending = getPendingReason (id);
            const auto row = juce::String (st.name) + " | " + st.key + " | " + (st.approx ? "si" : "no") + " | " + juce::String (written) + " | " + juce::String (played)
                           + " | " + juce::String ((int) getLibrary (id).fills.size()) + " | " + juce::String (libFills[st.key]) + " | "
                           + (pending != nullptr ? juce::String ("pendiente: ") + pending : juce::String ("activo"));
            std::cout << "  " << row << "\n";
            md << "| " << row << " |\n";
        }
        md << "\n";
    }

    // --- Sin genero frente a caos ------------------------------------------------------------
    if (sections.contains ("singenero"))
    {
        const auto s = generatorSession();
        md << "### Sin genero frente a caos (24 tiradas)\n\n| Modo | Intens. | Cambio | Ritmos distintos | Apoyos (kick en 1, backbeat) | Sincopa (kick y caja fuera de corchea) | Golpes | Repeticion entre compases | Golpes amontonados |\n|---|---|---|---|---|---|---|---|---|\n";
        for (auto [style, mode, label] : { std::tuple<StyleId, GenMode, const char*> { StyleId::None, GenMode::Variation, "Sin genero" },
                                           { StyleId::None, GenMode::Chaos, "Caos" }, { StyleId::House, GenMode::Variation, "House (referencia)" },
                                           { StyleId::Rock, GenMode::Variation, "Rock (referencia)" } })
            for (float in : { 0.3f, 0.6f, 0.9f })
            {
                const auto c = creative (s, style, mode, in);
                std::cout << "  " << juce::String (label).paddedRight (' ', 19) << num (in * 100.0, 0) << " %  cambio " << num (c.change, 2) << "  distintos "
                          << c.distinct << "/24  apoyos " << num (c.anchors * 100.0) << " %  sincopa " << num (c.sync * 100.0) << " %  golpes x" << num (c.density, 2)
                          << "  repeticion " << num (c.repetition, 2) << "  amontonados " << num (c.collisions, 1) << "\n";
                md << "| " << label << " | " << num (in * 100.0, 0) << " % | " << num (c.change, 2) << " | " << c.distinct << " / 24 | " << num (c.anchors * 100.0)
                   << " % | " << num (c.sync * 100.0) << " % | x" << num (c.density, 2) << " | " << num (c.repetition, 2) << " | " << num (c.collisions, 1) << " |\n";
            }
        md << "\n";
    }

    // --- Ejemplos de audio para escuchar (antes y despues con el mismo kit) ----------------
    if (sections.contains ("demos") && demoDir != juce::File())
    {
        demoDir.createDirectory();
        juce::Random rd (4242);
        // Bateria completa con samples reales de maquinas no vistas: kick, caja, hats, 3 toms,
        // crash, ride y percusion latina.
        std::vector<Placement> pl;
        auto kick = lib.pick (DrumClass::Kick, rd), snare = lib.pick (DrumClass::Snare, rd), hat = lib.pick (DrumClass::ClosedHat, rd);
        auto open = lib.pick (DrumClass::OpenHat, rd), crash = lib.pick (DrumClass::Crash, rd), ride = lib.pick (DrumClass::Ride, rd);
        auto conga = lib.pick (DrumClass::Conga, rd), cowbell = lib.pick (DrumClass::Cowbell, rd);
        std::vector<const Sound*> toms;
        for (int k = 0; k < 3; ++k) if (auto t = lib.pick (DrumClass::Tom, rd)) toms.push_back (t);
        for (int st = 0; st < 4 * 16; ++st)
        {
            const int s16 = st % 16, bar = st / 16;
            if (s16 == 0 || s16 == 10 || (bar % 2 == 1 && s16 == 7)) pl.push_back ({ (double) st, kick, 0.0f, false });
            if (s16 == 4 || s16 == 12) pl.push_back ({ (double) st, snare, -1.0f, false });
            if (s16 % 2 == 0 && ! (bar == 3 && s16 == 14)) pl.push_back ({ (double) st, hat, s16 % 4 == 0 ? -8.0f : -12.0f, false });
            if (bar == 3 && s16 == 14 && open != nullptr) pl.push_back ({ (double) st, open, -8.0f, false });
            if (st == 0 && crash != nullptr) pl.push_back ({ (double) st, crash, -4.0f, false });
            if (bar == 2 && s16 % 4 == 2 && ride != nullptr) pl.push_back ({ (double) st, ride, -12.0f, false });
            if (bar == 1 && (s16 == 3 || s16 == 11) && conga != nullptr) pl.push_back ({ (double) st, conga, -8.0f, false });
            if (bar == 1 && s16 == 6 && cowbell != nullptr) pl.push_back ({ (double) st, cowbell, -12.0f, false });
            if (bar == 3 && s16 >= 12 && ! toms.empty()) pl.push_back ({ (double) st, toms[(size_t) ((s16 - 12) * (int) toms.size() / 4)], -3.0f, false });
        }
        auto loop = render (pl, 100.0, 4, "demo", rd);
        Session s;
        s.recording = loop.rec;
        const auto res = DrumAnalyzer::analyze (loop.rec, opts);
        s.slices = res.slices;
        s.recording.layers = res.layers;
        s.pattern = PatternOps::makeOriginal (s.recording, s.slices);
        Exporter::writeWav (Exporter::render (s, Groove {}), rate, demoDir.getChildFile ("00 original.wav"));

        int n = 1;
        for (auto style : { StyleId::None, StyleId::Rock, StyleId::Funk, StyleId::Jazz, StyleId::HipHop, StyleId::Reggae,
                            StyleId::Salsa, StyleId::BossaNova, StyleId::House, StyleId::Trap, StyleId::DnB })
            for (int k = 0; k < 2; ++k)
            {
                GeneratorSettings set;
                set.style = style;
                set.intensity = 0.6f;
                set.mode = GenMode::Variation;
                std::vector<Pattern> none;
                auto p = PatternGenerator::generateDistinct (s, s.pattern, set, 0, 0, (juce::uint32) (900 + k * 17), none);
                set.mode = GenMode::Fill;
                set.fillLength = FillLength::OneBar;
                auto withFill = s;
                withFill.pattern = PatternGenerator::generate (s, p, set, 0, 0, (juce::uint32) (1900 + k * 31));
                const auto audio = Exporter::render (withFill, Groove {});
                juce::AudioBuffer<float> twice (audio.getNumChannels(), audio.getNumSamples() * 2);
                for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                {
                    twice.copyFrom (ch, 0, audio, ch, 0, audio.getNumSamples());
                    twice.copyFrom (ch, audio.getNumSamples(), audio, ch, 0, audio.getNumSamples());
                }
                const auto name = juce::String (n++).paddedLeft ('0', 2) + " " + getStyleName (style).removeCharacters ("/()") + " " + juce::String (k + 1) + ".wav";
                Exporter::writeWav (twice, rate, demoDir.getChildFile (name));
            }
        std::cout << "  demos: " << n - 1 << " ejemplos en " << demoDir.getFullPathName() << "\n";
    }

    if (mdOut != juce::File())
        mdOut.replaceWithText (md);
    return 0;
}
