// Prueba del motor sin DAW: simula el transporte de un host, graba un loop de
// bateria sintetico con golpes en posiciones conocidas y comprueba grabacion,
// deteccion, clasificacion, reproduccion sincronizada y guardado.

#include <juce_audio_basics/juce_audio_basics.h>
#include "model/ScenePatterns.h"
#include "dsp/SyncRecorder.h"
#include "dsp/DrumAnalyzer.h"
#include "dsp/HitClassifier.h"
#include "dsp/NeuralClassifier.h"
#include "dsp/LayerSeparator.h"
#include "dsp/UserLearning.h"
#include "dsp/HitListener.h"
#include "model/Pattern.h"
#include "gen/PatternGenerator.h"
#include "gen/GrooveLibrary.h"
#include "export/Exporter.h"
#include <functional>
#include <map>
#include <map>
#include <set>
#include <juce_audio_formats/juce_audio_formats.h>
#include <tuple>
#include "dsp/PatternPlayer.h"
#include "model/SessionState.h"
#include <iostream>
#include <random>

using namespace bs;

namespace
{
    constexpr double sr = 48000.0;
    constexpr double bpm = 120.0;
    constexpr double spq = sr * 60.0 / bpm;   // muestras por negra
    constexpr int blockSize = 512;

    int failures = 0;

    void check (bool ok, const juce::String& what)
    {
        std::cout << (ok ? "  [OK]   " : "  [FALLO] ") << what << std::endl;
        if (! ok)
            ++failures;
    }

    struct Hit { double ppq; DrumClass cls; };

    // Patron de 1 compas (4/4) que se repite; posiciones en negras.
    const std::vector<Hit> barPattern = {
        { 0.0,  DrumClass::Kick },
        { 0.5,  DrumClass::ClosedHat },
        { 1.0,  DrumClass::Snare },
        { 1.5,  DrumClass::ClosedHat },
        { 2.0,  DrumClass::Kick },
        { 2.5,  DrumClass::OpenHat },
        { 3.0,  DrumClass::Clap },
        { 3.5,  DrumClass::ClosedHat },
    };

    std::vector<float> synth (DrumClass cls, std::mt19937& rng)
    {
        std::uniform_real_distribution<float> noise (-1.0f, 1.0f);
        std::vector<float> out;
        auto len = [&] (double s) { out.assign ((size_t) (s * sr), 0.0f); };

        switch (cls)
        {
            case DrumClass::Kick:
            {
                len (0.35);
                double phase = 0.0;
                for (size_t i = 0; i < out.size(); ++i)
                {
                    const double t = (double) i / sr;
                    const double f = 45.0 + 110.0 * std::exp (-t * 30.0);
                    phase += juce::MathConstants<double>::twoPi * f / sr;
                    out[i] = 0.9f * (float) (std::sin (phase) * std::exp (-t * 9.0));
                }
                break;
            }
            case DrumClass::Snare:
            {
                len (0.22);
                float hp = 0.0f, prev = 0.0f;
                for (size_t i = 0; i < out.size(); ++i)
                {
                    const double t = (double) i / sr;
                    const float n = noise (rng);
                    hp = 0.6f * (hp + n - prev); prev = n;
                    out[i] = (float) (0.55 * hp * std::exp (-t * 18.0)
                                    + 0.35 * std::sin (juce::MathConstants<double>::twoPi * 190.0 * t) * std::exp (-t * 25.0));
                }
                break;
            }
            case DrumClass::Clap:
            {
                len (0.25);
                float bp1 = 0.0f, bp2 = 0.0f, prev = 0.0f;
                for (size_t i = 0; i < out.size(); ++i)
                {
                    const double t = (double) i / sr;
                    const float n = noise (rng);
                    bp1 = 0.7f * (bp1 + n - prev); prev = n;   // paso alto
                    bp2 += 0.35f * (bp1 - bp2);                // paso bajo
                    double env = 0.0;
                    for (double b : { 0.0, 0.011, 0.022 })
                        if (t >= b) env = juce::jmax (env, std::exp (-(t - b) * 220.0));
                    if (t >= 0.033) env = juce::jmax (env, std::exp (-(t - 0.033) * 14.0));
                    out[i] = (float) (0.8 * bp2 * env);
                }
                break;
            }
            case DrumClass::ClosedHat:
            case DrumClass::OpenHat:
            {
                const bool open = cls == DrumClass::OpenHat;
                len (open ? 0.35 : 0.06);
                float x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;
                for (size_t i = 0; i < out.size(); ++i)
                {
                    const double t = (double) i / sr;
                    const float n = noise (rng);
                    y1 = 0.5f * (y1 + n - x1);  x1 = n;    // dos pasos altos en serie
                    y2 = 0.5f * (y2 + y1 - x2); x2 = y1;
                    out[i] = (float) (0.6 * y2 * std::exp (-t * (open ? 8.0 : 70.0)));
                }
                break;
            }
            default:
                break;
        }

        return out;
    }

    /** "Proyecto del DAW": el loop sintetico renderizado en el tiempo absoluto del host. */
    std::vector<float> renderSong (int numBars, std::vector<std::pair<juce::int64, DrumClass>>& truth)
    {
        std::mt19937 rng (1234);
        const auto total = (size_t) (numBars * 4 * spq) + (size_t) sr;
        std::vector<float> song (total, 0.0f);

        for (int bar = 0; bar < numBars; ++bar)
        {
            for (const auto& h : barPattern)
            {
                const auto start = (juce::int64) std::llround ((bar * 4 + h.ppq) * spq);
                const auto s = synth (h.cls, rng);
                for (size_t i = 0; i < s.size() && (size_t) start + i < song.size(); ++i)
                    song[(size_t) start + i] += s[i];
                truth.push_back ({ start, h.cls });
            }
        }

        return song;
    }

    juce::AudioPlayHead::PositionInfo makePosition (juce::int64 samplePos, bool playing)
    {
        juce::AudioPlayHead::PositionInfo info;
        info.setIsPlaying (playing);
        info.setBpm (bpm);
        info.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
        const double ppq = (double) samplePos / spq;
        info.setPpqPosition (ppq);
        info.setPpqPositionOfLastBarStart (std::floor (ppq / 4.0) * 4.0);
        info.setTimeInSamples (samplePos);
        return info;
    }
}

int main()
{
    std::cout << "BeatShuffler - prueba del motor\n" << std::endl;

    std::vector<std::pair<juce::int64, DrumClass>> truth;
    const auto song = renderSong (8, truth);

    // --- 1. Grabacion sincronizada ------------------------------------------
    std::cout << "1. Grabacion sincronizada (armado a mitad del compas 1, 2 compases)" << std::endl;

    SyncRecorder recorder;
    const int barsToRecord = 2;
    recorder.arm (barsToRecord, sr, 1, bpm);

    // El transporte arranca en una posicion que no es inicio de compas.
    juce::int64 pos = (juce::int64) (1.37 * spq);
    juce::AudioBuffer<float> block (1, blockSize);

    while (recorder.getState() != SyncRecorder::State::Finished && pos + blockSize < (juce::int64) song.size())
    {
        block.copyFrom (0, 0, song.data() + pos, blockSize);
        recorder.process (block, blockSize, makePosition (pos, true), sr);
        pos += blockSize;
    }

    Recording rec;
    check (recorder.takeResult (rec), "la grabacion termina");
    check (std::abs (rec.startPpq - 4.0) < 1.0e-9, "empieza en el compas 2 (ppq 4), obtenido " + juce::String (rec.startPpq));
    const auto expectedLen = (juce::int64) std::llround (barsToRecord * 4 * spq);
    check (rec.audio != nullptr && rec.audio->getNumSamples() == expectedLen,
           "longitud exacta de 2 compases (" + juce::String (expectedLen) + " muestras)");

    // El audio grabado debe ser identico al del proyecto desde ppq 4.
    {
        double err = 0.0;
        const auto offset = (juce::int64) std::llround (4.0 * spq);
        for (int i = 0; i < rec.audio->getNumSamples(); ++i)
            err = juce::jmax (err, (double) std::abs (rec.audio->getSample (0, i) - song[(size_t) (offset + i)]));
        check (err < 1.0e-6, "audio alineado a la muestra con el proyecto");
    }

    // --- 2. Deteccion y clasificacion ---------------------------------------
    std::cout << "\n2. Deteccion y clasificacion" << std::endl;

    const auto slices = DrumAnalyzer::analyze (rec, 0.5f);
    const auto recStart = (juce::int64) std::llround (4.0 * spq);
    const auto recEnd = recStart + expectedLen;

    int expectedHits = 0, found = 0, correct = 0;
    double worstTimingMs = 0.0;

    for (const auto& [start, cls] : truth)
    {
        if (start < recStart || start >= recEnd)
            continue;

        ++expectedHits;
        const auto local = start - recStart;

        // El ataque de cada recorte (lo que cae en la cuadricula) frente al golpe real
        const Slice* best = nullptr;
        for (const auto& s : slices)
            if (best == nullptr || std::abs (s.start + s.attack - local) < std::abs (best->start + best->attack - local))
                best = &s;

        const double errMs = best != nullptr ? std::abs ((double) (best->start + best->attack - local)) / sr * 1000.0 : 1.0e9;

        if (errMs < 10.0)
        {
            ++found;
            worstTimingMs = juce::jmax (worstTimingMs, errMs);
            const bool ok = best->cls == cls;
            correct += ok ? 1 : 0;
            std::cout << "         " << juce::String (getClassName (cls)).paddedRight (' ', 11)
                      << "-> " << juce::String (getClassName (best->cls)).paddedRight (' ', 11)
                      << juce::String (errMs, 2) << " ms" << (ok ? "" : "   <-- distinto") << std::endl;
        }
        else
        {
            std::cout << "         " << getClassName (cls) << " no detectado" << std::endl;
        }
    }

    if (juce::SystemStats::getEnvironmentVariable ("BS_VERBOSE", {}).isNotEmpty())
    {
        std::vector<float> mono ((size_t) rec.audio->getNumSamples());
        for (int i = 0; i < rec.audio->getNumSamples(); ++i)
            mono[(size_t) i] = rec.audio->getSample (0, i);

        HitClassifier hc (sr);
        for (size_t i = 0; i < slices.size(); ++i)
        {
            const auto& s = slices[i];
            const auto f = hc.extract (mono, s.start, s.length, s.start - (i > 0 ? slices[i - 1].start : 0));
            std::cout << "  @" << juce::String (s.start / spq, 3) << "q len " << juce::String (s.length / sr * 1000.0, 0) << "ms "
                      << getClassName (s.cls) << "  sub " << juce::String (f.sub, 2) << " low " << juce::String (f.low, 2)
                      << " lmid " << juce::String (f.lowMid, 2) << " mid " << juce::String (f.mid, 2)
                      << " high " << juce::String (f.high, 2) << " air " << juce::String (f.air, 2)
                      << " cent " << juce::String (f.centroidHz, 0) << " flat " << juce::String (f.flatness, 2)
                      << " ton " << juce::String (f.tonality, 1) << " f0 " << juce::String (f.lowPeakHz, 0)
                      << " dec " << juce::String (f.decaySec * 1000.0f, 0) << "ms burst " << f.bursts
                      << (f.truncated ? " trunc" : "") << std::endl;
        }
    }

    check ((int) slices.size() == expectedHits,
           "golpes detectados: " + juce::String ((int) slices.size()) + " de " + juce::String (expectedHits));
    check (found == expectedHits, "todos los golpes encontrados (error maximo " + juce::String (worstTimingMs, 2) + " ms)");
    check (correct >= expectedHits - 2,
           "clasificacion: " + juce::String (correct) + " de " + juce::String (expectedHits) + " correctos");

    // --- 3. Reproduccion sincronizada ---------------------------------------
    std::cout << "\n3. Reproduccion sincronizada (el patron original debe sonar igual que la grabacion)" << std::endl;

    Session session;
    session.recording = rec;
    session.slices = slices;

    std::shared_ptr<const PlaybackSnapshot> snap = PatternOps::buildSnapshot (rec, slices, PatternOps::makeOriginal (rec, slices), Groove {});

    PatternPlayer player;
    player.prepare (sr);
    player.setSnapshot (snap);

    // El DAW reproduce desde el compas 4 (ppq 12): el loop de 2 compases debe
    // sonar alineado (ppq 12 = inicio del loop, porque empezo en ppq 4).
    const auto playStart = (juce::int64) std::llround (12.0 * spq);
    std::vector<float> rendered;
    juce::AudioBuffer<float> out (1, blockSize);

    for (juce::int64 p = playStart; p < playStart + expectedLen; p += blockSize)
    {
        out.clear();
        player.process (out, makePosition (p, true), true);
        rendered.insert (rendered.end(), out.getReadPointer (0), out.getReadPointer (0) + blockSize);
    }

    double sigEnergy = 0.0, errEnergy = 0.0;
    for (int i = 0; i < (int) expectedLen; ++i)
    {
        const float a = rec.audio->getSample (0, i);
        sigEnergy += (double) a * a;
        errEnergy += (double) (rendered[(size_t) i] - a) * (rendered[(size_t) i] - a);
    }
    const double snrDb = 10.0 * std::log10 (sigEnergy / juce::jmax (1.0e-20, errEnergy));
    if (juce::SystemStats::getEnvironmentVariable ("BS_VERBOSE", {}).isNotEmpty())
    {
        for (int i = 0; i < (int) expectedLen; ++i)
        {
            const float e = std::abs (rendered[(size_t) i] - rec.audio->getSample (0, i));
            if (e < 0.01f) continue;
            juce::int64 nearest = 0; int idx = -1;
            for (size_t k = 0; k < slices.size(); ++k)
                if (slices[k].start <= i) { nearest = slices[k].start; idx = (int) k; }
            std::cout << "  err " << e << " @" << i << " slice " << idx << " +" << (i - nearest) << " att " << (idx >= 0 ? slices[(size_t) idx].attack : -1)
                      << " " << (idx >= 0 ? getClassName (slices[(size_t) idx].cls) : juce::String()) << std::endl;
            i += 200;
        }
    }
    check (snrDb > 60.0, "reconstruccion fiel: SNR " + juce::String (snrDb, 1) + " dB (fundidos cruzados que suman el original)");

    // Arranque a mitad de compas: los golpes en curso deben sonar (chase).
    {
        PatternPlayer p2;
        p2.prepare (sr);
        p2.setSnapshot (snap);
        const auto mid = playStart + (juce::int64) (0.1 * spq);   // poco despues del kick
        out.clear();
        p2.process (out, makePosition (mid, true), true);
        check (out.getMagnitude (0, 0, blockSize) > 0.01f, "al arrancar a mitad de un golpe, el golpe suena");
    }

    // --- 4. Guardar y cargar con el proyecto --------------------------------
    std::cout << "\n4. Guardado en el proyecto (FLAC)" << std::endl;

    session.slices[0].cls = DrumClass::Cowbell;
    session.slices[0].userLabelled = true;
    session.pattern = PatternOps::makeOriginal (rec, session.slices);
    session.pattern.hits[2].ppq = 1.25;
    session.pattern.hits[2].gain = 0.5f;
    session.selectionStart = 2.0;
    session.selectionEnd = 4.0;

    const auto tree = SessionIO::toValueTree (session);
    juce::MemoryOutputStream stream;
    tree.writeToStream (stream);
    std::cout << "         estado: " << juce::String (stream.getDataSize() / 1024.0, 1) << " KB (audio sin comprimir: "
              << juce::String (rec.audio->getNumSamples() * 4 / 1024.0, 1) << " KB)" << std::endl;

    Session loaded;
    const bool ok = SessionIO::fromValueTree (juce::ValueTree::readFromData (stream.getData(), stream.getDataSize()), loaded);
    check (ok, "se recupera la sesion");
    check (ok && loaded.slices.size() == session.slices.size(), "mismos golpes");
    check (ok && loaded.slices[0].cls == DrumClass::Cowbell && loaded.slices[0].userLabelled, "se conserva la etiqueta manual");

    if (ok)
    {
        double err = 0.0;
        for (int i = 0; i < rec.audio->getNumSamples(); ++i)
            err = juce::jmax (err, (double) std::abs (loaded.recording.audio->getSample (0, i) - rec.audio->getSample (0, i)));
        check (err < 1.0e-5, "audio identico tras FLAC 24 bits (error max " + juce::String (err, 8) + ")");
        check (std::abs (loaded.recording.bpm - bpm) < 1.0e-9 && loaded.recording.startPpq == rec.startPpq, "tempo y posicion conservados");
        check (loaded.pattern.hits.size() == session.pattern.hits.size()
                   && std::abs (loaded.pattern.hits[2].ppq - 1.25) < 1.0e-9
                   && std::abs (loaded.pattern.hits[2].gain - 0.5f) < 1.0e-6
                   && loaded.pattern.nextId == session.pattern.nextId,
               "se conserva el patron editado (posiciones, volumenes)");
        check (loaded.selectionStart == 2.0 && loaded.selectionEnd == 4.0, "se conserva la zona de trabajo");
    }

    // --- 5. Edicion del patron ----------------------------------------------
    std::cout << "\n5. Edicion del patron" << std::endl;
    {
        // Patron de prueba con clases conocidas: 0 kick, 0.5 hat, 1 snare, 1.5 hat, 2 kick...
        std::vector<Slice> sl;
        Recording r = rec;
        for (int i = 0; i < 8; ++i)
        {
            Slice s;
            s.start = (juce::int64) std::llround (barPattern[(size_t) i].ppq * spq);
            s.length = (juce::int64) (0.5 * spq);
            s.cls = barPattern[(size_t) i].cls;
            s.velocity = 60 + i * 5;
            sl.push_back (s);
        }

        const auto original = PatternOps::makeOriginal (r, sl);
        check (original.hits.size() == 8 && std::abs (original.hits[2].ppq - 1.0) < 1.0e-9, "patron original: un golpe por recorte en su sitio");

        auto idAt = [] (const Pattern& p, double q) {
            for (const auto& h : p.hits) if (std::abs (h.ppq - q) < 1.0e-6) return h.id;
            return -1; };
        auto sliceAt = [] (const Pattern& p, double q) {
            for (const auto& h : p.hits) if (std::abs (h.ppq - q) < 1.0e-6) return h.sliceIndex;
            return -1; };

        PatternOps::MoveRequest req;
        req.loopLength = 8.0;
        req.tolerance = 0.125;

        // Mover la caja (1.0) al kick (2.0): se intercambian.
        req.ids = { idAt (original, 1.0) };
        req.delta = 1.0;
        auto moved = PatternOps::move (original, sl, req);
        check (sliceAt (moved, 2.0) == 2 && sliceAt (moved, 1.0) == 4, "mover encima de otro golpe: se intercambian");

        // En carriles solo choca con su misma fila: el kick no se mueve.
        req.perLane = true;
        moved = PatternOps::move (original, sl, req);
        check (moved.hits.size() == 8 && sliceAt (moved, 1.0) == -1 && idAt (moved, 2.0) != -1,
               "en carriles, distinto instrumento no se intercambia");

        // Cambiar de fila: la caja pasa a sonar como un kick.
        req.delta = 0.0;
        req.toLane = DrumClass::Kick;
        moved = PatternOps::move (original, sl, req);
        check (sl[(size_t) sliceAt (moved, 1.0)].cls == DrumClass::Kick, "arrastrar a otra fila cambia el sonido");
        req.toLane.reset();

        // Duplicar un hat (0.5) a 0.75
        std::vector<int> newIds;
        req.ids = { idAt (original, 0.5) };
        req.delta = 0.25;
        req.duplicate = true;
        moved = PatternOps::move (original, sl, req, &newIds);
        check (moved.hits.size() == 9 && sliceAt (moved, 0.75) == 1 && sliceAt (moved, 0.5) == 1 && newIds.size() == 1,
               "Alt + arrastrar duplica");

        // Duplicar un hat encima de otro hat: lo sustituye
        req.delta = 1.0;
        moved = PatternOps::move (original, sl, req);
        check (moved.hits.size() == 8 && sliceAt (moved, 1.5) == 1, "duplicar sobre el mismo sonido lo sustituye");
        req.duplicate = false;

        // Desplazamiento que da la vuelta al loop
        req.ids = { idAt (original, 3.5) };
        req.delta = 4.75;
        req.perLane = false;
        moved = PatternOps::move (original, sl, req);
        check (sliceAt (moved, 0.25) == 7, "mover pasado el final da la vuelta al principio");

        moved = PatternOps::remove (original, { idAt (original, 0.0) });
        check (moved.hits.size() == 7 && idAt (moved, 0.0) == -1, "borrar");

        moved = PatternOps::changeGain (original, { idAt (original, 1.0) }, -6.0f);
        check (std::abs (moved.find (idAt (original, 1.0))->gain - 0.501f) < 0.01f, "volumen por golpe (-6 dB)");

        check (PatternOps::hitsInRange (original, 2.0, 4.0).size() == 4, "golpes dentro de una zona");

        // Swing
        Groove gr;
        gr.grid = GridDivision::Sixteenth;
        gr.swing = 1.0f;
        bool inverse = true;
        for (double q = 0.0; q < 8.0; q += 0.0371)
            inverse = inverse && std::abs (gr.unwarp (gr.warp (q)) - q) < 1.0e-9;
        check (std::abs (gr.warp (0.25) - 0.375) < 1.0e-9 && std::abs (gr.warp (0.5) - 0.5) < 1.0e-9 && inverse,
               "swing: retrasa las semicorcheas pares y es reversible");
        check (std::abs (gr.snapDelta (0.3) - 0.25) < 1.0e-9, "ajuste a la cuadricula");

        auto snapSwing = PatternOps::buildSnapshot (r, sl, PatternOps::makeOriginal (r, sl), gr);
        bool hatShifted = false;
        for (const auto& e : snapSwing->events)
            hatShifted = hatShifted || (std::abs (e.ppq - 0.5) < 1.0e-9 && e.chokeGroup == getInfo (DrumClass::ClosedHat).chokeGroup);
        check (hatShifted, "el patron que suena incluye el swing y el grupo de corte");

        // Solo como en Ableton
        {
            using C = DrumClass;
            MixState m;
            auto only = [&m] (std::initializer_list<C> on)
            {
                for (int c = 0; c < numDrumClasses; ++c)
                {
                    const bool want = std::find (on.begin(), on.end(), (C) c) != on.end();
                    if (m.isAudible ((C) c) != want) return false;
                }
                return true;
            };

            m.clickSolo (C::Kick, false);
            check (only ({ C::Kick }), "solo: un clic deja sonar solo ese carril");
            m.clickSolo (C::Snare, false);
            check (only ({ C::Snare }) && ! m.isSolo (C::Kick), "solo: un clic en otro carril sustituye al anterior");
            m.clickSolo (C::Kick, true);
            m.clickSolo (C::ClosedHat, true);
            check (only ({ C::Snare, C::Kick, C::ClosedHat }), "solo: Ctrl / Cmd + clic anade carriles");
            m.clickSolo (C::Kick, true);
            check (only ({ C::Snare, C::ClosedHat }), "solo: Ctrl / Cmd + clic quita uno y los demas siguen en solo");
            m.clickSolo (C::OpenHat, false);
            check (only ({ C::OpenHat }), "solo: un clic normal con varios en solo deja solo el nuevo");
            m.clickSolo (C::OpenHat, false);
            check (m.solo == 0 && m.isAudible (C::Kick) && m.isAudible (C::OpenHat), "solo: otro clic en el unico carril en solo lo quita");

            m.muted = 1u << (int) C::Tom;
            m.clickSolo (C::Kick, true);
            m.clickSolo (C::Kick, true);
            check (m.solo == 0 && ! m.isAudible (C::Tom) && m.isAudible (C::Kick) && m.isMuted (C::Tom),
                   "solo: al quitar el ultimo solo vuelve la escucha normal con los mutes intactos");
            m.clickSolo (C::Tom, false);
            check (! m.isAudible (C::Tom) && ! m.isAudible (C::Kick), "solo: un carril en mute no suena aunque este en solo");
        }
    }

    // --- 6. Corte por instrumento -------------------------------------------
    std::cout << "\n6. Corte por instrumento" << std::endl;
    {
        // A: un tono largo; B: silencio del mismo grupo a mitad de negra.
        auto audio = std::make_shared<juce::AudioBuffer<float>> (1, (int) (2 * spq));
        audio->clear();
        for (int i = 0; i < (int) spq; ++i)
            audio->setSample (0, i, 0.5f);

        auto renderTail = [&] (int group)
        {
            auto s = std::make_shared<PlaybackSnapshot>();
            s->audio = audio;
            s->sourceSampleRate = sr;
            s->sourceSamplesPerQuarter = spq;
            s->loopLengthQuarters = 4.0;
            s->events.push_back ({ 0.0, 0, (juce::int64) spq, 1.0f, group });
            s->events.push_back ({ 0.5, (juce::int64) spq, (juce::int64) (0.5 * spq), 1.0f, group });

            PatternPlayer p;
            p.prepare (sr);
            p.setSnapshot (s);
            juce::AudioBuffer<float> b (1, blockSize);
            float tail = 0.0f;
            for (juce::int64 pos = 0; pos < (juce::int64) spq; pos += blockSize)
            {
                b.clear();
                p.process (b, makePosition (pos, true), true);
                if (pos > (juce::int64) (0.6 * spq))
                    tail = juce::jmax (tail, b.getMagnitude (0, 0, blockSize));
            }
            return tail;
        };

        check (renderTail (5) < 1.0e-4f, "mismo grupo: el golpe nuevo corta la cola del anterior");
        check (std::abs (renderTail (0) - 0.5f) < 1.0e-3f, "sin grupo (toms, platos): la cola sigue sonando");
    }

    // --- 7. Generador (dado) -------------------------------------------------
    std::cout << "\n7. Generador (dado)" << std::endl;
    {
        Session gs;
        gs.recording = rec;
        gs.slices = slices;
        gs.pattern = PatternOps::makeOriginal (rec, slices);
        const double L = rec.lengthInQuarters();

        auto signature = [] (const Pattern& p, juce::Range<double> outside)
        {
            std::vector<std::tuple<double, int, float>> v;
            for (const auto& h : p.hits)
                if (outside.isEmpty() || ! (h.ppq >= outside.getStart() - 1.0e-9 && h.ppq < outside.getEnd() - 1.0e-9))
                    v.push_back ({ std::round (h.ppq * 1000.0) / 1000.0, h.sliceIndex, h.gain });
            std::sort (v.begin(), v.end());
            return v;
        };

        // Posiciones de un papel (kick, backbeat...) para comparar patrones.
        auto rolePositions = [&] (const Pattern& p, Role r)
        {
            std::vector<double> v;
            for (const auto& h : p.hits)
                if (getRole (slices[(size_t) h.sliceIndex].cls) == r)
                    v.push_back (std::round (h.ppq * 100.0) / 100.0);
            std::sort (v.begin(), v.end());
            return v;
        };

        GeneratorSettings set;
        check (set.style == StyleId::None, "por defecto: sin genero");
        set.mode = GenMode::Variation;
        set.intensity = 0.0f;
        bool subtle = true;
        for (juce::uint32 seed = 1; seed <= 10; ++seed)
        {
            const auto same = PatternGenerator::generate (gs, gs.pattern, set, 0, 0, seed);
            subtle = subtle && rolePositions (same, Role::Kick) == rolePositions (gs.pattern, Role::Kick)
                            && rolePositions (same, Role::Back) == rolePositions (gs.pattern, Role::Back);
        }
        check (subtle, "sin genero, intensidad 0: cambio sutil, el kick y el backbeat no se tocan");

        {
            set.intensity = 0.7f;
            int changed = 0, keptBack = 0;
            for (juce::uint32 seed = 1; seed <= 20; ++seed)
            {
                const auto v = PatternGenerator::generate (gs, gs.pattern, set, 0, 0, seed);
                changed += signature (v, {}) != signature (gs.pattern, {}) ? 1 : 0;
                // El backbeat grabado sigue ahi fuera de los fills
                GenerationReport rep;
                const auto w = PatternGenerator::generate (gs, gs.pattern, set, 0, 0, seed, &rep);
                bool backOk = true;
                for (const auto& h : gs.pattern.hits)
                {
                    if (getRole (slices[(size_t) h.sliceIndex].cls) != Role::Back || h.gain < 0.9f)
                        continue;
                    bool inFill = false;
                    for (const auto& f : rep.fills)
                        inFill = inFill || f.range.contains (h.ppq);
                    if (inFill)
                        continue;
                    bool present = false;
                    for (const auto& g : w.hits)
                        present = present || (g.sliceIndex == h.sliceIndex && std::abs (g.ppq - h.ppq) < 1.0e-6);
                    backOk = backOk && present;
                }
                keptBack += backOk ? 1 : 0;
            }
            check (changed >= 18, "sin genero al 70%: el dado cambia el patron (" + juce::String (changed) + " de 20)");
            check (keptBack == 20, "sin genero: el backbeat grabado se conserva fuera de los fills");
        }

        set.intensity = 0.8f;
        set.style = StyleId::Trap;
        check (signature (PatternGenerator::generate (gs, gs.pattern, set, 0, 0, 42), {})
                   == signature (PatternGenerator::generate (gs, gs.pattern, set, 0, 0, 42), {}),
               "misma semilla, mismo resultado");
        check (signature (PatternGenerator::generate (gs, gs.pattern, set, 0, 0, 42), {})
                   != signature (gs.pattern, {}),
               "con un genero, el dado cambia el patron");

        // La zona se respeta en los tres modos, con y sin genero
        bool zoneOk = true;
        for (auto style : { StyleId::None, StyleId::House, StyleId::Salsa, StyleId::UKDrill })
            for (auto mode : { GenMode::Variation, GenMode::Fill, GenMode::Chaos })
            {
                set.style = style;
                set.mode = mode;
                set.intensity = 1.0f;
                for (juce::uint32 seed = 1; seed <= 6; ++seed)
                {
                    const auto zoned = PatternGenerator::generate (gs, gs.pattern, set, 4.0, 8.0, seed);
                    zoneOk = zoneOk && signature (zoned, { 4.0, 8.0 }) == signature (gs.pattern, { 4.0, 8.0 });
                }
            }
        check (zoneOk, "fuera de la zona no se toca nada (Variacion, Fill y Caos; con y sin genero)");

        // Candado: el kick no se mueve ni con Caos al 100% ni con un genero
        bool lockOk = true;
        set.lockedClasses = 1u << (int) DrumClass::Kick;
        for (auto style : { StyleId::None, StyleId::Reggaeton })
            for (auto mode : { GenMode::Variation, GenMode::Fill, GenMode::Chaos })
                for (juce::uint32 seed = 1; seed <= 6; ++seed)
                {
                    set.style = style;
                    set.mode = mode;
                    const auto changed = PatternGenerator::generate (gs, gs.pattern, set, 0, 0, seed);
                    std::vector<double> before, after;
                    for (const auto& h : gs.pattern.hits) if (slices[(size_t) h.sliceIndex].cls == DrumClass::Kick) before.push_back (h.ppq);
                    for (const auto& h : changed.hits)    if (slices[(size_t) h.sliceIndex].cls == DrumClass::Kick) after.push_back (h.ppq);
                    std::sort (before.begin(), before.end());
                    std::sort (after.begin(), after.end());
                    lockOk = lockOk && before == after;
                }
        check (lockOk, "fila bloqueada: el dado no la toca");
        set.lockedClasses = 0;

        // House: el kick a negras se mantiene siempre fuera de los fills
        set.mode = GenMode::Variation;
        set.style = StyleId::House;
        set.intensity = 1.0f;
        int beats = 0, withKick = 0;
        for (juce::uint32 seed = 1; seed <= 20; ++seed)
        {
            GenerationReport rep;
            const auto house = PatternGenerator::generate (gs, gs.pattern, set, 0, 0, seed, &rep);
            for (int b = 0; b < (int) L; ++b)
            {
                bool inFill = false;
                for (const auto& f : rep.fills)
                    inFill = inFill || f.range.contains ((double) b);
                if (inFill)
                    continue;
                ++beats;
                for (const auto& h : house.hits)
                    if (slices[(size_t) h.sliceIndex].cls == DrumClass::Kick
                        && std::min (std::abs (h.ppq - b), std::abs (h.ppq - b - L)) < 0.02)
                    {
                        ++withKick;
                        break;
                    }
            }
        }
        check (withKick == beats, "House: kick en " + juce::String (withKick) + " de " + juce::String (beats) + " negras");

        // Fill: ocupa los ultimos 2 tiempos y cambia en cada tirada
        for (auto style : { StyleId::None, StyleId::Rock, StyleId::Reggaeton })
        {
            set.style = style;
            set.mode = GenMode::Fill;
            set.fillLength = FillLength::TwoBeats;
            set.intensity = 0.6f;
            const auto fz = PatternGenerator::getTargetZone (gs, set, 0, 0);
            int changedFills = 0;
            for (juce::uint32 seed = 1; seed <= 10; ++seed)
            {
                const auto filled = PatternGenerator::generate (gs, gs.pattern, set, 0, 0, seed);
                changedFills += signature (filled, { 0.0, L - 2.0 }) != signature (gs.pattern, { 0.0, L - 2.0 }) ? 1 : 0;
            }
            check (std::abs (fz.getStart() - (L - 2.0)) < 1.0e-9 && std::abs (fz.getEnd() - L) < 1.0e-9 && changedFills == 10,
                   getStyleName (style) + ": el fill ocupa los ultimos 2 tiempos y cambia en cada tirada");
        }

        // Todos los generos, modos e intensidades dan patrones validos
        bool allValid = true;
        int combos = 0;
        for (int st = 0; st < (int) StyleId::Count; ++st)
            for (int m = 0; m < (int) GenMode::Count; ++m)
                for (float in : { 0.0f, 0.3f, 1.0f })
                    for (juce::uint32 seed = 1; seed <= 3; ++seed, ++combos)
                    {
                        set.style = (StyleId) st;
                        set.mode = (GenMode) m;
                        set.intensity = in;
                        for (const auto& h : PatternGenerator::generate (gs, gs.pattern, set, 0, 0, seed).hits)
                            allValid = allValid && juce::isPositiveAndBelow (h.sliceIndex, (int) slices.size())
                                                && h.ppq >= 0.0 && h.ppq < L && h.gain >= 0.0f && h.gain <= 2.0f;
                    }
        check (allValid, juce::String (combos) + " combinaciones de genero/modo/intensidad dan patrones validos");

        // Variedad: muchas tiradas distintas
        set.mode = GenMode::Variation;
        for (auto style : { StyleId::None, StyleId::House, StyleId::HipHop })
            for (float in : { 0.3f, 0.6f, 1.0f })
            {
                set.style = style;
                set.intensity = in;
                std::set<std::vector<std::tuple<double, int, float>>> distinct;
                for (juce::uint32 seed = 1; seed <= 30; ++seed)
                    distinct.insert (signature (PatternGenerator::generate (gs, gs.pattern, set, 0, 0, seed), {}));
                check ((int) distinct.size() >= (in < 0.5f ? 10 : 18),
                       getStyleName (style) + " al " + juce::String (juce::roundToInt (in * 100)) + "%: "
                           + juce::String ((int) distinct.size()) + " patrones distintos en 30 tiradas");
            }

        // El genero cambia el resultado
        {
            set.intensity = 0.8f;
            set.style = StyleId::House;
            const auto house = PatternGenerator::generate (gs, gs.pattern, set, 0, 0, 5);
            set.style = StyleId::Trap;
            const auto trap = PatternGenerator::generate (gs, gs.pattern, set, 0, 0, 5);
            check (rolePositions (house, Role::Back) != rolePositions (trap, Role::Back)
                       && rolePositions (house, Role::Kick) != rolePositions (trap, Role::Kick),
                   "misma tirada, distinto genero: House y Trap dan patrones distintos");
        }

        // La biblioteca esta bien escrita
        {
            const juce::String stepChars ("XxgrftshmlHML.-"), instruments ("KSCIVHZORYTPBWA");
            juce::StringArray problems;
            for (int st = 0; st < (int) StyleId::Count; ++st)
            {
                const auto& lib = getLibrary ((StyleId) st);
                if (st != 0 && lib.grooves.size() < 2)
                    problems.add (getStyleName ((StyleId) st) + ": menos de 2 grooves");
                if (lib.fills.empty())
                    problems.add (getStyleName ((StyleId) st) + ": sin fills");
                for (const auto& g : lib.grooves)
                    for (const auto& l : g.lines)
                    {
                        const int n = lineLength (l.steps);
                        if (n != 16 && n != 32 && n != 64)
                            problems.add (juce::String (g.name) + " " + l.instrument + ": " + juce::String (n) + " pasos");
                        if (! instruments.containsChar (l.instrument))
                            problems.add (juce::String (g.name) + ": instrumento " + l.instrument);
                        if (! juce::String (l.steps).containsOnly (stepChars))
                            problems.add (juce::String (g.name) + " " + l.instrument + ": simbolo raro");
                    }
            }
            for (const auto& f : allFills())
                for (const auto& l : f.lines)
                    if (lineLength (l.steps) != lineLength (f.lines.front().steps) || ! instruments.containsChar (l.instrument))
                        problems.add (juce::String (f.name) + ": lineas distintas");
            check (problems.isEmpty(), "biblioteca bien escrita (16, 32 o 64 pasos; simbolos e instrumentos validos) "
                                           + problems.joinIntoString ("; "));
        }
    }

    // --- 7b. Cada genero se respeta compas a compas ---------------------------
    std::cout << "\n7b. Cada genero se respeta compas a compas (Variacion, frases y fills)" << std::endl;
    {
        // Sesion de 8 compases con todos los sonidos (dos de cada, con tonos
        // distintos) y un patron de rock de partida.
        Session ss;
        ss.recording.audio = std::make_shared<juce::AudioBuffer<float>> (1, 44100 * 16);
        ss.recording.audio->clear();
        ss.recording.sampleRate = 44100.0;
        ss.recording.bpm = 120.0;
        ss.recording.bars = 8;

        for (int c = 0; c < numDrumClasses; ++c)
            for (int k = 0; k < 2; ++k)
            {
                Slice s;
                s.start = (juce::int64) ((c * 2 + k) * 4000);
                s.length = 3000;
                s.cls = (DrumClass) c;
                s.velocity = 70 + 40 * k;
                s.pitchHz = 80.0f + 60.0f * (float) k + 5.0f * (float) c;
                ss.slices.push_back (s);
            }

        auto sliceOf = [&] (DrumClass c, int k) { return (int) c * 2 + k; };
        for (int bar = 0; bar < 8; ++bar)
            for (int st = 0; st < 16; ++st)
            {
                const double q = bar * 4.0 + st * 0.25;
                auto put = [&] (int slice) { PatternHit h; h.id = ss.pattern.nextId++; h.sliceIndex = slice; h.ppq = q; ss.pattern.hits.push_back (h); };
                if (st == 0 || st == 10) put (sliceOf (DrumClass::Kick, 1));
                if (st == 4 || st == 12) put (sliceOf (DrumClass::Snare, 1));
                if (st % 2 == 0)         put (sliceOf (DrumClass::ClosedHat, 0));
                if (st == 6)             put (sliceOf (DrumClass::Conga, 0));
            }

        const double qpb = 4.0;

        // Posiciones (negras, redondeadas) de una linea de groove en un compas. Los grooves
        // tocados llevan su sensacion, salvo en las lineas fijas del genero (exact).
        auto linePositions = [&] (const GrooveTemplate& g, char line, double barStart, int absBar, juce::Range<double> window, bool exact)
        {
            std::set<long> pos;
            for (const auto& l : g.lines)
            {
                if (l.instrument != line)
                    continue;
                const juce::String steps (l.steps);
                const int lineBars = juce::jmax (1, steps.length() / 16);
                const auto bar = steps.substring ((absBar % lineBars) * 16, (absBar % lineBars) * 16 + 16);
                for (const auto& h : parseLine (bar.toRawUTF8()))
                {
                    const double q = barStart + (exact ? h.offset : feelOffset (feelAtTempo (g.feel, g.bpm, ss.recording.bpm), line, h.step, h.offset));
                    if (h.offset < qpb - 1.0e-9 && window.contains (q))
                        pos.insert (std::lround (q * 1000.0));
                }
            }
            return pos;
        };

        auto hitPositions = [&] (const Pattern& p, DrumClass cls, juce::Range<double> window)
        {
            std::set<long> pos;
            for (const auto& h : p.hits)
                if (ss.slices[(size_t) h.sliceIndex].cls == cls && window.contains (h.ppq))
                    pos.insert (std::lround (h.ppq * 1000.0));
            return pos;
        };

        GeneratorSettings set;
        int totalBars = 0, totalFills = 0;

        for (int si = 1; si < (int) StyleId::Count; ++si)
        {
            const auto style = (StyleId) si;
            const auto& st = getStyle (style);
            const auto& lib = getLibrary (style);
            const juce::String fixed (st.fixed), core (st.core);
            set.style = style;

            int bars = 0, fills = 0;
            juce::StringArray errors;

            auto lineClass = [&] (char c) { return PatternGenerator::classForLine (ss, set, c); };

            auto checkBar = [&] (const Pattern& p, const GenerationReport::Bar& b, juce::Range<double> window, const juce::String& what)
            {
                const auto& g = lib.grooves[(size_t) b.groove];
                const int absBar = (int) std::lround (b.start / qpb);

                // Lineas fijas: exactamente sus golpes. Nucleo: todos sus golpes (puede haber fantasmas).
                std::map<DrumClass, std::set<long>> exact, contained;
                for (const auto& l : g.lines)
                {
                    const auto cls = lineClass (l.instrument);
                    if (cls == DrumClass::Count)
                        continue;
                    const auto pos = linePositions (g, l.instrument, b.start, absBar, window, fixed.containsChar (l.instrument));
                    if (fixed.containsChar (l.instrument))
                        exact[cls].insert (pos.begin(), pos.end());
                    else if (core.containsChar (l.instrument))
                        contained[cls].insert (pos.begin(), pos.end());
                }

                for (const auto& [cls, pos] : exact)
                    if (hitPositions (p, cls, window) != pos)
                        errors.add (what + " compas " + juce::String (absBar + 1) + " (" + g.name + "): " + getClassName (cls) + " no es exacto");

                for (const auto& [cls, pos] : contained)
                {
                    const auto have = hitPositions (p, cls, window);
                    for (auto q : pos)
                        if (have.count (q) == 0)
                        {
                            errors.add (what + " compas " + juce::String (absBar + 1) + " (" + g.name + "): falta " + getClassName (cls));
                            break;
                        }
                }
            };

            auto checkFills = [&] (const Pattern& p, const GenerationReport& rep, const juce::String& what)
            {
                for (const auto& f : rep.fills)
                {
                    ++fills;
                    for (const auto& b : rep.bars)
                    {
                        const juce::Range<double> barRange (b.start, b.start + qpb);
                        const auto window = barRange.getIntersectionWith (f.range);
                        if (window.isEmpty())
                            continue;

                        const int absBar = (int) std::lround (b.start / qpb);
                        for (auto c : f.keptLines)
                        {
                            const char line = (char) c;
                            const bool isFree = ! fixed.containsChar (line) && ! core.containsChar (line);
                            const auto& g = lib.grooves[(size_t) (isFree ? b.decor : b.groove)];
                            const auto cls = lineClass (line);
                            if (cls != DrumClass::Count && hitPositions (p, cls, window) != linePositions (g, line, b.start, absBar, window, fixed.containsChar (line)))
                                errors.add (what + " fill " + f.name + " compas " + juce::String (absBar + 1) + ": " + juce::String::charToString (line) + " no sigue sonando");
                        }
                    }
                }
            };

            for (float in : { 0.0f, 0.35f, 0.7f, 1.0f })
                for (juce::uint32 seed = 1; seed <= 6; ++seed)
                    for (auto zone : { juce::Range<double> (0.0, 32.0), juce::Range<double> (8.0, 24.0) })
                    {
                        set.mode = GenMode::Variation;
                        set.intensity = in;
                        GenerationReport rep;
                        const auto p = PatternGenerator::generate (ss, ss.pattern, set, zone.getStart(), zone.getEnd(), seed, &rep);

                        for (const auto& b : rep.bars)
                        {
                            // Se comprueba el compas fuera de los fills.
                            double end = b.start + qpb;
                            for (const auto& f : rep.fills)
                                if (f.range.getStart() >= b.start - 1.0e-9 && f.range.getStart() < end)
                                    end = f.range.getStart();
                            ++bars;
                            checkBar (p, b, { b.start, end - 1.0e-6 }, "Variacion " + juce::String (juce::roundToInt (in * 100)) + "%");
                        }
                        checkFills (p, rep, "Variacion");
                    }

            // Modo Fill: lo que el genero no deja de tocar sigue sonando debajo.
            for (auto length : { FillLength::OneBeat, FillLength::TwoBeats, FillLength::OneBar })
                for (juce::uint32 seed = 1; seed <= 6; ++seed)
                {
                    set.mode = GenMode::Fill;
                    set.fillLength = length;
                    set.intensity = 0.7f;
                    GenerationReport rep;
                    const auto p = PatternGenerator::generate (ss, ss.pattern, set, 0, 0, seed, &rep);
                    checkFills (p, rep, "Fill");
                }

            // Control: el comprobador si detecta un compas roto (un kick movido una semicorchea).
            if (style == StyleId::House)
            {
                set.mode = GenMode::Variation;
                set.intensity = 0.0f;
                GenerationReport rep;
                auto p = PatternGenerator::generate (ss, ss.pattern, set, 0, 32.0, 3, &rep);
                for (auto& h : p.hits)
                    if (ss.slices[(size_t) h.sliceIndex].cls == DrumClass::Kick && std::abs (h.ppq - 4.0) < 1.0e-6)
                    {
                        h.ppq += 0.25;
                        break;
                    }
                const int before = errors.size();
                checkBar (p, rep.bars[1], { rep.bars[1].start, rep.bars[1].start + qpb - 1.0e-6 }, "control");
                check (errors.size() == before + 1, "el comprobador detecta un kick fuera de sitio");
                errors.removeRange (before, errors.size() - before);
            }

            totalBars += bars;
            totalFills += fills;
            check (errors.isEmpty(), getStyleName (style) + ": " + juce::String (bars) + " compases y " + juce::String (fills) + " fills respetan el genero"
                                        + (errors.isEmpty() ? juce::String() : " -> " + errors[0] + (errors.size() > 1 ? " (+" + juce::String (errors.size() - 1) + ")" : juce::String())));
        }

        std::cout << "    (" << totalBars << " compases y " << totalFills << " fills comprobados)" << std::endl;
    }

    // --- 8. Cambio de patron en el compas exacto (Evolucionar) ---------------
    std::cout << "\n8. Cambio en el compas exacto" << std::endl;
    {
        auto audio = std::make_shared<juce::AudioBuffer<float>> (1, (int) (2 * spq));
        for (int i = 0; i < (int) spq; ++i)
        {
            audio->setSample (0, i, 0.5f);
            audio->setSample (0, (int) spq + i, -0.25f);
        }

        auto make = [&] (juce::int64 src)
        {
            auto s = std::make_shared<PlaybackSnapshot>();
            s->audio = audio;
            s->sourceSampleRate = sr;
            s->sourceSamplesPerQuarter = spq;
            s->loopLengthQuarters = 4.0;
            for (double q : { 0.0, 1.0, 2.0, 3.0 })
                s->events.push_back ({ q, src, (juce::int64) (0.5 * spq), 1.0f, 0 });
            return s;
        };

        PatternPlayer p;
        p.prepare (sr);
        p.setSnapshot (make (0));
        p.queueSnapshot (make ((juce::int64) spq), 8.0);

        juce::AudioBuffer<float> b (1, blockSize);
        float before = 0.0f, after = 0.0f;
        for (juce::int64 at = 0; at < (juce::int64) (12.0 * spq); at += blockSize)
        {
            b.clear();
            p.process (b, makePosition (at, true), true);
            const double q = (double) at / spq;
            if (q > 7.0 && q < 7.4) before = b.getSample (0, 0);
            if (q > 8.0 && q < 8.4) after = b.getSample (0, 0);
        }

        check (std::abs (before - 0.5f) < 1.0e-3f && std::abs (after + 0.25f) < 1.0e-3f && p.getQueuedSwitchCount() == 1,
               "el patron en cola entra justo en el compas 3 (ppq 8)");

        // Fills en su sitio de la cancion: el patron vale 0,5 y el fill -0,25
        const auto base = make (0), fill = make ((juce::int64) spq);
        const auto plan = std::make_shared<FillPlan>();
        plan->fills.push_back ({ fill, 5.94, 7.1 });
        plan->fills.push_back ({ fill, 15.94, 17.1 });

        const auto play = [&] (std::shared_ptr<const FillPlan> fills, int size, double from, double to, bool queue = false)
        {
            PatternPlayer q;
            q.prepare (sr);
            q.setSnapshot (base);
            q.setFills (fills);
            if (queue)
                q.queueSnapshot (fill, 8.0);
            std::vector<float> out;
            juce::AudioBuffer<float> block (1, size);
            const auto start = (juce::int64) std::llround (from * spq);
            for (juce::int64 at = start; at < (juce::int64) (to * spq); at += size)
            {
                block.clear();
                q.process (block, makePosition (at, true), true);
                out.insert (out.end(), block.getReadPointer (0), block.getReadPointer (0) + size);
            }
            return out;
        };
        const auto valueAt = [&] (const std::vector<float>& a, double q) { return a[(size_t) std::llround (q * spq)]; };
        const auto isFill = [&] (const std::vector<float>& a, double q) { return std::abs (valueAt (a, q) + 0.25f) < 1.0e-3f; };

        const auto small = play (plan, 64, 0.0, 20.0), big = play (plan, 4096, 0.0, 20.0);
        bool right = true;
        for (int q = 0; q < 20; ++q)
            right = right && isFill (small, q + 0.2) == (q == 6 || q == 7 || q == 16 || q == 17);
        check (right, "los fills suenan solo en su sitio, y luego vuelve el patron");
        float apart = 0.0f;
        for (size_t i = 0; i < (size_t) (19.0 * spq); ++i)
            apart = juce::jmax (apart, std::abs (small[i] - big[i]));
        check (apart < 1.0e-6f, "y en la misma muestra con bloques de 64 y de 4096");

        const auto same = std::make_shared<FillPlan>();
        same->fills.push_back ({ make (0), 5.3, 9.77 });
        check (play (same, 333, 0.0, 20.0) == play (nullptr, 333, 0.0, 20.0), "un fill igual que el patron no cambia ni una muestra");

        const auto middle = play (plan, 512, 6.2, 8.4);
        check (isFill (middle, 0.1) && ! isFill (middle, 2.0), "al arrancar en mitad de un fill, suena el fill");

        const auto both = play (plan, 512, 0.0, 12.0, true);
        check (! isFill (both, 5.2) && isFill (both, 6.2) && isFill (both, 9.2), "un cambio en cola y un fill no se estorban");

        auto foreign = std::make_shared<PlaybackSnapshot> (*fill);
        foreign->audio = std::make_shared<juce::AudioBuffer<float>> (*audio);
        const auto old = std::make_shared<FillPlan>();
        old->fills.push_back ({ foreign, 5.94, 7.1 });
        check (play (old, 512, 0.0, 12.0) == play (nullptr, 512, 0.0, 12.0), "un fill de otra grabacion no suena");

        // Cambio inmediato sin cortar: el golpe de antes termina y el nuevo no empieza por la mitad
        for (const bool cut : { true, false })
        {
            PatternPlayer q;
            q.prepare (sr);
            q.setSnapshot (base);
            juce::AudioBuffer<float> block (1, 64);
            float before = 0.0f, after = 0.0f;
            for (juce::int64 at = 0; at < (juce::int64) (1.5 * spq); at += 64)
            {
                if (at / 64 == (juce::int64) (0.3 * spq) / 64)
                    q.setSnapshot (fill, cut);
                block.clear();
                q.process (block, makePosition (at, true), true);
                if (at <= (juce::int64) (0.4 * spq)) before = block.getSample (0, 0);
                if (at <= (juce::int64) (1.3 * spq)) after = block.getSample (0, 0);
            }
            check (std::abs (before - (cut ? -0.25f : 0.5f)) < 1.0e-3f && std::abs (after + 0.25f) < 1.0e-3f, cut ? "un cambio inmediato pasa al patron nuevo" : "y sin cortar, espera al siguiente golpe");
        }
    }

    // --- Un patron por escena ---------------------------------------------------
    std::cout << "\nPatrones por escena" << std::endl;
    {
        const auto make = [] (double ppq) { Pattern p; p.hits.push_back ({ 1, 0, ppq, 1.0f }); p.nextId = 2; return p; };
        const auto is = [] (const Pattern& p, double ppq) { return p.hits.size() == 1 && std::abs (p.hits[0].ppq - ppq) < 1.0e-9; };
        ScenePatterns s;
        s.store (0, make (0.0));
        const int a = s.keyOf ({ "A", 0 }), third = s.keyOf ({ "", 2 }), b = s.keyOf ({ "B", 1 });
        check (a == s.keyOf ({ "A", 7 }) && third == s.keyOf ({ "", 2 }) && third != s.keyOf ({ "", 3 }) && is (s.get (b), 0.0), "las escenas van por su nombre o, sin nombre, por su sitio");
        s.store (a, make (0.0));
        check (s.countOwn() == 0, "guardar el comun sin tocarlo no lo hace propio");
        s.store (a, make (1.0));
        s.store (third, make (2.0));
        s.store (0, make (3.0));
        check (is (s.get (a), 1.0) && is (s.get (b), 3.0) && is (s.get (third), 2.0) && s.countOwn() == 2, "cada una con el suyo y las demas con el comun");

        s.follow ({ "A", "B", "", "" }, { "Uno", "B", "Tres", "" });
        check (s.keyOf ({ "Uno", 0 }) == a && s.keyOf ({ "Tres", 2 }) == third, "cambio de nombre");
        s.follow ({ "Uno", "B", "Tres" }, { "B", "Uno", "Tres" });
        check (s.keyOf ({ "Uno", 1 }) == a && s.keyOf ({ "B", 0 }) == b, "cambio de orden: cada nombre con lo suyo");
        s.follow ({ "Uno", "Uno" }, { "Uno", "Dos" });
        const int copy = s.keyOf ({ "Dos", 1 });
        check (copy != a && is (s.get (copy), 1.0) && is (s.get (a), 1.0), "la copia con otro nombre se lleva el patron");
        s.follow ({ "Uno", "Dos" }, { "Dos" });
        check (is (s.get (a), 1.0), "borrar una escena no borra su patron: deshacer en Live la trae de vuelta");

        auto old = s;
        s.follow ({ "Uno" }, { "One" });
        old.adoptScenes (s);
        check (old.keyOf ({ "One", 0 }) == a && is (old.get (a), 1.0), "unos patrones guardados toman los nombres de ahora");
        s.reset (make (5.0));
        check (s.countOwn() == 0 && is (s.get (a), 5.0), "con otra grabacion, todas empiezan de nuevo");
    }

    // --- 9. Sin clics -----------------------------------------------------------
    std::cout << "\n9. Sin clics al cortar" << std::endl;
    {
        // Peor caso: un grave de 60 Hz a todo volumen, recortado en mitad de la
        // onda (no en un cruce por cero), movido de sitio, cortado por otro del
        // mismo grupo y con un salto del transporte.
        auto audio = std::make_shared<juce::AudioBuffer<float>> (1, (int) (4 * spq));
        for (int i = 0; i < audio->getNumSamples(); ++i)
            audio->setSample (0, i, 0.9f * (float) std::sin (juce::MathConstants<double>::twoPi * 60.0 * i / sr + 1.1));

        auto s = std::make_shared<PlaybackSnapshot>();
        s->audio = audio;
        s->sourceSampleRate = sr;
        s->sourceSamplesPerQuarter = spq;
        s->loopLengthQuarters = 4.0;
        const auto cut = (juce::int64) (0.37 * spq) + 17;   // empieza en un punto cualquiera de la onda
        s->events.push_back ({ 0.25, cut, (juce::int64) (0.6 * spq), 1.0f, 1 });
        s->events.push_back ({ 1.0, cut + 211, (juce::int64) (0.4 * spq), 1.0f, 0 });     // acaba en seco
        s->events.push_back ({ 2.0, cut + 503, (juce::int64) (2.0 * spq), 1.0f, 1 });
        s->events.push_back ({ 2.5, cut + 97, (juce::int64) (0.5 * spq), 1.0f, 1 });      // corta al anterior

        PatternPlayer p;
        p.prepare (sr);
        p.setSnapshot (s);

        juce::AudioBuffer<float> b (1, blockSize);
        float maxStep = 0.0f, last = 0.0f;
        const auto jumpAt = (juce::int64) (3.3 * spq);

        for (juce::int64 at = 0, host = 0; at < (juce::int64) (5.0 * spq); at += blockSize, host += blockSize)
        {
            if (at == (jumpAt / blockSize) * blockSize)
                host = (juce::int64) (0.4 * spq);   // el usuario salta en la linea de tiempo

            b.clear();
            p.process (b, makePosition (host, true), true);
            for (int i = 0; i < blockSize; ++i)
            {
                maxStep = juce::jmax (maxStep, std::abs (b.getSample (0, i) - last));
                last = b.getSample (0, i);
            }
        }

        // La pendiente natural de un seno de 60 Hz a 0,9 es 0,007 por muestra; un
        // clic seria un salto de decimas. Los fundidos lo mantienen muy abajo.
        check (maxStep < 0.03f, "sin saltos bruscos al empezar, acabar, cortar y saltar (max " + juce::String (maxStep, 4) + ")");
    }

    // --- 10. Exportar: audio, stems y MIDI ----------------------------------
    std::cout << "\n10. Exportar (audio, stems, MIDI)" << std::endl;
    {
        Session es;
        es.recording = rec;
        es.slices = slices;
        es.pattern = PatternOps::makeOriginal (rec, slices);
        const Groove gr;
        const auto loopSamples = (int) std::llround (rec.lengthInQuarters() * spq);

        const auto full = Exporter::render (es, gr);
        check (full.getNumSamples() == loopSamples && full.getNumChannels() == rec.audio->getNumChannels(),
               "el WAV dura exactamente el loop (" + juce::String (loopSamples) + " muestras)");

        double sig = 0.0, err = 0.0;
        for (int i = 0; i < loopSamples; ++i)
        {
            const float a = rec.audio->getSample (0, i);
            sig += (double) a * a;
            err += (double) (full.getSample (0, i) - a) * (full.getSample (0, i) - a);
        }
        const double snr = 10.0 * std::log10 (sig / juce::jmax (1.0e-20, err));
        check (snr > 50.0, "el patron original exportado suena como la grabacion (SNR " + juce::String (snr, 1) + " dB)");

        // Stems: uno por sonido y sumados dan la mezcla exacta
        const auto classes = Exporter::classesInPattern (es);
        juce::AudioBuffer<float> sum (full.getNumChannels(), loopSamples);
        sum.clear();
        for (auto c : classes)
        {
            const auto stem = Exporter::render (es, gr, (int) c);
            for (int ch = 0; ch < sum.getNumChannels(); ++ch)
                sum.addFrom (ch, 0, stem, ch, 0, loopSamples);
        }
        float maxDiff = 0.0f;
        for (int i = 0; i < loopSamples; ++i)
            maxDiff = juce::jmax (maxDiff, std::abs (sum.getSample (0, i) - full.getSample (0, i)));
        check (classes.size() == 5 && maxDiff < 1.0e-4f,
               juce::String ((int) classes.size()) + " stems que sumados dan la mezcla (dif. max " + juce::String (maxDiff, 6) + ")");

        // MIDI editado: una nota por golpe, en su sitio, con su nota de Drum Rack
        es.pattern.hits[1].ppq = 0.75;
        es.pattern.hits[1].gain = 0.5f;
        const auto midi = Exporter::buildMidi (es, gr, false);
        const auto* track = midi.getTrack (0);
        int notes = 0, tempoMicros = 0;
        bool positionOk = false, notesOk = true;
        for (int i = 0; i < track->getNumEvents(); ++i)
        {
            const auto& m = track->getEventPointer (i)->message;
            if (m.isTempoMetaEvent()) tempoMicros = (int) std::round (m.getTempoSecondsPerQuarterNote() * 1.0e6);
            if (! m.isNoteOn()) continue;
            ++notes;
            notesOk = notesOk && m.getChannel() == 10;
            const double expected = 0.75 * 960.0;   // la posicion del golpe es la de su ataque
            positionOk = positionOk || (std::abs (m.getTimeStamp() - expected) < 1.0 && m.getNoteNumber() == slices[(size_t) es.pattern.hits[1].sliceIndex].midiNote);
        }
        check (notes == (int) es.pattern.hits.size() && notesOk && midi.getTimeFormat() == 960,
               "MIDI del patron: " + juce::String (notes) + " notas en el canal 10");
        check (positionOk, "un golpe movido a 0.75 aparece en su sitio en el MIDI");
        check (tempoMicros == (int) std::round (60.0e6 / bpm), "el MIDI lleva el tempo del proyecto (" + juce::String (bpm, 0) + " BPM)");

        const auto original = Exporter::buildMidi (es, gr, true);
        int originalNotes = 0;
        for (int i = 0; i < original.getTrack (0)->getNumEvents(); ++i)
            originalNotes += original.getTrack (0)->getEventPointer (i)->message.isNoteOn() ? 1 : 0;
        check (originalNotes == (int) slices.size(), "MIDI original: un golpe por cada golpe grabado");

        // Archivos en disco
        const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("BeatShufflerExportTest");
        folder.deleteRecursively();
        const auto files = Exporter::exportTo (es, gr, folder, Exporter::All);

        bool wavOk = false;
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (new juce::FileInputStream (files.audio), true));
            wavOk = reader != nullptr && (int) reader->lengthInSamples == loopSamples && reader->bitsPerSample == 24
                 && std::abs (reader->sampleRate - sr) < 0.5;
        }

        bool midiFileOk = false;
        {
            juce::FileInputStream in (files.midi);
            juce::MidiFile readBack;
            midiFileOk = in.openedOk() && readBack.readFrom (in) && readBack.getNumTracks() == 1;
        }

        check (wavOk, "WAV en disco: 24 bits, " + juce::String (sr / 1000.0, 0) + " kHz, duracion exacta");
        check (midiFileOk && files.midiOriginal.existsAsFile(), "MIDI del patron y MIDI original en disco");
        check (files.stems.size() == (int) classes.size(), juce::String (files.stems.size()) + " stems en disco");
        folder.deleteRecursively();

        // Con la cancion y la seccion de Live delante
        const auto place = Exporter::namePrefix (juce::String::fromUTF8 ("  Mi canción: 2/4 "), "Estribillo");
        check (place == juce::String::fromUTF8 ("Mi canción 24 - Estribillo - "), "nombre con cancion y seccion, sin caracteres prohibidos: " + place);
        check (Exporter::namePrefix ({}, "Puente") == "Puente - " && Exporter::namePrefix ("Tema", {}) == "Tema - " && Exporter::namePrefix ({}, " ?? ").isEmpty(),
               "lo que no se sabe no se pone");
        check (Exporter::namePrefix (juce::String::repeatedString ("a", 90), juce::String::repeatedString ("b", 90)).length() == 30 + 24 + 6, "nombres largos, recortados");
        const auto placed = Exporter::exportTo (es, gr, folder, Exporter::All, {}, place);
        check (placed.audio.existsAsFile() && placed.midi.existsAsFile() && placed.midiOriginal.existsAsFile() && placed.stems.size() == (int) classes.size()
                   && placed.audio.getFileName().startsWith (place + "BeatShuffler ") && placed.stems[0].getParentDirectory().getFileName().startsWith (place + "BeatShuffler "),
               "los cuatro archivos llevan el nombre: " + placed.midi.getFileName());
        folder.deleteRecursively();
    }

    // --- 11. Capas separadas, IA y aprendizaje --------------------------------------
    std::cout << "\n11. Capas separadas, IA y aprendizaje" << std::endl;
    {
        check (NeuralClassifier::isAvailable(), "red neuronal integrada en el plugin (sin conexion)");

        // Un kick y un hat sueltos (plantillas) y luego los dos a la vez.
        const int seg = (int) (0.3 * sr);
        auto kickAt = [&] (int i) { const double t = i / sr; return (float) (0.8 * std::sin (2.0 * juce::MathConstants<double>::pi * (55.0 + 90.0 * std::exp (-t * 30.0)) * t) * std::exp (-t * 9.0)); };
        juce::Random noise (5);
        std::vector<float> hat ((size_t) seg);
        {
            float lp = 0.0f;
            for (int i = 0; i < seg; ++i)
            {
                const float n = noise.nextFloat() * 2.0f - 1.0f;
                lp = 0.3f * n + 0.7f * lp;
                hat[(size_t) i] = 0.5f * (n - lp) * (float) std::exp (-(i / sr) * 40.0);
            }
        }

        juce::AudioBuffer<float> audio (1, seg * 3);
        audio.clear();
        for (int i = 0; i < seg; ++i)
        {
            audio.setSample (0, i, kickAt (i));
            audio.setSample (0, seg + i, hat[(size_t) i]);
            audio.setSample (0, 2 * seg + i, kickAt (i) + hat[(size_t) i]);
        }

        LayerSeparator sep (audio, sr);
        sep.addTemplate (DrumClass::Kick, 0, seg);
        sep.addTemplate (DrumClass::ClosedHat, seg, seg);
        const auto layers = sep.separate (2 * seg, seg, { DrumClass::Kick, DrumClass::ClosedHat });

        double sumErr = 0.0, kickSig = 0.0, kickErr = 0.0, hatSig = 0.0, hatErr = 0.0;
        if (layers.size() == 2)
            for (int i = 0; i < seg; ++i)
            {
                const double k = layers[0].audio.getSample (0, i), h = layers[1].audio.getSample (0, i);
                sumErr = juce::jmax (sumErr, std::abs (k + h - audio.getSample (0, 2 * seg + i)));
                kickSig += (double) kickAt (i) * kickAt (i);
                kickErr += (k - kickAt (i)) * (k - kickAt (i));
                hatSig += (double) hat[(size_t) i] * hat[(size_t) i];
                hatErr += (h - hat[(size_t) i]) * (h - hat[(size_t) i]);
            }
        const double kickSdr = 10.0 * std::log10 (kickSig / juce::jmax (1.0e-12, kickErr));
        const double hatSdr = 10.0 * std::log10 (hatSig / juce::jmax (1.0e-12, hatErr));
        check (layers.size() == 2 && sumErr < 1.0e-3, "FAST: kick + hat en dos capas que suman el golpe original (error " + juce::String (sumErr, 6) + ")");
        check (kickSdr > 10.0 && hatSdr > 6.0, "FAST: calidad de cada capa (kick " + juce::String (kickSdr, 1) + " dB, hat " + juce::String (hatSdr, 1) + " dB)");

        // Las capas se guardan con el proyecto
        Session ls;
        ls.recording = rec;
        ls.recording.layers = std::make_shared<juce::AudioBuffer<float>> (1, seg);
        ls.recording.layers->copyFrom (0, 0, layers.empty() ? audio : layers[1].audio, 0, 0, seg);
        ls.slices = slices;
        Slice layer = slices.front();
        layer.cls = DrumClass::ClosedHat;
        layer.length = seg;
        layer.layerStart = 0;
        layer.group = 7;
        ls.slices.push_back (layer);
        ls.pattern = PatternOps::makeOriginal (ls.recording, ls.slices);
        Session loadedLayers;
        const bool okLoad = SessionIO::fromValueTree (SessionIO::toValueTree (ls), loadedLayers);
        float layerErr = 1.0f;
        if (okLoad && loadedLayers.recording.layers != nullptr)
        {
            layerErr = 0.0f;
            for (int i = 0; i < seg; ++i)
                layerErr = juce::jmax (layerErr, std::abs (loadedLayers.recording.layers->getSample (0, i) - ls.recording.layers->getSample (0, i)));
        }
        check (okLoad && loadedLayers.slices.size() == ls.slices.size() && loadedLayers.slices.back().isLayer()
                   && loadedLayers.slices.back().group == 7 && layerErr < 1.0e-5f,
               "las capas separadas y los grupos se guardan con el proyecto");

        // Una capa suena desde su audio propio
        {
            auto layerSnap = PatternOps::buildSnapshot (ls.recording, ls.slices, ls.pattern, Groove {}, MixState {});
            bool hasLayerEvent = false;
            for (const auto& e : layerSnap->events)
                hasLayerEvent = hasLayerEvent || (e.source == 1 && e.srcStart == 0 && e.srcLength == seg + e.fadeOut);
            check (hasLayerEvent && layerSnap->layers == ls.recording.layers, "la capa separada suena desde su propio audio");
        }

        // Un golpe reconstruido: en su sitio suena lo grabado; llevado a otro, el golpe limpio
        {
            auto rebuilt = ls;
            auto& s = rebuilt.slices.back();
            s.cleanStart = 16;
            s.cleanLength = seg / 2;
            const auto startsAt = [&] (double shift)
            {
                auto moved = rebuilt.pattern;
                for (auto& h : moved.hits)
                    h.ppq += shift;
                const auto snap = PatternOps::buildSnapshot (rebuilt.recording, rebuilt.slices, moved, Groove {}, MixState {});
                juce::int64 clean = 0, kept = 0;
                for (const auto& e : snap->events)
                {
                    clean += e.source == 1 && e.srcStart == 16 && e.srcLength == seg / 2 + e.fadeOut ? 1 : 0;
                    kept += e.source == 1 && e.srcStart == s.layerStart ? 1 : 0;
                }
                return std::pair (clean, kept);
            };
            const auto home = startsAt (0.0), away = startsAt (0.5);
            check (home.first == 0 && home.second > 0 && away.first > 0 && away.second == 0,
                   "un golpe reconstruido suena con lo grabado en su sitio y con el golpe limpio fuera de el");

            Session reloaded;
            check (SessionIO::fromValueTree (SessionIO::toValueTree (rebuilt), reloaded)
                       && reloaded.slices.back().cleanStart == 16 && reloaded.slices.back().cleanLength == seg / 2,
                   "el golpe limpio se guarda con el proyecto");
        }

        // La percusion sin pista propia no puede quitarle la suya a un golpe que suena a la vez
        {
            const double rate = 44100.0;
            const int at = 22050;
            const auto stemAt = [&] (float level)
            {
                auto b = std::make_shared<juce::AudioBuffer<float>> (1, 44100);
                b->clear();
                for (int i = at; i < at + 2000; ++i)
                    b->setSample (0, i, level * (i % 2 == 0 ? 1.0f : -1.0f));
                return b;
            };
            StemSeparator::Stems st;
            for (auto& s : st)
                s = stemAt (0.0f);
            st[StemSeparator::Kick] = stemAt (0.8f);
            st[StemSeparator::HiHat] = stemAt (0.2f);
            st[StemSeparator::Toms] = stemAt (0.01f);

            DrumAnalyzer::StemAttacks own;
            check (DrumAnalyzer::stemForPercussion (st, own, at, rate) == StemSeparator::Kick,
                   "percusion sola: se queda la pista que mas suena");
            own[StemSeparator::Kick].push_back (at + 100);
            check (DrumAnalyzer::stemForPercussion (st, own, at, rate) == StemSeparator::HiHat,
                   "percusion sobre un kick: el kick conserva su pista y ella toma la siguiente");
            own[StemSeparator::HiHat].push_back (at);
            check (DrumAnalyzer::stemForPercussion (st, own, at, rate) < 0,
                   "percusion sobre kick y hat sin sonido propio: no se queda ninguna pista");
            own[StemSeparator::Kick] = { at + 44000 };
            check (DrumAnalyzer::stemForPercussion (st, own, at, rate) == StemSeparator::Kick,
                   "un golpe lejano no reserva su pista");
            st[StemSeparator::Percussion] = stemAt (0.3f);
            check (DrumAnalyzer::stemForPercussion (st, own, at, rate) == StemSeparator::Percussion,
                   "percusion con pista propia que suena: se queda la suya, aunque otra suene mas");
            st[StemSeparator::Percussion] = nullptr;
            check (DrumAnalyzer::stemForPercussion (st, own, at, rate) == StemSeparator::Kick,
                   "sin la red grande no hay pista de percusion: como antes");
        }

        // Aprendizaje: tras corregir un golpe, uno igual sale con el tipo corregido.
        {
            const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("bs_learning_test.bin");
            file.deleteFile();
            HitClassifier hc (sr);
            std::vector<float> mono (audio.getReadPointer (0), audio.getReadPointer (0) + seg * 2);
            const auto f = hc.extract (mono, seg, seg, seg);
            auto before = NeuralClassifier::predict (f);
            const auto top = [] (const NeuralClassifier::Scores& s) { return (DrumClass) std::distance (s.begin(), std::max_element (s.begin(), s.end())); };
            const auto wanted = top (before) == DrumClass::Shaker ? DrumClass::Perc : DrumClass::Shaker;

            {
                UserLearning learning (file);
                learning.add (f, wanted);
            }
            UserLearning reloaded (file);
            auto after = before;
            const float w = reloaded.adjust (f, after);
            check (reloaded.size() == 1 && w > 0.5f && top (after) == wanted,
                   "aprende de una correccion (" + juce::String (getClassName (top (before))) + " -> " + getClassName (wanted) + ") y la recuerda al reabrir");

            // Un sonido muy distinto no se ve afectado
            const auto fk = hc.extract (mono, 0, seg, 0);
            auto kickScores = NeuralClassifier::predict (fk);
            check (reloaded.adjust (fk, kickScores) == 0.0f, "un sonido distinto no cambia por esa correccion");
            file.deleteFile();
        }
    }

    // --- 12. Segundo oido ------------------------------------------------------------
    std::cout << "\n12. Segundo oido (HitListener)" << std::endl;
    check (HitListener::isAvailable(), "la red del segundo oido esta junto al programa");
    if (HitListener::isAvailable())
    {
        const auto familiesAt = [] (const HitListener::Heard& h, int family, float threshold)
        {
            std::vector<double> at;
            for (const auto& hit : HitListener::pick (h, family, threshold)) at.push_back (hit.seconds);
            return at;
        };
        const auto same = [] (const std::vector<double>& a, const std::vector<double>& b, double shift, double period)
        {
            if (a.size() != b.size()) return false;
            for (double t : a)
            {
                const double wanted = std::fmod (t + shift, period);
                if (std::none_of (b.begin(), b.end(), [&] (double u) { const double d = std::abs (u - wanted); return juce::jmin (d, period - d) < 0.0151; }))
                    return false;
            }
            return true;
        };

        // Dos compases: kick en 1 y 3, caja en 2 y 4, y en el segundo compas una caja encima de un kick
        const int n = (int) std::llround (8 * spq);
        const double seconds = n / sr;
        std::vector<float> loop ((size_t) n, 0.0f);
        std::mt19937 rng (77);
        const auto put = [&] (DrumClass c, double ppq, float gain)
        {
            const auto s = synth (c, rng);
            for (size_t i = 0; i < s.size(); ++i)
                loop[((size_t) std::llround (ppq * spq) + i) % loop.size()] += gain * s[i];
        };
        for (double q : { 0.0, 2.0, 4.0, 6.0 }) put (DrumClass::Kick, q, 1.0f);
        for (double q : { 1.0, 3.0, 5.0, 6.0, 7.0 }) put (DrumClass::Snare, q, 0.8f);
        for (double q = 0.5; q < 8.0; q += 1.0) put (DrumClass::ClosedHat, q, 0.7f);

        const auto full = HitListener::listen (loop.data(), n, sr);
        check (full.isValid() && std::abs (full.frames / HitListener::framesPerSecond - seconds) < 0.03, "oye el loop entero (" + juce::String (full.frames) + " tramas)");
        const auto kicks = familiesAt (full, OnsetNet::Kick, 0.22f), snares = familiesAt (full, OnsetNet::Snare, 0.16f);
        check (same ({ 0.0, 1.0, 2.0, 3.0 }, kicks, 0.0, seconds), "oye los 4 kicks, tambien el del primer instante (" + juce::String ((int) kicks.size()) + ")");
        check (same ({ 0.5, 1.5, 2.5, 3.0, 3.5 }, snares, 0.0, seconds), "oye las 5 cajas, tambien la que cae sobre un kick (" + juce::String ((int) snares.size()) + ")");

        // Da igual el nivel de grabacion
        auto quiet = loop;
        for (auto& x : quiet) x *= 0.05f;
        const auto soft = HitListener::listen (quiet.data(), n, sr);
        double worst = 0.0;
        for (size_t i = 0; i < juce::jmin (soft.value.size(), full.value.size()); ++i)
            worst = juce::jmax (worst, (double) std::abs (soft.value[i] - full.value[i]));
        check (soft.frames == full.frames && worst < 1.0e-3, "26 dB mas bajo oye lo mismo (diferencia maxima " + juce::String (worst, 6) + ")");

        // Un loop no tiene principio: girarlo gira lo que oye
        auto turned = loop;
        std::rotate (turned.begin(), turned.begin() + (std::ptrdiff_t) std::llround (3 * spq), turned.end());
        const auto moved = HitListener::listen (turned.data(), n, sr);
        const double shift = seconds - 3 * spq / sr;
        check (same (kicks, familiesAt (moved, OnsetNet::Kick, 0.22f), shift, seconds) && same (snares, familiesAt (moved, OnsetNet::Snare, 0.16f), shift, seconds),
               "si el loop empieza en otro sitio oye los mismos golpes");

        // Otra frecuencia de muestreo
        for (const double rate : { 44100.0, 96000.0 })
        {
            const int m = (int) std::llround (seconds * rate);
            std::vector<float> other ((size_t) m, 0.0f);
            for (int i = 0; i < m; ++i)
            {
                const double x = i * sr / rate;
                const int k = (int) x;
                const float a = loop[(size_t) (k % n)], b = loop[(size_t) ((k + 1) % n)];
                other[(size_t) i] = a + (float) (x - k) * (b - a);
            }
            const auto h = HitListener::listen (other.data(), m, rate);
            check (same (kicks, familiesAt (h, OnsetNet::Kick, 0.22f), 0.0, seconds) && same (snares, familiesAt (h, OnsetNet::Snare, 0.16f), 0.0, seconds),
                   "a " + juce::String (rate, 0) + " Hz oye los mismos golpes");
        }

        // Casos limite
        const std::vector<float> silence ((size_t) sr, 0.0f);
        const auto nothing = HitListener::listen (silence.data(), (int) silence.size(), sr);
        int invented = 0;
        for (int f = 0; f < HitListener::numFamilies; ++f) invented += (int) HitListener::pick (nothing, f, 0.1f).size();
        check (invented == 0, "en silencio no oye nada");
        check (! HitListener::listen (loop.data(), 0, sr).isValid(), "sin audio devuelve vacio");
        const auto tiny = HitListener::listen (loop.data(), 200, sr);
        bool finite = true;
        for (float v : tiny.value) finite = finite && std::isfinite (v);
        check (finite, "con 4 ms de audio no falla");

        // En el analisis: con el, la caja que cae sobre un kick; sin el, ni quita ni pone
        const auto analyseLoop = [&] (const std::vector<float>& audio, bool second, SeparationMode mode)
        {
            Recording take;
            take.audio = std::make_shared<juce::AudioBuffer<float>> (1, n);
            take.audio->copyFrom (0, 0, audio.data(), n);
            take.sampleRate = sr;
            take.bpm = bpm;
            take.bars = 2;
            AnalysisOptions options;
            options.separation = mode;
            options.secondEar = second;
            return DrumAnalyzer::analyze (take, options);
        };
        const auto analyse = [&] (bool second, SeparationMode mode) { return analyseLoop (loop, second, mode); };
        const auto without = analyse (false, SeparationMode::Fast), with = analyse (true, SeparationMode::Fast), off = analyse (true, SeparationMode::Off);
        const auto snareAt = [&] (const AnalysisResult& r, double ppq)
        {
            return std::any_of (r.slices.begin(), r.slices.end(), [&] (const Slice& s)
                                { return HitListener::familyOf (s.cls) == OnsetNet::Snare && std::abs (s.start + s.attack - ppq * spq) < 0.03 * sr; });
        };
        const auto countIn = [] (const AnalysisResult& r, int family)
        {
            return (int) std::count_if (r.slices.begin(), r.slices.end(), [family] (const Slice& s) { return HitListener::familyOf (s.cls) == family; });
        };
        const auto snaresIn = [&] (const AnalysisResult& r) { return countIn (r, OnsetNet::Snare); };
        check (without.heardAdded == 0 && without.heardRemoved == 0, "apagado no cambia nada");
        check (off.heardAdded == 0 && off.heardRemoved == 0, "sin separacion no interviene");
        bool all = true;
        for (double q : { 1.0, 3.0, 5.0, 6.0, 7.0 }) all = all && snareAt (with, q);
        check (all && snaresIn (with) == 5, "FAST: el analisis tiene las 5 cajas, ni una mas (" + juce::String ((int) snaresIn (with)) + "; sin el, " + juce::String ((int) snaresIn (without)) + ")");
        // El kick del primer instante no puede salir otra vez en el ultimo (el final del loop es el principio),
        // ni aunque el corte caiga unos milisegundos antes o despues del golpe
        check (countIn (with, OnsetNet::Kick) == 4, "FAST: 4 kicks, el primero no se repite al final del loop (" + juce::String (countIn (with, OnsetNet::Kick)) + ")");
        for (const double ms : { 4.0, -4.0 })
        {
            auto shifted = loop;
            const auto by = (std::ptrdiff_t) std::llround (std::abs (ms) * 0.001 * sr);
            std::rotate (shifted.begin(), ms > 0.0 ? shifted.end() - by : shifted.begin() + by, shifted.end());
            const auto a = analyseLoop (shifted, false, SeparationMode::Fast), b = analyseLoop (shifted, true, SeparationMode::Fast);
            check (countIn (b, OnsetNet::Kick) <= juce::jmax (4, countIn (a, OnsetNet::Kick)), "con el corte a " + juce::String (ms, 0) + " ms del kick, tampoco ("
                   + juce::String (countIn (a, OnsetNet::Kick)) + " -> " + juce::String (countIn (b, OnsetNet::Kick)) + ")");
        }
        check (countIn (with, OnsetNet::Hat) >= countIn (without, OnsetNet::Hat) && countIn (with, OnsetNet::Cymbal) == 0,
               "ni pierde hats ni los convierte en platos (" + juce::String (countIn (without, OnsetNet::Hat)) + " -> " + juce::String (countIn (with, OnsetNet::Hat)) + ")");

        for (const auto* r : { &without, &with })
        {
            juce::String wrong;
            for (size_t i = 0; i < r->slices.size(); ++i)
            {
                const auto& s = r->slices[i];
                // Una capa puede durar mas alla del final del loop (sigue por el principio), pero su audio tiene que existir
                const juce::int64 available = ! s.isLayer() ? n : r->layers != nullptr ? r->layers->getNumSamples() : 0;
                if ((i > 0 && r->slices[i - 1].start > s.start) || s.start < 0 || s.length <= 0 || s.start + s.attack >= n || s.audioStart() + s.length > available)
                    wrong << " " << (int) i << ":" << getClassName (s.cls) << "@" << s.start << "+" << s.length;
            }
            check (wrong.isEmpty(), juce::String (r == &with ? "con" : "sin") + " el, los golpes quedan en orden y dentro del loop" + wrong);
        }
    }

    std::cout << "\n" << (failures == 0 ? "TODO CORRECTO" : juce::String (failures) + " FALLO(S)") << std::endl;
    return failures == 0 ? 0 : 1;
}
