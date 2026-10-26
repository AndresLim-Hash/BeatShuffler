/*
    Validacion de la deteccion con bateria tocada de verdad: Groove MIDI Dataset (Magenta,
    CC BY 4.0; Gillick et al., 2019). Cada interpretacion trae el audio del modulo Roland
    TD-11 y su MIDI exacto, asi que el MIDI dice que golpes hay y cuando.

    Se cortan trozos de N compases (como los que graba el plugin), se analizan igual que en
    el plugin y cada golpe detectado se compara con las notas del MIDI:
      - precision / recall / F1 por instrumento (kick, caja, hat, tom, platos), +-50 ms
      - caja por velocidad (las fantasmas son las de velocidad baja)
      - cajas que acaban como hat (problema B) y kicks inventados sobre cajas solas
      - hat sobre el kick frente a hat solo (problema A1)
      - platos por separado (ride, campana del ride, crash) y etapa a etapa con el registro
        del analizador (AnalysisOptions::trace): detector, red sola, grupo, tipo final, capas
      - hats detectados que no son ningun hat real: que suena en su sitio

    Uso: BeatShufflerGmdEval <carpeta groove> <salida.md> [--particion test|validation|train|todas]
         [--compases 8] [--trozos 2] [--max N] [--separacion fast|hq|off] [--sensibilidad 0.5]
         [--tipo beat|fill|todos] [--hilos N] [--csv golpes.csv] [--variantes 1]
    --csv: una fila por plato y por hat real, con lo que paso en cada etapa y los rasgos del
    trozo que vio la red (para estudiar las causas fuera de la herramienta).
    --variantes 1: ademas, lo que diria la red con los mismos trozos cambiando un rasgo: sin
    restar la cola del golpe anterior, y con la caida medida sobre la envolvente suavizada
    (experimentos de diagnostico; el analizador no cambia).
    --hilos: trozos en paralelo (el resultado no depende del numero de hilos).
*/

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/DrumAnalyzer.h"
#include "dsp/HitClassifier.h"
#include "dsp/NeuralClassifier.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
#include <thread>
#include <tuple>

using namespace bs;

namespace
{
    enum Family { FamKick, FamSnare, FamHat, FamTom, FamCymbal, FamOther, numFamilies };
    const char* familyNames[] = { "Kick", "Caja", "Hat", "Tom", "Platos", "Otro" };

    // Mapa de notas del Roland TD-11 en el dataset (README de Magenta)
    int familyOfNote (int note)
    {
        switch (note)
        {
            case 36: return FamKick;
            case 38: case 40: case 37: return FamSnare;
            case 42: case 22: case 44: case 46: case 26: return FamHat;
            case 48: case 50: case 45: case 47: case 43: case 58: return FamTom;
            case 49: case 55: case 57: case 52: case 51: case 59: case 53: return FamCymbal;
            default: return FamOther;
        }
    }

    // Platos del TD-11: ride (arco 51, borde 59), campana del ride (53) y crash (49/55, 57/52)
    enum CymbalKind { CymRide, CymBell, CymCrash, numCymbalKinds };
    const char* cymbalNames[] = { "Ride (51/59)", "Campana del ride (53)", "Crash (49/55/57/52)" };

    int cymbalKindOf (int note)
    {
        switch (note)
        {
            case 51: case 59: return CymRide;
            case 53: return CymBell;
            case 49: case 55: case 57: case 52: return CymCrash;
            default: return -1;
        }
    }

    juce::String noteKind (int note)
    {
        switch (note)
        {
            case 51: case 59: return "ride";
            case 53: return "campana";
            case 49: case 55: case 57: case 52: return "crash";
            case 42: case 22: return "hat";
            case 46: case 26: return "hat-abierto";
            case 44: return "hat-pedal";
            default: return familyNames[familyOfNote (note)];
        }
    }

    int familyOfClass (DrumClass c)
    {
        switch (c)
        {
            case DrumClass::Kick: return FamKick;
            case DrumClass::Snare: case DrumClass::Clap: case DrumClass::Rim: return FamSnare;
            case DrumClass::ClosedHat: case DrumClass::OpenHat: case DrumClass::Shaker: return FamHat;
            case DrumClass::Tom: return FamTom;
            case DrumClass::Ride: case DrumClass::Crash: return FamCymbal;
            default: return FamOther;
        }
    }

    bool isCymbal (DrumClass c) { return c == DrumClass::Ride || c == DrumClass::Crash; }

    struct Note { double t = 0.0; int family = FamOther; int velocity = 0; int pitch = 0; };
    struct Hit  { double t = 0.0; int family = FamOther; DrumClass cls = DrumClass::Perc; double from = 0.0, to = 0.0; bool layer = false; };

    struct Stats
    {
        std::array<int, numFamilies> truth {}, tp {}, fp {};
        std::array<std::vector<double>, numFamilies> err;          // ms, detectado - real
        std::array<int, 4> snareN {}, snareHit {}, snareAsHat {};  // por velocidad
        int hatOnKick = 0, hatOnKickHit = 0, kickWithHat = 0, kickWithHatHit = 0;
        int hatAlone = 0, hatAloneHit = 0, hatOnSnare = 0, hatOnSnareHit = 0;
        int snareOnly = 0, kickOnSnareOnly = 0;
        std::map<juce::String, int> otherClasses;                  // instrumentos que no son de bateria
        std::array<std::map<juce::String, int>, numFamilies> missedAs;   // golpe real no encontrado: que hay en su sitio
        std::array<std::map<juce::String, int>, 4> snareMissedIn;        // caja no encontrada: en el trozo de que instrumento suena
        int segments = 0, files = 0;
        double seconds = 0.0, analysisSeconds = 0.0;
    };

    /** Platos etapa a etapa (indice: CymbalKind). */
    struct CymbalStats
    {
        std::array<int, numCymbalKinds> n {}, found {}, asRide {}, asCrash {}, slice {}, netCym {}, netTopCym {},
                                        ownCym {}, groupCym {}, mainCym {}, layerCym {};
        std::array<std::vector<float>, numCymbalKinds> netCymbal, netHat;      // red sola, golpes con trozo propio
        std::array<std::map<juce::String, std::pair<int, int>>, numCymbalKinds> context;   // golpes, encontrados
        std::array<std::map<juce::String, int>, numCymbalKinds> netTop, lost, layerWhy, lane;
        std::map<juce::String, int> fakeHatAt;     // hats detectados que no son ningun hat real: que suena en su sitio
        int fakeHats = 0;
        std::array<std::map<juce::String, int>, numFamilies> falseAt;   // lo mismo para cada instrumento
        int segmentsWithCymbal = 0, segmentsWithTemplates = 0;
        int featureChecks = 0, featureSame = 0;    // rasgos recalculados frente a la red del analizador
        // --variantes: por tipo de nota y contexto (solo / con otro), red con y sin restar la cola
        struct Variant { int n = 0, cym = 0, cymNoTail = 0, hatTop = 0, hatTopNoTail = 0, cymTopNoTail = 0, cymSmooth = 0, hatTopSmooth = 0;
                         std::vector<float> decay, smoothDecay; };
        std::map<juce::String, Variant> variants;
    };

    float median (std::vector<float> v)
    {
        if (v.empty()) return 0.0f;
        std::nth_element (v.begin(), v.begin() + (std::ptrdiff_t) (v.size() / 2), v.end());
        return v[v.size() / 2];
    }

    /** Experimento (--variantes): caida a -20 dB de los agudos (derivada) sobre la envolvente
        suavizada ~10 ms, como la de los sonidos graves en HitClassifier, en vez de bloques de
        1 ms (donde manda el chasquido del palo de un ride). Sin restar la cola anterior; si no
        llega a caer antes del siguiente golpe, se extrapola la pendiente (como el extractor). */
    float smoothBrightDecay (const std::vector<float>& mono, juce::int64 start, juce::int64 length, double sr)
    {
        const int block = juce::jmax (8, (int) std::round (sr * 0.001));
        const int n = (int) (juce::jmin (length, (juce::int64) (1.5 * sr)) / block);
        if (n < 12 || start < 1)
            return 0.0f;
        std::vector<float> e ((size_t) n), sm ((size_t) n);
        for (int b = 0; b < n; ++b)
        {
            double acc = 0.0;
            for (int i = 0; i < block; ++i)
            {
                const auto k = (size_t) (start + b * block + i);
                const double d = mono[k] - mono[k - 1];
                acc += d * d;
            }
            e[(size_t) b] = (float) (acc / block);
        }
        for (int b = 0; b < n; ++b)
        {
            const int lo = juce::jmax (0, b - 4), hi = juce::jmin (n - 1, b + 5);
            double acc = 0.0;
            for (int j = lo; j <= hi; ++j) acc += e[(size_t) j];
            sm[(size_t) b] = (float) std::sqrt (acc / (hi - lo + 1));
        }
        int peak = 0;
        for (int b = 1; b < juce::jmin (n, 50); ++b)
            if (sm[(size_t) b] > sm[(size_t) peak]) peak = b;
        for (int b = peak + 1; b < n; ++b)
            if (sm[(size_t) b] < 0.1f * sm[(size_t) peak])
                return (float) (b - peak) * 0.001f;
        const float observed = (float) (n - peak) * 0.001f;
        const float endLevel = (sm[(size_t) n - 1] + sm[(size_t) n - 2] + sm[(size_t) n - 3]) / 3.0f;
        const float elapsed = (float) (n - 2 - peak) * 0.001f;
        if (endLevel > 0.0f && endLevel < 0.95f * sm[(size_t) peak] && elapsed > 0.0f)
            return juce::jmax (observed, juce::jmin (juce::jmax (0.25f, 4.0f * observed), std::log (10.0f) / (std::log (sm[(size_t) peak] / endLevel) / elapsed)));
        return juce::jmax (0.25f, 4.0f * observed);
    }

    /** La red sola como la usa el analizador. */
    NeuralClassifier::Scores netOf (const HitFeatures& f)
    {
        return NeuralClassifier::analyse (f).classes;
    }

    int velocityBin (int v) { return v < 32 ? 0 : v < 64 ? 1 : v < 96 ? 2 : 3; }
    const char* velocityNames[] = { "1-31", "32-63", "64-95", "96-127" };

    juce::String pct (int a, int b) { return b > 0 ? juce::String (100.0 * a / b, 1) + " %" : juce::String ("-"); }

    std::vector<juce::String> splitCsv (const juce::String& line)
    {
        juce::StringArray parts;
        parts.addTokens (line, ",", "\"");
        std::vector<juce::String> v;
        for (auto& p : parts) v.push_back (p.unquoted().trim());
        return v;
    }

    /** Asigna cada golpe detectado a lo sumo a una nota de su familia (la mas cercana, +-tol). */
    std::vector<int> match (const std::vector<Note>& notes, const std::vector<Hit>& hits, int family, double tol)
    {
        std::vector<int> noteOfHit (hits.size(), -1);
        std::vector<std::tuple<double, int, int>> pairs;   // distancia, nota, golpe
        for (size_t n = 0; n < notes.size(); ++n)
        {
            if (notes[n].family != family) continue;
            for (size_t h = 0; h < hits.size(); ++h)
                if (hits[h].family == family && std::abs (hits[h].t - notes[n].t) <= tol)
                    pairs.push_back ({ std::abs (hits[h].t - notes[n].t), (int) n, (int) h });
        }
        std::sort (pairs.begin(), pairs.end());
        std::vector<bool> usedNote (notes.size(), false);
        for (auto& [d, n, h] : pairs)
            if (! usedNote[(size_t) n] && noteOfHit[(size_t) h] < 0)
            {
                usedNote[(size_t) n] = true;
                noteOfHit[(size_t) h] = n;
            }
        return noteOfHit;
    }

    struct Matching
    {
        std::vector<int> noteMatched;   // golpe detectado de cada nota (-1: no encontrada)
        std::vector<bool> hitMatched;
    };

    constexpr double tol = 0.05, together = 0.03;

    Matching matchAll (const std::vector<Note>& notes, const std::vector<Hit>& hits)
    {
        Matching m { std::vector<int> (notes.size(), -1), std::vector<bool> (hits.size(), false) };
        for (int f = 0; f < numFamilies; ++f)
        {
            if (f == FamOther) continue;
            const auto noteOfHit = match (notes, hits, f, tol);
            for (size_t h = 0; h < hits.size(); ++h)
                if (noteOfHit[h] >= 0)
                {
                    m.noteMatched[(size_t) noteOfHit[h]] = (int) h;
                    m.hitMatched[h] = true;
                }
        }
        return m;
    }

    void evaluate (Stats& st, const std::vector<Note>& notes, const std::vector<Hit>& hits, const Matching& m)
    {
        const auto& noteMatched = m.noteMatched;
        const auto& hitMatched = m.hitMatched;
        for (size_t h = 0; h < hits.size(); ++h)
            if (hitMatched[h])
                for (size_t n = 0; n < notes.size(); ++n)
                    if (noteMatched[n] == (int) h)
                        st.err[(size_t) hits[h].family].push_back ((hits[h].t - notes[n].t) * 1000.0);
        for (size_t n = 0; n < notes.size(); ++n)
            if (notes[n].family != FamOther)
            {
                ++st.truth[(size_t) notes[n].family];
                st.tp[(size_t) notes[n].family] += noteMatched[n] >= 0 ? 1 : 0;
            }
        for (size_t h = 0; h < hits.size(); ++h)
        {
            if (hits[h].family == FamOther)
                ++st.otherClasses[getClassName (hits[h].cls)];
            else if (! hitMatched[h])
                ++st.fp[(size_t) hits[h].family];
        }

        auto noteNear = [&] (double t, int family, double w)
        {
            for (const auto& n : notes) if (n.family == family && std::abs (n.t - t) <= w) return true;
            return false;
        };
        auto unmatchedHitNear = [&] (double t, int family, double w)
        {
            for (size_t h = 0; h < hits.size(); ++h)
                if (hits[h].family == family && ! hitMatched[h] && std::abs (hits[h].t - t) <= w) return true;
            return false;
        };

        for (size_t n = 0; n < notes.size(); ++n)
        {
            const auto& note = notes[n];
            const bool hit = noteMatched[n] >= 0;
            if (! hit && note.family != FamOther)
            {
                std::set<int> near;
                for (const auto& h : hits)
                    if (std::abs (h.t - note.t) <= together) near.insert (h.family);
                juce::String what;
                for (int f : near) what << (what.isEmpty() ? "" : " + ") << familyNames[f];
                ++st.missedAs[(size_t) note.family][what.isEmpty() ? juce::String ("nada (ningun golpe en +-30 ms)") : what];
            }
            if (note.family == FamSnare)
            {
                const int b = velocityBin (note.velocity);
                ++st.snareN[(size_t) b];
                st.snareHit[(size_t) b] += hit ? 1 : 0;
                // Caja no encontrada, y en su sitio un hat que no corresponde a ningun hat real
                if (! hit && ! noteNear (note.t, FamHat, tol) && unmatchedHitNear (note.t, FamHat, together))
                    ++st.snareAsHat[(size_t) b];
                // Caja no encontrada: su sonido queda dentro del trozo que la contiene (su carril)
                if (! hit)
                {
                    juce::String where = "ningun trozo";
                    for (const auto& h : hits)
                        if (! h.layer && h.from <= note.t && note.t < h.to) where = familyNames[h.family];
                    ++st.snareMissedIn[(size_t) b][where];
                }
                // Caja sola (sin kick cerca): se invento un kick?
                if (! noteNear (note.t, FamKick, tol))
                {
                    ++st.snareOnly;
                    st.kickOnSnareOnly += unmatchedHitNear (note.t, FamKick, together) ? 1 : 0;
                }
            }
            else if (note.family == FamHat)
            {
                const bool onKick = noteNear (note.t, FamKick, together), onSnare = noteNear (note.t, FamSnare, together);
                if (onKick) { ++st.hatOnKick; st.hatOnKickHit += hit ? 1 : 0; }
                else if (onSnare) { ++st.hatOnSnare; st.hatOnSnareHit += hit ? 1 : 0; }
                else { ++st.hatAlone; st.hatAloneHit += hit ? 1 : 0; }
            }
            else if (note.family == FamKick && noteNear (note.t, FamHat, together))
            {
                ++st.kickWithHat;
                st.kickWithHatHit += hit ? 1 : 0;
            }
        }
    }

    /** Un trozo de N compases analizado (lo hace un hilo; se cuenta despues, en orden). */
    struct Segment
    {
        juce::String type, name;
        double sampleRate = 44100.0, seconds = 0.0, took = 0.0;
        std::vector<Note> notes;
        std::vector<Hit> hits;
        AnalysisTrace trace;
        std::vector<HitFeatures> features;   // rasgos de cada trozo del registro (lo que vio la red)
        std::vector<double> length;          // duracion de cada trozo del registro, s
        std::vector<bool> same;              // la red da lo mismo con esos rasgos (no: el trozo se partio despues)
        std::vector<NeuralClassifier::Scores> netNoTail;   // --variantes: la red con rasgos sin restar la cola anterior
        std::vector<NeuralClassifier::Scores> netSmooth;   // --variantes: la red con la caida medida sobre la envolvente suavizada
        std::vector<float> smoothDecay, decay;              // esa caida y la de siempre, s
        int featureChecks = 0, featureSame = 0;
    };

    /** Trozo del registro cuyo ataque cae a +-w de t (el mas cercano), o -1. */
    int traceAt (const Segment& seg, double sr, double t, double w)
    {
        int best = -1;
        double bestD = w;
        for (size_t i = 0; i < seg.trace.slices.size(); ++i)
        {
            const auto& s = seg.trace.slices[i];
            const double d = std::abs ((double) (s.start + s.attack) / sr - t);
            if (d <= bestD) { bestD = d; best = (int) i; }
        }
        return best;
    }

    juce::String contextOf (const std::vector<Note>& notes, size_t n)
    {
        std::set<int> near;
        for (size_t k = 0; k < notes.size(); ++k)
            if (k != n && notes[k].family != FamOther && std::abs (notes[k].t - notes[n].t) <= together)
                near.insert (notes[k].family);
        if (near.empty()) return "solo";
        juce::String s = "con ";
        bool first = true;
        for (int f : near) { s << (first ? "" : " + ") << familyNames[f]; first = false; }
        return s;
    }

    juce::String csvSafe (juce::String s) { return s.replaceCharacter (',', ' ').replaceCharacter ('\n', ' '); }

    void evaluateCymbals (CymbalStats& st, const Segment& seg, double sr, const Matching& m, juce::MemoryOutputStream* csv)
    {
        const auto& notes = seg.notes;
        const auto& hits = seg.hits;
        const auto& tr = seg.trace;
        st.featureChecks += seg.featureChecks;
        st.featureSame += seg.featureSame;

        bool anyCymbal = false;
        for (const auto& n : notes) anyCymbal = anyCymbal || n.family == FamCymbal;
        if (anyCymbal)
        {
            ++st.segmentsWithCymbal;
            st.segmentsWithTemplates += tr.templates[(size_t) DrumClass::Ride] + tr.templates[(size_t) DrumClass::Crash] > 0 ? 1 : 0;
        }

        // Golpes detectados que no son ningun golpe real de su instrumento: que suena en su
        // sitio (+-30 ms). Para el hat, ademas, aparte (es lo que pedia el diagnostico).
        for (size_t h = 0; h < hits.size(); ++h)
        {
            if (hits[h].family == FamOther || m.hitMatched[h])
                continue;
            std::set<juce::String> near;
            for (const auto& n : notes)
                if (std::abs (n.t - hits[h].t) <= together && n.family != FamOther)
                    near.insert (n.family == FamCymbal ? noteKind (n.pitch) : juce::String (familyNames[n.family]));
            juce::String what;
            for (const auto& w : near) what << (what.isEmpty() ? "" : " + ") << w;
            if (what.isEmpty()) what = "nada";
            ++st.falseAt[(size_t) hits[h].family][what];
            if (hits[h].family == FamHat)
            {
                ++st.fakeHats;
                ++st.fakeHatAt[what];
            }
        }

        for (size_t n = 0; n < notes.size(); ++n)
        {
            const auto& note = notes[n];
            const int kind = cymbalKindOf (note.pitch);
            if (kind < 0 && note.family != FamHat)
                continue;

            const int h = m.noteMatched[n];
            const bool found = h >= 0;
            const int ti = traceAt (seg, sr, note.t, together);
            const SliceTrace* t = ti >= 0 ? &tr.slices[(size_t) ti] : nullptr;
            const auto ctx = contextOf (notes, n);

            bool layerAdded = false;
            juce::String layerInfo;
            if (t != nullptr)
                for (const auto& l : t->layers)
                    if (isCymbal (l.cls))
                    {
                        layerAdded = layerAdded || l.added;
                        layerInfo << (layerInfo.isEmpty() ? "" : " / ") << getClassName (l.cls) << ": " << l.why
                                  << (l.added ? " (anadida)" : " (no: " + juce::String (l.value, 2) + ")");
                    }

            if (t != nullptr && ! seg.netNoTail.empty())
            {
                auto cymOf = [] (const NeuralClassifier::Scores& sc) { return juce::jmax (sc[(size_t) DrumClass::Ride], sc[(size_t) DrumClass::Crash]) >= 0.5f; };
                auto topOf = [] (const NeuralClassifier::Scores& sc) { return (DrumClass) std::distance (sc.begin(), std::max_element (sc.begin(), sc.end())); };
                const auto& nt = seg.netNoTail[(size_t) ti];
                auto& v = st.variants[noteKind (note.pitch) + (ctx == "solo" ? " solo" : " con otro")];
                ++v.n;
                v.cym += cymOf (t->net) ? 1 : 0;
                v.cymNoTail += cymOf (nt) ? 1 : 0;
                v.hatTop += topOf (t->net) == DrumClass::ClosedHat || topOf (t->net) == DrumClass::OpenHat ? 1 : 0;
                v.hatTopNoTail += topOf (nt) == DrumClass::ClosedHat || topOf (nt) == DrumClass::OpenHat ? 1 : 0;
                v.cymTopNoTail += isCymbal (topOf (nt)) ? 1 : 0;
                const auto& sm = seg.netSmooth[(size_t) ti];
                v.cymSmooth += cymOf (sm) ? 1 : 0;
                v.hatTopSmooth += topOf (sm) == DrumClass::ClosedHat || topOf (sm) == DrumClass::OpenHat ? 1 : 0;
                v.decay.push_back (seg.decay[(size_t) ti]);
                v.smoothDecay.push_back (seg.smoothDecay[(size_t) ti]);
            }

            if (kind >= 0)
            {
                const auto k = (size_t) kind;
                ++st.n[k];
                st.found[k] += found ? 1 : 0;
                if (found)
                {
                    st.asRide[k] += hits[(size_t) h].cls == DrumClass::Ride ? 1 : 0;
                    st.asCrash[k] += hits[(size_t) h].cls == DrumClass::Crash ? 1 : 0;
                }
                auto& c = st.context[k][ctx];
                ++c.first;
                c.second += found ? 1 : 0;

                if (t == nullptr)
                {
                    juce::String where = "ningun trozo";
                    for (const auto& x : hits)
                        if (! x.layer && x.from <= note.t && note.t < x.to) where = familyNames[x.family];
                    ++st.lane[k][where];
                    if (! found) ++st.lost[k]["detector: sin trozo propio (suena en el trozo anterior)"];
                }
                else
                {
                    ++st.slice[k];
                    const float netC = juce::jmax (t->net[(size_t) DrumClass::Ride], t->net[(size_t) DrumClass::Crash]);
                    const float netH = juce::jmax (t->net[(size_t) DrumClass::ClosedHat], t->net[(size_t) DrumClass::OpenHat], t->net[(size_t) DrumClass::Shaker]);
                    st.netCymbal[k].push_back (netC);
                    st.netHat[k].push_back (netH);
                    st.netCym[k] += netC >= 0.5f ? 1 : 0;
                    const auto top = (DrumClass) std::distance (t->net.begin(), std::max_element (t->net.begin(), t->net.end()));
                    st.netTopCym[k] += isCymbal (top) ? 1 : 0;
                    ++st.netTop[k][getClassName (top)];
                    st.ownCym[k] += isCymbal (t->own) ? 1 : 0;
                    st.groupCym[k] += isCymbal (t->clusterDecision) ? 1 : 0;
                    st.mainCym[k] += isCymbal (t->cls) ? 1 : 0;
                    st.layerCym[k] += layerAdded ? 1 : 0;

                    if (! found)
                    {
                        juce::String why;
                        if (isCymbal (t->cls) || layerAdded)
                            why = "es plato en el analisis, pero no casa (+-50 ms)";
                        else if (netC < 0.5f && ! isCymbal (top))
                            why = "red sola: no es plato (lo mas probable: " + getClassName (top) + ")";
                        else if (! isCymbal (t->own))
                            why = "red: plato, pero gana " + getClassName (t->own) + " (pesa mas en el ritmo)";
                        else if (! isCymbal (t->cls))
                            why = "propio: plato; tipo final " + getClassName (t->cls) + " (" + t->why + ", grupo de "
                                + juce::String (t->clusterSize) + ": " + getClassName (t->clusterDecision) + ")";
                        else
                            why = "otro";
                        ++st.lost[k][why];
                        if (! isCymbal (t->cls))
                            ++st.layerWhy[k][layerInfo.isEmpty() ? juce::String ("no se miro como capa") : layerInfo];
                    }
                }
            }

            if (csv != nullptr)
            {
                auto& o = *csv;
                o << csvSafe (seg.name) << "," << juce::String (note.t, 3) << "," << noteKind (note.pitch) << "," << note.pitch << ","
                  << note.velocity << "," << csvSafe (ctx) << "," << (found ? 1 : 0) << ","
                  << (found ? getClassName (hits[(size_t) h].cls) : juce::String()) << ",";
                if (t == nullptr)
                {
                    juce::String where = "ningun trozo";
                    for (const auto& x : hits)
                        if (! x.layer && x.from <= note.t && note.t < x.to) where = getClassName (x.cls);
                    o << "0," << where << "\n";
                    continue;
                }
                const auto& f = seg.features[(size_t) ti];
                o << "1," << getClassName (t->cls) << "," << juce::String (seg.length[(size_t) ti] * 1000.0, 1) << "," << (f.truncated ? 1 : 0) << ","
                  << juce::String (f.decaySec, 3) << "," << juce::String (f.attackSec, 4) << "," << juce::String (f.centroidHz, 0) << ","
                  << juce::String (f.flatness, 3) << "," << juce::String (f.hiTonality, 1) << "," << juce::String (f.mid, 3) << ","
                  << juce::String (f.high, 3) << "," << juce::String (f.air, 3) << "," << juce::String (f.framesAvailable, 2) << ","
                  << juce::String (f.peak, 4) << "," << juce::String (f.gapSec, 3) << "," << (seg.same[(size_t) ti] ? 1 : 0);
                for (auto c : { DrumClass::Ride, DrumClass::Crash, DrumClass::ClosedHat, DrumClass::OpenHat, DrumClass::Shaker,
                                DrumClass::Kick, DrumClass::Snare, DrumClass::Tom })
                    o << "," << juce::String (t->net[(size_t) c], 3);
                for (auto c : { DrumClass::Ride, DrumClass::Crash, DrumClass::ClosedHat, DrumClass::OpenHat })
                    o << "," << juce::String (t->scores[(size_t) c], 3);
                o << "," << getClassName (t->own) << "," << t->cluster << "," << t->clusterSize << "," << getClassName (t->clusterDecision)
                  << "," << csvSafe (t->why) << "," << csvSafe (layerInfo) << "," << tr.templates[(size_t) DrumClass::Ride]
                  << "," << tr.templates[(size_t) DrumClass::Crash] << "," << tr.templates[(size_t) DrumClass::ClosedHat];
                for (auto p : f.profile) o << "," << juce::String (p, 1);
                for (auto p : f.timeProfile) o << "," << juce::String (p, 3);
                o << "\n";
            }
        }
    }

    juce::String csvHeader()
    {
        juce::String s = "trozo,t,tipo,nota,velocidad,contexto,encontrado,como,trozo_propio,tipo_final,dur_ms,truncado,caida,ataque,centroide,"
                         "planitud,tonal_agudos,medios,agudos,aire,momentos,pico,hueco,rasgos_iguales,"
                         "red_ride,red_crash,red_hat,red_hat_abierto,red_shaker,red_kick,red_caja,red_tom,"
                         "fin_ride,fin_crash,fin_hat,fin_hat_abierto,propio,grupo,tam_grupo,decision_grupo,por_que,capas,"
                         "plantillas_ride,plantillas_crash,plantillas_hat";
        for (int i = 0; i < HitFeatures::numProfileBands; ++i) s << ",perfil" << i;
        for (int i = 0; i < HitFeatures::numTimeBands * HitFeatures::numTimeFrames; ++i) s << ",tiempo" << i;
        return s + "\n";
    }

    juce::String top (const std::map<juce::String, int>& m, int total, size_t count)
    {
        std::vector<std::pair<int, juce::String>> v;
        for (const auto& [w, n] : m) v.push_back ({ n, w });
        std::sort (v.rbegin(), v.rend());
        juce::String s;
        for (size_t i = 0; i < v.size() && i < count; ++i) s << " " << v[i].second << " " << pct (v[i].first, total) << ";";
        return s;
    }

    juce::String reportCymbals (const CymbalStats& st)
    {
        juce::String s;
        s << "### Platos etapa a etapa\n\n";
        s << "Rasgos recalculados iguales a los que vio la red del analizador: " << st.featureSame << " de " << st.featureChecks << " trozos\n\n";
        s << "| Etapa | " << cymbalNames[0] << " | " << cymbalNames[1] << " | " << cymbalNames[2] << " |\n|---|---|---|---|\n";
        auto row = [&] (const char* name, const std::array<int, numCymbalKinds>& v, bool ofSlice)
        {
            s << "| " << name;
            for (int k = 0; k < numCymbalKinds; ++k) s << " | " << pct (v[(size_t) k], ofSlice ? st.slice[(size_t) k] : st.n[(size_t) k]);
            s << " |\n";
        };
        s << "| Golpes reales";
        for (int k = 0; k < numCymbalKinds; ++k) s << " | " << st.n[(size_t) k];
        s << " |\n";
        row ("Encontrados como plato (recall)", st.found, false);
        row ("... como Ride", st.asRide, false);
        row ("... como Crash", st.asCrash, false);
        row ("Con trozo propio (el detector vio un golpe a +-30 ms)", st.slice, false);
        row ("De esos: red sola, plato >= 0,5", st.netCym, true);
        row ("De esos: red sola, lo mas probable es un plato", st.netTopCym, true);
        row ("De esos: decision propia (red + biblioteca + peso ritmico) = plato", st.ownCym, true);
        row ("De esos: decision de su grupo = plato", st.groupCym, true);
        row ("De esos: tipo final = plato", st.mainCym, true);
        row ("De esos: plato anadido como capa", st.layerCym, true);
        s << "| Red sola, mediana plato / hat";
        for (int k = 0; k < numCymbalKinds; ++k)
            s << " | " << juce::String (median (st.netCymbal[(size_t) k]), 2) << " / " << juce::String (median (st.netHat[(size_t) k]), 2);
        s << " |\n\n";

        for (int k = 0; k < numCymbalKinds; ++k)
        {
            const auto kk = (size_t) k;
            int lost = 0, noSlice = 0;
            for (const auto& [w, n] : st.lost[kk]) lost += n;
            for (const auto& [w, n] : st.lane[kk]) noSlice += n;
            s << "**" << cymbalNames[k] << "**\n\n";
            s << "- Por contexto (golpes, encontrados):";
            std::vector<std::pair<int, juce::String>> v;
            for (const auto& [w, c] : st.context[kk]) v.push_back ({ c.first, w });
            std::sort (v.rbegin(), v.rend());
            for (size_t i = 0; i < v.size() && i < 6; ++i)
                s << " " << v[i].second << " " << v[i].first << " (" << pct (st.context[kk].at (v[i].second).second, v[i].first) << ");";
            s << "\n- Red sola, lo mas probable:" << top (st.netTop[kk], st.slice[kk], 5) << "\n";
            s << "- No encontrados (" << lost << "), donde se pierden:" << top (st.lost[kk], lost, 8) << "\n";
            int layerN = 0;
            for (const auto& [w, n] : st.layerWhy[kk]) layerN += n;
            s << "- No encontrados con trozo de otro tipo, capas de plato (" << layerN << "):" << top (st.layerWhy[kk], layerN, 5) << "\n";
            s << "- Sin trozo propio (" << noSlice << "), suenan en el carril de:" << top (st.lane[kk], noSlice, 5) << "\n\n";
        }

        if (! st.variants.empty())
        {
            s << "Red sola con los rasgos de siempre frente a rasgos sin restar la cola del golpe anterior (mismos trozos):\n\n"
              << "| Nota real | Trozos | Plato >= 0,5 | Plato >= 0,5 sin restar la cola | Hat lo mas probable | Hat lo mas probable sin restar | Plato lo mas probable sin restar "
                 "| Caida, mediana: de siempre / envolvente suavizada (ms) | Plato >= 0,5 con la caida suavizada | Hat lo mas probable con la caida suavizada |\n|---|---|---|---|---|---|---|---|---|---|\n";
            for (const auto& [name, v] : st.variants)
                s << "| " << name << " | " << v.n << " | " << pct (v.cym, v.n) << " | " << pct (v.cymNoTail, v.n) << " | " << pct (v.hatTop, v.n)
                  << " | " << pct (v.hatTopNoTail, v.n) << " | " << pct (v.cymTopNoTail, v.n) << " | " << juce::String (1000.0f * median (v.decay), 0)
                  << " / " << juce::String (1000.0f * median (v.smoothDecay), 0) << " | " << pct (v.cymSmooth, v.n) << " | " << pct (v.hatTopSmooth, v.n) << " |\n";
            s << "\n";
        }
        s << "Trozos con algun plato: " << st.segmentsWithCymbal << "; con alguna plantilla de plato (golpe limpio y seguro): "
          << st.segmentsWithTemplates << "\n\n";
        s << "Hats detectados que no son ningun hat real (" << st.fakeHats << "), que suena en su sitio (+-30 ms):"
          << top (st.fakeHatAt, st.fakeHats, 10) << "\n\n";
        s << "Golpes falsos de cada instrumento, que suena en su sitio (+-30 ms):\n\n";
        for (int f = 0; f < FamOther; ++f)
        {
            int total = 0;
            for (const auto& [w, n] : st.falseAt[(size_t) f]) total += n;
            if (total > 0)
                s << "- " << familyNames[f] << " (" << total << "):" << top (st.falseAt[(size_t) f], total, 8) << "\n";
        }
        s << "\n";
        return s;
    }

    juce::String report (const Stats& st, const juce::String& title)
    {
        juce::String s;
        s << "### " << title << "\n\n";
        s << st.files << " interpretaciones, " << st.segments << " trozos, " << juce::String (st.seconds / 60.0, 1)
          << " min de audio (analisis: " << juce::String (st.analysisSeconds, 0) << " s)\n\n";
        s << "| Instrumento | Golpes reales | Encontrados (recall) | Precision | F1 | Falsos | Error de posicion, ms (mediana) |\n|---|---|---|---|---|---|---|\n";
        for (int f = 0; f < FamOther; ++f)
        {
            const int t = st.truth[(size_t) f], tp = st.tp[(size_t) f], fp = st.fp[(size_t) f];
            const double p = tp + fp > 0 ? (double) tp / (tp + fp) : 0.0, r = t > 0 ? (double) tp / t : 0.0;
            auto e = st.err[(size_t) f];
            std::sort (e.begin(), e.end());
            s << "| " << familyNames[f] << " | " << t << " | " << pct (tp, t) << " | " << pct (tp, tp + fp) << " | "
              << (p + r > 0 ? juce::String (200.0 * p * r / (p + r), 1) : juce::String ("-")) << " | " << fp << " | "
              << (e.empty() ? juce::String ("-") : juce::String (e[e.size() / 2], 1)) << " |\n";
        }
        s << "\nCaja por velocidad del MIDI (las fantasmas son las de velocidad baja):\n\n"
          << "| Velocidad | Cajas | Encontradas como caja | No encontradas y en su sitio un hat que no existe |\n|---|---|---|---|\n";
        for (int b = 0; b < 4; ++b)
            s << "| " << velocityNames[b] << " | " << st.snareN[(size_t) b] << " | " << pct (st.snareHit[(size_t) b], st.snareN[(size_t) b])
              << " | " << pct (st.snareAsHat[(size_t) b], st.snareN[(size_t) b]) << " |\n";
        s << "\nCajas no encontradas: en el trozo de que instrumento queda su sonido (ese es su carril):\n\n";
        for (int b = 0; b < 4; ++b)
        {
            int missed = 0;
            for (const auto& [w, n] : st.snareMissedIn[(size_t) b]) missed += n;
            if (missed == 0) continue;
            s << "- " << velocityNames[b] << " (" << missed << "):";
            for (const auto& [w, n] : st.snareMissedIn[(size_t) b]) s << " " << w << " " << pct (n, missed) << ";";
            s << "\n";
        }
        s << "\nHat encontrado: solo " << pct (st.hatAloneHit, st.hatAlone) << " (" << st.hatAlone << ")  |  sobre un kick "
          << pct (st.hatOnKickHit, st.hatOnKick) << " (" << st.hatOnKick << ")  |  sobre una caja " << pct (st.hatOnSnareHit, st.hatOnSnare)
          << " (" << st.hatOnSnare << ")\n";
        s << "Kick encontrado cuando lleva un hat encima: " << pct (st.kickWithHatHit, st.kickWithHat) << " (" << st.kickWithHat << ")\n";
        s << "Kick inventado sobre cajas solas: " << pct (st.kickOnSnareOnly, st.snareOnly) << " (" << st.snareOnly << " cajas)\n";
        s << "\nGolpes reales no encontrados: que se detecto en su sitio (+-30 ms):\n\n";
        for (int f = 0; f < FamOther; ++f)
        {
            std::vector<std::pair<int, juce::String>> v;
            int missed = 0;
            for (const auto& [what, n] : st.missedAs[(size_t) f]) { v.push_back ({ n, what }); missed += n; }
            if (missed == 0) continue;
            std::sort (v.rbegin(), v.rend());
            s << "- " << familyNames[f] << " (" << missed << "):";
            for (size_t i = 0; i < v.size() && i < 5; ++i) s << " " << v[i].second << " " << pct (v[i].first, missed) << ";";
            s << "\n";
        }
        if (! st.otherClasses.empty())
        {
            s << "Golpes con un tipo que no es de bateria (el dataset solo tiene bateria):";
            for (const auto& [name, n] : st.otherClasses) s << " " << name << " " << n << ";";
            s << "\n";
        }
        return s + "\n";
    }

    struct Job { int row = 0, file = 0, segment = 0; };
}

int main (int argc, char* argv[])
{
    if (argc < 3)
    {
        std::cout << "Uso: BeatShufflerGmdEval <carpeta groove> <salida.md> [--particion test] [--compases 8] [--trozos 2] [--max N] [--separacion fast] [--sensibilidad 0.5] [--tipo todos] [--hilos N] [--csv golpes.csv]\n";
        return 1;
    }
    const juce::File root { juce::String (argv[1]) };
    const juce::File out { juce::String (argv[2]) };
    juce::String split = "todas", type = "todos", sep = "fast", csvPath;
    bool variants = false;
    int bars = 8, segmentsPerFile = 2, maxFiles = 100000, threads = juce::jmax (1, (int) std::thread::hardware_concurrency());
    float sensitivity = 0.5f;
    for (int i = 3; i + 1 < argc; i += 2)
    {
        const juce::String k (argv[i]), v (argv[i + 1]);
        if (k == "--particion") split = v;
        else if (k == "--compases") bars = juce::jmax (1, v.getIntValue());
        else if (k == "--trozos") segmentsPerFile = juce::jmax (1, v.getIntValue());
        else if (k == "--max") maxFiles = v.getIntValue();
        else if (k == "--separacion") sep = v;
        else if (k == "--sensibilidad") sensitivity = (float) v.getDoubleValue();
        else if (k == "--tipo") type = v;
        else if (k == "--hilos") threads = juce::jmax (1, v.getIntValue());
        else if (k == "--csv") csvPath = v;
        else if (k == "--variantes") variants = v == "1";
    }

    juce::StringArray lines;
    root.getChildFile ("info.csv").readLines (lines);
    if (lines.size() < 2)
    {
        std::cout << "No encuentro info.csv en " << root.getFullPathName() << "\n";
        return 1;
    }
    const auto header = splitCsv (lines[0]);
    auto col = [&] (const char* name) { for (size_t i = 0; i < header.size(); ++i) if (header[i] == name) return (int) i; return -1; };
    const int cBpm = col ("bpm"), cType = col ("beat_type"), cSig = col ("time_signature"), cMidi = col ("midi_filename"),
              cAudio = col ("audio_filename"), cSplit = col ("split");

    AnalysisOptions options;
    options.sensitivity = sensitivity;
    options.separation = sep == "hq" ? SeparationMode::HQ : sep == "off" ? SeparationMode::Off : SeparationMode::Fast;

    // Interpretaciones que entran (mismo criterio y orden que antes: los resultados no
    // dependen del numero de hilos)
    std::vector<std::vector<juce::String>> rows;
    for (int li = 1; li < lines.size() && (int) rows.size() < maxFiles; ++li)
    {
        auto row = splitCsv (lines[li]);
        if ((int) row.size() < (int) header.size() || row[(size_t) cAudio].isEmpty() || row[(size_t) cSig] != "4-4")
            continue;
        if (split != "todas" && row[(size_t) cSplit] != split) continue;
        if (type != "todos" && row[(size_t) cType] != type) continue;
        const double bpm = row[(size_t) cBpm].getDoubleValue();
        const auto audioFile = root.getChildFile (row[(size_t) cAudio]);
        const auto midiFile = root.getChildFile (row[(size_t) cMidi]);
        if (bpm <= 0.0 || ! audioFile.existsAsFile() || ! midiFile.existsAsFile())
            continue;
        rows.push_back (std::move (row));
    }

    // Cada interpretacion es un trabajo (sus trozos van juntos)
    std::vector<std::vector<Segment>> results (rows.size());
    std::vector<char> usable (rows.size(), 0);   // (no vector<bool>: sus bits comparten palabra entre hilos)
    std::atomic<int> next { 0 }, done { 0 };
    auto worker = [&]
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        for (int r = next++; r < (int) rows.size(); r = next++)
        {
            const auto& row = rows[(size_t) r];
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (root.getChildFile (row[(size_t) cAudio])));
            juce::FileInputStream midiIn (root.getChildFile (row[(size_t) cMidi]));
            juce::MidiFile midi;
            if (reader == nullptr || ! midiIn.openedOk() || ! midi.readFrom (midiIn))
                continue;
            midi.convertTimestampTicksToSeconds();
            std::vector<Note> notes;
            for (int t = 0; t < midi.getNumTracks(); ++t)
                for (const auto* e : *midi.getTrack (t))
                    if (e->message.isNoteOn() && e->message.getVelocity() > 0)
                        notes.push_back ({ e->message.getTimeStamp(), familyOfNote (e->message.getNoteNumber()), e->message.getVelocity(),
                                           e->message.getNoteNumber() });
            std::sort (notes.begin(), notes.end(), [] (const Note& a, const Note& b) { return a.t < b.t; });

            const double sr = reader->sampleRate, bpm = row[(size_t) cBpm].getDoubleValue();
            const double barSec = 4.0 * 60.0 / bpm, total = (double) reader->lengthInSamples / sr;
            const int segBars = juce::jmin (bars, (int) std::floor (total / barSec));
            if (segBars < 1)
                continue;
            usable[(size_t) r] = 1;

            HitClassifier classifier (sr);
            for (int k = 0; k < segmentsPerFile; ++k)
            {
                const double t0 = k * segBars * barSec, t1 = t0 + segBars * barSec;
                if (t1 > total + 1.0e-6) break;
                const auto start = (juce::int64) std::llround (t0 * sr), length = (juce::int64) std::llround ((t1 - t0) * sr);
                auto buffer = std::make_shared<juce::AudioBuffer<float>> ((int) reader->numChannels, (int) length);
                reader->read (buffer.get(), 0, (int) length, start, true, true);

                Recording rec;
                rec.audio = buffer;
                rec.sampleRate = sr;
                rec.bpm = bpm;
                rec.bars = segBars;

                Segment seg;
                seg.type = row[(size_t) cType];
                seg.sampleRate = sr;
                seg.name = row[(size_t) cAudio].upToLastOccurrenceOf (".", false, false) + "#" + juce::String (k);
                auto o = options;
                o.trace = &seg.trace;
                const auto began = juce::Time::getMillisecondCounterHiRes();
                const auto result = DrumAnalyzer::analyze (rec, o);
                seg.took = (juce::Time::getMillisecondCounterHiRes() - began) / 1000.0;
                seg.seconds = t1 - t0;

                for (const auto& s : result.slices)
                    seg.hits.push_back ({ (double) (s.start + s.attack) / sr, familyOfClass (s.cls), s.cls,
                                          (double) s.start / sr, (double) (s.start + s.length) / sr, s.isLayer() });
                for (const auto& n : notes)
                    if (n.t >= t0 && n.t < t1) seg.notes.push_back ({ n.t - t0, n.family, n.velocity, n.pitch });

                // Rasgos de cada trozo como los calculo el analizador: desde su inicio (1 ms antes
                // del ataque) hasta el inicio del siguiente
                std::vector<float> mono ((size_t) length, 0.0f);
                for (int ch = 0; ch < buffer->getNumChannels(); ++ch)
                {
                    const float* src = buffer->getReadPointer (ch);
                    for (int i = 0; i < (int) length; ++i)
                        mono[(size_t) i] += src[i] / (float) buffer->getNumChannels();
                }
                const auto pre = (juce::int64) std::lround (0.001 * sr);
                const auto& ts = seg.trace.slices;
                for (size_t i = 0; i < ts.size(); ++i)
                {
                    const auto onset = ts[i].start + juce::jmax ((juce::int64) 0, (juce::int64) ts[i].attack - pre);
                    const auto end = i + 1 < ts.size() ? ts[i + 1].start + juce::jmax ((juce::int64) 0, (juce::int64) ts[i + 1].attack - pre) : length;
                    const auto prev = i > 0 ? ts[i - 1].start + juce::jmax ((juce::int64) 0, (juce::int64) ts[i - 1].attack - pre) : (juce::int64) 0;
                    seg.features.push_back (classifier.extract (mono, onset, end - onset, onset - prev));
                    seg.length.push_back ((double) (end - onset) / sr);
                    const auto net = netOf (seg.features.back());
                    float diff = 0.0f;
                    for (size_t c = 0; c < net.size(); ++c) diff = juce::jmax (diff, std::abs (net[c] - ts[i].net[c]));
                    ++seg.featureChecks;
                    seg.featureSame += diff < 1.0e-3f ? 1 : 0;
                    seg.same.push_back (diff < 1.0e-3f);
                    if (variants)
                    {
                        // Sin restar la cola del golpe anterior (envolvente, espectro y mapa
                        // espectro-temporal); el contexto del inicio y el hueco, como siempre
                        auto g = classifier.extract (mono, onset, end - onset, 0);
                        g.onsetContrast = seg.features.back().onsetContrast;
                        g.gapSec = seg.features.back().gapSec;
                        seg.netNoTail.push_back (netOf (g));
                        auto h = seg.features.back();
                        seg.decay.push_back (h.decaySec);
                        h.decaySec = smoothBrightDecay (mono, onset, end - onset, sr);
                        seg.smoothDecay.push_back (h.decaySec);
                        seg.netSmooth.push_back (netOf (h));
                    }
                }
                results[(size_t) r].push_back (std::move (seg));
            }
            const int d = ++done;
            if (d % 50 == 0)
                std::cout << "  " << d << " interpretaciones" << std::endl;
        }
    };
    {
        std::vector<std::thread> pool;
        for (int t = 0; t < threads; ++t)
            pool.emplace_back (worker);
        for (auto& t : pool)
            t.join();
    }

    std::map<juce::String, Stats> byType;   // "beat", "fill"
    Stats all;
    CymbalStats cymbals;
    juce::MemoryOutputStream csv;   // (juce::String crece sin reserva: con decenas de MB tardaria horas)
    if (csvPath.isNotEmpty())
        csv << csvHeader();
    for (size_t r = 0; r < rows.size(); ++r)
    {
        if (! usable[r])
            continue;
        const auto& typeName = rows[r][(size_t) cType];
        auto& typeStats = byType[typeName];
        ++typeStats.files;
        ++all.files;
        for (const auto& seg : results[r])
        {
            const auto m = matchAll (seg.notes, seg.hits);
            for (auto* st : { &typeStats, &all })
            {
                evaluate (*st, seg.notes, seg.hits, m);
                ++st->segments;
                st->seconds += seg.seconds;
                st->analysisSeconds += seg.took;
            }
            evaluateCymbals (cymbals, seg, seg.sampleRate, m, csvPath.isNotEmpty() ? &csv : nullptr);
        }
    }

    juce::String md;
    md << "## Groove MIDI Dataset: deteccion frente al MIDI tocado (separacion " << sep << ", sensibilidad "
       << juce::String (sensitivity, 2) << ", particion " << split << ", trozos de " << bars << " compases)\n\n";
    md << report (all, "Todo");
    md << reportCymbals (cymbals);
    for (const auto& [t, st] : byType)
        md << report (st, t == "beat" ? "Grooves (beat)" : "Fills (fill)");
    out.replaceWithText (md);
    if (csvPath.isNotEmpty())
        juce::File (csvPath).replaceWithData (csv.getData(), csv.getDataSize());
    std::cout << md << std::endl;
    return 0;
}
