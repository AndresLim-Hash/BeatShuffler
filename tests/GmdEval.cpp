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

    Uso: BeatShufflerGmdEval <carpeta groove> <salida.md> [--particion test|validation|train|todas]
         [--compases 8] [--trozos 2] [--max N] [--separacion fast|hq|off] [--sensibilidad 0.5]
         [--tipo beat|fill|todos] [--oido 0|1] [--parte 1/4]
*/

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/StemSeparator.h"
#include "dsp/HitListener.h"
#include "dsp/DrumAnalyzer.h"
#include "dsp/OnsetNet.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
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

    struct Note { double t = 0.0; int family = FamOther; int velocity = 0; int number = 0; };
    struct Hit  { double t = 0.0; int family = FamOther; DrumClass cls = DrumClass::Perc; double from = 0.0, to = 0.0; bool layer = false; float electronic = -1.0f; };

    struct Stats
    {
        std::array<int, numFamilies> truth {}, tp {}, fp {};
        std::array<std::vector<double>, numFamilies> err;          // ms, detectado - real
        std::array<int, 4> snareN {}, snareHit {}, snareAsHat {};  // por velocidad
        int hatOnKick = 0, hatOnKickHit = 0, kickWithHat = 0, kickWithHatHit = 0;
        int kickWithSnare = 0, kickWithSnareHit = 0, snareWithKick = 0, snareWithKickHit = 0;
        int hatAlone = 0, hatAloneHit = 0, hatOnSnare = 0, hatOnSnareHit = 0;
        int snareOnly = 0, kickOnSnareOnly = 0;
        std::map<juce::String, int> otherClasses;                  // instrumentos que no son de bateria
        std::array<std::map<juce::String, int>, numFamilies> missedAs;   // golpe real no encontrado: que hay en su sitio
        std::array<std::map<juce::String, int>, 4> snareMissedIn;        // caja no encontrada: en el trozo de que instrumento suena
        bool continuousStems = false;                                     // los golpes suenan desde stems continuos (sin trozos de la mezcla)
        int segments = 0, files = 0;
        double seconds = 0.0, analysisSeconds = 0.0;
    };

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

    void evaluate (Stats& st, const std::vector<Note>& notes, const std::vector<Hit>& hits)
    {
        constexpr double tol = 0.05, together = 0.03;
        std::vector<int> noteMatched (notes.size(), -1);   // golpe detectado de la nota
        std::vector<bool> hitMatched (hits.size(), false);
        for (int f = 0; f < numFamilies; ++f)
        {
            if (f == FamOther) continue;
            const auto m = match (notes, hits, f, tol);
            for (size_t h = 0; h < hits.size(); ++h)
                if (m[h] >= 0)
                {
                    noteMatched[(size_t) m[h]] = (int) h;
                    hitMatched[h] = true;
                    st.err[(size_t) f].push_back ((hits[h].t - notes[(size_t) m[h]].t) * 1000.0);
                }
        }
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
            if (note.family == FamKick && noteNear (note.t, FamSnare, together))
            {
                ++st.kickWithSnare;
                st.kickWithSnareHit += hit ? 1 : 0;
            }
            if (note.family == FamSnare && noteNear (note.t, FamKick, together))
            {
                ++st.snareWithKick;
                st.snareWithKickHit += hit ? 1 : 0;
            }
        }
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
        if (st.continuousStems)
            s << "(no aplica: con stems continuos cada golpe suena desde el stem de su tipo, no desde un trozo de la mezcla)\n";
        for (int b = 0; b < 4 && ! st.continuousStems; ++b)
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
        s << "Kick y caja a la vez: kick encontrado " << pct (st.kickWithSnareHit, st.kickWithSnare) << ", caja encontrada "
          << pct (st.snareWithKickHit, st.snareWithKick) << " (" << st.kickWithSnare << ")\n";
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
}

int main (int argc, char* argv[])
{
    if (argc < 3)
    {
        std::cout << "Uso: BeatShufflerGmdEval <carpeta groove> <salida.md> [--particion test] [--compases 8] [--trozos 2] [--max N] [--separacion fast] [--sensibilidad 0.5] [--tipo todos]\n";
        return 1;
    }
    const juce::File root { juce::String (argv[1]) };
    const juce::File out { juce::String (argv[2]) };
    juce::String split = "todas", type = "todos", sep = "fast";
    int bars = 8, segmentsPerFile = 2, maxFiles = 100000;
    float sensitivity = 0.5f;
    bool detectorOnly = false, learnedOnsets = true, learnedLayers = true;
    unsigned families = AnalysisOptions().learnedOnsetFamilies;
    bool secondEar = true;
    juce::File dumpFile;       // --volcar: cada golpe real (R), cada golpe encontrado (G) y lo que oye HitListener (A)
    int part = 0, parts = 1;   // --parte 2/4: uno de cada 4 archivos, para repartir la medida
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
        else if (k == "--detector") detectorOnly = v == "solo";
        else if (k == "--volcar") dumpFile = juce::File (v);
        else if (k == "--oido") secondEar = v.getIntValue() != 0;
        else if (k == "--parte")
        {
            part = v.upToFirstOccurrenceOf ("/", false, false).getIntValue() - 1;
            parts = juce::jmax (1, v.fromFirstOccurrenceOf ("/", false, false).getIntValue());
        }
        else if (k == "--golpes-red") learnedOnsets = v.getIntValue() != 0;
        else if (k == "--capas-red") learnedLayers = v.getIntValue() != 0;
        else if (k == "--familias-red")
        {
            families = 0;
            const juce::String letters = "KSHTC";   // kick, caja, hat, tom, platos
            for (auto ch : v) if (letters.indexOfChar (ch) >= 0) families |= 1u << letters.indexOfChar (ch);
        }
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

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    AnalysisOptions options;
    options.sensitivity = sensitivity;
    options.separation = sep == "hq" ? SeparationMode::HQ : sep == "off" ? SeparationMode::Off : SeparationMode::Fast;
    options.learnedOnsets = learnedOnsets;
    options.secondEar = secondEar;
    options.learnedLayers = learnedLayers;
    options.learnedOnsetFamilies = families;

    std::map<juce::String, Stats> byType;   // "beat", "fill"
    Stats all;
    int files = 0;
    for (int li = 1; li < lines.size() && files < maxFiles; ++li)
    {
        const auto row = splitCsv (lines[li]);
        if ((int) row.size() < (int) header.size() || row[(size_t) cAudio].isEmpty() || row[(size_t) cSig] != "4-4")
            continue;
        if (split != "todas" && row[(size_t) cSplit] != split) continue;
        if (type != "todos" && row[(size_t) cType] != type) continue;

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
                    notes.push_back ({ e->message.getTimeStamp(), familyOfNote (e->message.getNoteNumber()), e->message.getVelocity(), e->message.getNoteNumber() });
        std::sort (notes.begin(), notes.end(), [] (const Note& a, const Note& b) { return a.t < b.t; });

        const double sr = reader->sampleRate, bpm = row[(size_t) cBpm].getDoubleValue();
        const double barSec = 4.0 * 60.0 / bpm, total = (double) reader->lengthInSamples / sr;
        const int segBars = juce::jmin (bars, (int) std::floor (total / barSec));
        if (segBars < 1 || bpm <= 0.0)
            continue;
        ++files;
        if (files % parts != part)
            continue;
        auto& typeStats = byType[row[(size_t) cType]];
        ++typeStats.files;
        ++all.files;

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

            AnalysisTrace trace;
            if (dumpFile != juce::File())
                options.trace = &trace;
            const auto began = juce::Time::getMillisecondCounterHiRes();
            std::vector<Hit> hits;
            if (detectorOnly)
            {
                // La red por instrumento sola, sin el analizador (sus familias son las mismas)
                std::vector<float> mono ((size_t) length, 0.0f);
                for (int ch = 0; ch < buffer->getNumChannels(); ++ch)
                    for (int i = 0; i < (int) length; ++i)
                        mono[(size_t) i] += buffer->getSample (ch, i) / (float) buffer->getNumChannels();
                for (const auto& o : OnsetNet::detect (mono.data(), (int) length, sr))
                    hits.push_back ({ (double) o.sample / sr, o.family, DrumClass::Perc, 0.0, 0.0, false });
            }
            else
            {
                const auto result = DrumAnalyzer::analyze (rec, options);
                typeStats.continuousStems = typeStats.continuousStems || result.continuousStems;
                all.continuousStems = all.continuousStems || result.continuousStems;
                for (const auto& s : result.slices)
                    hits.push_back ({ (double) (s.start + s.attack) / sr, familyOfClass (s.cls), s.cls,
                                      (double) s.start / sr, (double) (s.start + s.length) / sr, s.isLayer(), s.electronic });
            }
            const double took = (juce::Time::getMillisecondCounterHiRes() - began) / 1000.0;
            std::vector<Note> segNotes;
            for (const auto& n : notes)
                if (n.t >= t0 && n.t < t1) segNotes.push_back ({ n.t - t0, n.family, n.velocity, n.number });

            if (dumpFile != juce::File())
            {
                juce::String text;
                text << "I " << row[(size_t) cAudio].replaceCharacter (' ', '_') << "#" << k << " " << (t1 - t0) << "\n";
                for (const auto& n : segNotes)
                    text << "R " << n.t << " " << n.family << " " << n.velocity << " " << n.number << "\n";
                for (const auto& h : hits)
                    text << "G " << h.t << " " << getClassName (h.cls).replaceCharacter (' ', '_') << " " << h.family << " " << (int) h.layer << " " << h.electronic << "\n";
                for (const auto& t : trace.slices)
                    text << "T " << (double) (t.start + t.attack) / sr << " " << t.scores[(size_t) DrumClass::ClosedHat] + t.scores[(size_t) DrumClass::OpenHat] << " "
                         << t.scores[(size_t) DrumClass::Ride] << " " << t.scores[(size_t) DrumClass::Crash] << " " << t.scores[(size_t) DrumClass::Snare] << " " << t.scores[(size_t) DrumClass::Tom] << "\n";
                std::vector<float> mono ((size_t) length, 0.0f);
                for (int ch = 0; ch < buffer->getNumChannels(); ++ch)
                    juce::FloatVectorOperations::addWithMultiply (mono.data(), buffer->getReadPointer (ch), 1.0f / (float) buffer->getNumChannels(), (int) length);
                const auto heard = HitListener::listen (mono.data(), (int) length, sr);
                for (int f = 0; f < heard.frames; ++f)
                {
                    text << "A";
                    for (int g = 0; g < HitListener::numFamilies; ++g)
                        text << " " << juce::String (heard.at (f, g), 3);
                    text << "\n";
                }
                dumpFile.appendText (text);
            }

            for (auto* st : { &typeStats, &all })
            {
                evaluate (*st, segNotes, hits);
                ++st->segments;
                st->seconds += t1 - t0;
                st->analysisSeconds += took;
            }
        }
        if (files % 25 == 0)
            std::cout << "  " << files << " interpretaciones" << std::endl;
    }

    juce::String md;
    md << "## Groove MIDI Dataset: deteccion frente al MIDI tocado ("
       << (detectorOnly ? juce::String ("solo el detector por instrumento") : "separacion " + sep + ", golpes de la red " + (learnedOnsets ? "si" : "no")
                                                                              + ", capas de la red " + (learnedLayers ? "si" : "no"))
       << ", sensibilidad " << juce::String (sensitivity, 2) << ", particion " << split << ", trozos de " << bars << " compases)\n\n";
    md << report (all, "Todo");
    for (const auto& [t, st] : byType)
        md << report (st, t == "beat" ? "Grooves (beat)" : "Fills (fill)");
    out.replaceWithText (md);
    std::cout << md << std::endl;
    return 0;
}
