// Simula una sesion completa con el procesador real (grabar 2 compases, analizar,
// reproducir) y guarda capturas de la interfaz en PNG, sin necesidad de DAW.

#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include "KilledThreads.h"
#include "OwnUserData.h"
#include "FakeLive.h"
#include "PluginEditor.h"
#include <set>
#include <tuple>
#include "dsp/HitClassifier.h"
#include "dsp/DrumAnalyzer.h"
#include "dsp/HitListener.h"
#include "ui/UserSettings.h"
#include "ui/StatusDisplay.h"
#include "export/Exporter.h"
#include <iostream>
#include <random>

namespace
{
    constexpr double sr = 48000.0;
    constexpr double bpm = 124.0;
    constexpr double spq = sr * 60.0 / bpm;
    constexpr int blockSize = 512;

    struct FakePlayHead : juce::AudioPlayHead
    {
        juce::int64 samplePos = 0;
        bool playing = true;

        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo info;
            info.setIsPlaying (playing);
            info.setBpm (bpm);
            info.setTimeSignature (TimeSignature { 4, 4 });
            const double ppq = (double) samplePos / spq;
            info.setPpqPosition (ppq);
            info.setPpqPositionOfLastBarStart (std::floor (ppq / 4.0) * 4.0);
            info.setTimeInSamples (samplePos);
            return info;
        }
    };

    /** Loop de bateria variado: kick, snare, clap, hats, toms, cowbell. */
    std::vector<float> makeSong (int bars)
    {
        std::mt19937 rng (7);
        std::uniform_real_distribution<float> noise (-1.0f, 1.0f);
        std::vector<float> song ((size_t) (bars * 4 * spq + sr), 0.0f);

        auto add = [&] (double ppq, auto&& gen, double seconds)
        {
            const auto start = (size_t) std::llround (ppq * spq);
            for (size_t i = 0; i < (size_t) (seconds * sr) && start + i < song.size(); ++i)
                song[start + i] += gen ((double) i / sr);
        };

        double kickPhase = 0.0;
        auto kick = [&] (double t) { if (t == 0.0) kickPhase = 0.0;
                                     kickPhase += juce::MathConstants<double>::twoPi * (45.0 + 110.0 * std::exp (-t * 30.0)) / sr;
                                     return (float) (0.9 * std::sin (kickPhase) * std::exp (-t * 9.0)); };
        float h1 = 0, hx = 0, h2 = 0, hx2 = 0;
        auto hat = [&] (double t, double d) { const float n = noise (rng);
                                              h1 = 0.5f * (h1 + n - hx); hx = n; h2 = 0.5f * (h2 + h1 - hx2); hx2 = h1;
                                              return (float) (0.5 * h2 * std::exp (-t * d)); };
        auto snare = [&] (double t) { return (float) (0.4 * noise (rng) * std::exp (-t * 20.0)
                                                    + 0.4 * std::sin (juce::MathConstants<double>::twoPi * 190.0 * t) * std::exp (-t * 25.0)); };
        auto tom = [&] (double t, double f) { return (float) (0.7 * std::sin (juce::MathConstants<double>::twoPi * f * (1.0 + 0.3 * std::exp (-t * 20.0)) * t) * std::exp (-t * 7.0)); };
        auto cow = [&] (double t) { return (float) (0.3 * (std::sin (juce::MathConstants<double>::twoPi * 545.0 * t) + std::sin (juce::MathConstants<double>::twoPi * 815.0 * t)) * std::exp (-t * 14.0)); };

        for (int b = 0; b < bars; ++b)
        {
            const double o = b * 4.0;
            add (o + 0.0, kick, 0.35);  add (o + 2.0, kick, 0.35);  add (o + 2.75, kick, 0.35);
            add (o + 1.0, snare, 0.25); add (o + 3.0, snare, 0.25);
            for (int i = 0; i < 8; ++i)
                if (i % 2 == 1) add (o + i * 0.5, [&] (double t) { return hat (t, i == 5 ? 8.0 : 70.0); }, i == 5 ? 0.3 : 0.06);
            add (o + 1.75, cow, 0.2);
            if (b % 2 == 1) { add (o + 3.25, [&] (double t) { return tom (t, 180.0); }, 0.25);
                              add (o + 3.5,  [&] (double t) { return tom (t, 120.0); }, 0.25); }
        }

        return song;
    }
}

class UICheck
{
public:
    bool finished = false;

    void initialise (const juce::String& commandLine)
    {
        const auto exeDir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
        outDir = commandLine.unquoted().isNotEmpty() ? juce::File (commandLine.unquoted()) : exeDir.getChildFile ("ui-check");
        outDir.createDirectory();

        // Sin ellas HQ se probaria en FAST y con un solo oido
        report (bs::StemSeparator::isModelAvailable() && bs::HitListener::isAvailable(), "las redes estan junto al programa");

        song = makeSong (8);
        processor = std::make_unique<BeatShufflerProcessor>();
        processor->setPlayHead (&playHead);
        processor->setPlayConfigDetails (2, 2, sr, blockSize);
        processor->prepareToPlay (sr, blockSize);

        if (forManual)
            bs::UserSettings::get().setTourDisabled (true);   // antes de abrir la ventana: en las capturas no sale el tour
        editor.reset (processor->createEditor());
        editor->setSize (1150, 816);
        if (! forManual)
            welcomeTour();

        if (! forManual)
        {
            snapshot ("1-vacio.png");
            knobSheet();
        }
        processor->setBars (2);
        processor->startRecording();
        playHead.samplePos = (juce::int64) (1.3 * spq);   // play a mitad del compas 1
    }

    void shutdown()
    {
        editor = nullptr;
        processor = nullptr;
    }

    /** Solo una de las pruebas largas, sin la sesion con capturas: asi se pueden pasar a la vez. */
    void runAlone (const juce::String& part, const juce::File& folder)
    {
        outDir = folder;
        outDir.createDirectory();
        bs::UserSettings::get().setTourDisabled (true);

        if (part == "soltar")         dropping();
        else if (part == "memoria")   modeMemory();
        else if (part == "toms")      addedToms();
        else if (part == "cerrar")    closing();
        else if (part == "live")      withLive();
        else if (part == "secciones") sectionFills();
        else if (part == "escenas")   scenePatterns();
        else if (part == "suelto")    standaloneApp();
        else                          report (false, "no existe la parte " + part);
        writeSummary();
    }

    /** Las capturas y la revision de la interfaz, sin las pruebas largas. */
    bool onlyLook = false;
    /** Solo las imagenes del manual. */
    bool forManual = false;

    /** La vista principal (todos los controles estan dentro de ella). */
    BeatShufflerMainView* root() const
    {
        return &dynamic_cast<BeatShufflerEditor&> (*editor).getMainView();
    }

    void quit() { finished = true; }

    void tick()
    {
        ++ticks;

        // ~40 ms de audio por tick: suficiente para ver la grabacion en curso.
        for (int i = 0; i < 4; ++i)
            processBlock();

        const auto state = processor->getRecorder().getState();

        if (! tookRecordingShot && state == bs::SyncRecorder::State::Recording
            && processor->getRecorder().getNumRecorded() > processor->getRecorder().getTargetLength() * 6 / 10)
        {
            pumpEditor();
            if (forManual)
                save (editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f), "grabando.png");
            else
                snapshot ("2-grabando.png");
            tookRecordingShot = true;
        }

        if (state == bs::SyncRecorder::State::Idle && ! processor->isAnalyzing()
            && processor->getSession().recording.isValid())
        {
            // Fotogramas del dado mientras rueda (para la hoja de animacion).
            if (step == 12)
                if (auto* d = find<bs::DiceButton>(); d != nullptr && d->isRolling())
                    diceFrames.push_back (d->createComponentSnapshot (d->getLocalBounds(), true, 2.0f));

            // Cada paso deja varios ticks para que el editor se refresque.
            if (++idleTicks % 12 == 0)
                runEditStep (step++);
        }

        if (ticks > 4000)
        {
            outDir.getChildFile ("resumen.txt").replaceWithText ("TIMEOUT\n");
            quit();
        }
    }

private:
    //==============================================================================
    // Edicion simulada con el raton, como lo haria un usuario.

    bs::PatternView* findPatternView() const
    {
        for (auto* c : root()->getChildren())
            if (auto* pv = dynamic_cast<bs::PatternView*> (c))
                return pv;
        return nullptr;
    }

    juce::Button* findButton (const juce::String& text) const
    {
        for (auto* c : root()->getChildren())
            if (auto* b = dynamic_cast<juce::Button*> (c))
                if (b->getButtonText() == text)
                    return b;
        return nullptr;
    }

    // Misma geometria que PatternView (margen 10/8, regla 20, etiquetas 136).
    juce::Rectangle<float> contentArea (bool lanes) const
    {
        auto r = findPatternView()->getLocalBounds().toFloat().reduced (10.0f, 8.0f).withTrimmedTop (20.0f);
        return lanes ? r.withTrimmedLeft (136.0f) : r;
    }

    /** Centro de los botones M / S de la etiqueta de un carril (misma geometria que PatternView). */
    juce::Point<float> laneButton (bs::DrumClass cls, bool solo) const
    {
        const auto labels = findPatternView()->getLocalBounds().toFloat().reduced (10.0f, 8.0f).withTrimmedTop (20.0f).withWidth (136.0f);
        const float y = laneY (cls);
        std::set<int> present;
        for (const auto& s : processor->getSession().slices)
            if (! s.generated)
                present.insert ((int) s.cls);
        const float rowH = contentArea (true).getHeight() / (float) present.size();
        const float h = juce::jlimit (10.0f, 18.0f, rowH - 6.0f);
        const float lockX = labels.getRight() - 6.0f - h - 2.0f;
        const float soloX = lockX - h - 4.0f;
        const float muteX = soloX - h - 3.0f;
        return { (solo ? soloX : muteX) + h * 0.5f, y };
    }

    float xFor (double q, bool lanes) const
    {
        const auto c = contentArea (lanes);
        return c.getX() + (float) (processor->getGroove().warp (q) / processor->getSession().recording.lengthInQuarters()) * c.getWidth();
    }

    float laneY (bs::DrumClass cls) const
    {
        std::set<int> present;
        for (const auto& s : processor->getSession().slices)
            if (! s.generated)
                present.insert ((int) s.cls);
        const int index = (int) std::distance (present.begin(), present.find ((int) cls));
        const auto c = contentArea (true);
        return c.getY() + c.getHeight() * ((float) index + 0.5f) / (float) present.size();
    }

    void drag (juce::Point<float> from, juce::Point<float> to, juce::ModifierKeys mods = {})
    {
        auto* pv = findPatternView();
        auto src = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        const auto pressed = mods.withFlags (juce::ModifierKeys::leftButtonModifier);

        auto event = [&] (juce::Point<float> p, juce::ModifierKeys m, bool dragged)
        {
            return juce::MouseEvent (src, p, m, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, pv, pv, now, from, now, 1, dragged);
        };

        pv->mouseDown (event (from, pressed, false));
        for (int i = 1; i <= 6; ++i)
            pv->mouseDrag (event (from + (to - from) * ((float) i / 6.0f), pressed, true));
        pv->mouseUp (event (to, mods, from != to));
    }

    int countAt (double q, bs::DrumClass cls) const
    {
        int n = 0;
        const auto& s = processor->getSession();
        for (const auto& h : s.pattern.hits)
            if (std::abs (h.ppq - q) < 0.02 && s.slices[(size_t) h.sliceIndex].cls == cls)
                ++n;
        return n;
    }

    const bs::PatternHit* hitAt (double q, bs::DrumClass cls) const
    {
        const auto& s = processor->getSession();
        for (const auto& h : s.pattern.hits)
            if (std::abs (h.ppq - q) < 0.02 && s.slices[(size_t) h.sliceIndex].cls == cls)
                return &h;
        return nullptr;
    }

    /** Deja en el patron solo lo que toca el loop de prueba (makeSong), para que las pruebas de edicion no
        dependan de si el analisis oye un hat de mas en una caja hecha de ruido. Devuelve cuantos sobraban. */
    int keepWhatWasPlayed()
    {
        const auto& s = processor->getSession();
        const auto played = [] (double q, bs::DrumClass cls)
        {
            const auto any = [beat = std::fmod (q + 0.02, 4.0) - 0.02] (std::initializer_list<double> at)
            { return std::any_of (at.begin(), at.end(), [beat] (double x) { return std::abs (beat - x) < 0.03; }); };
            switch (cls)
            {
                case bs::DrumClass::Kick:      return any ({ 0.0, 2.0, 2.75 });
                case bs::DrumClass::Snare:     return any ({ 1.0, 3.0 });
                case bs::DrumClass::ClosedHat: return any ({ 0.5, 1.5, 3.5 });
                case bs::DrumClass::OpenHat:   return any ({ 2.5 });
                case bs::DrumClass::Tom:       return any ({ 3.25, 3.5 });
                default:                       return any ({ 1.75 });   // el cencerro
            }
        };
        auto pattern = processor->getPattern();
        const auto before = pattern.hits.size();
        pattern.hits.erase (std::remove_if (pattern.hits.begin(), pattern.hits.end(), [&] (const bs::PatternHit& h)
                                            { return ! played (h.ppq, s.slices[(size_t) h.sliceIndex].cls); }), pattern.hits.end());
        const int extra = (int) (before - pattern.hits.size());
        if (extra > 0)
            processor->applyPatternEdit (pattern, "Prueba");
        return extra;
    }

    template <typename ComponentType>
    ComponentType* find() const
    {
        for (auto* c : root()->getChildren())
            if (auto* typed = dynamic_cast<ComponentType*> (c))
                return typed;
        return nullptr;
    }

    juce::MouseEvent mouseEvent (juce::Component& c, juce::Point<float> p, juce::ModifierKeys mods, bool down) const
    {
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p,
                                 down ? mods.withFlags (juce::ModifierKeys::leftButtonModifier) : mods,
                                 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, p, now, 1, false);
    }

    void click (juce::Component& c, juce::Point<float> p, juce::ModifierKeys mods = {})
    {
        c.mouseDown (mouseEvent (c, p, mods, true));
        c.mouseUp (mouseEvent (c, p, mods, false));
    }

    std::vector<std::tuple<double, int, float>> signature() const
    {
        std::vector<std::tuple<double, int, float>> v;
        for (const auto& h : processor->getPattern().hits)
            v.push_back ({ h.ppq, h.sliceIndex, h.gain });
        std::sort (v.begin(), v.end());
        return v;
    }

    std::vector<double> kickPositions() const
    {
        std::vector<double> v;
        const auto& s = processor->getSession();
        for (const auto& h : s.pattern.hits)
            if (s.slices[(size_t) h.sliceIndex].cls == bs::DrumClass::Kick)
                v.push_back (h.ppq);
        std::sort (v.begin(), v.end());
        return v;
    }

    void report (bool ok, const juce::String& what)
    {
        log << (ok ? "  [OK]   " : "  [FALLO] ") << what << "\n";
        failures += ok ? 0 : 1;
    }

    /** Las imagenes del manual (docs/manual/capturas), al doble de tamano, y donde esta cada control. */
    void manualStep (int n)
    {
        const auto shot = [this] (const juce::String& name) { save (editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f), name + ".png"); };
        auto settings = processor->getGeneratorSettings();

        switch (n)
        {
            case 1:
            {
                shot ("onda");
                places = new juce::DynamicObject();
                for (auto* c : root()->getChildren())
                    if (c->getComponentID().isNotEmpty())
                        places->setProperty (c->getComponentID(), juce::Array<juce::var> { c->getX(), c->getY(), c->getWidth(), c->getHeight() });
                outDir.getChildFile ("controles.json").replaceWithText (juce::JSON::toString (juce::var (places.get())), false, false, "\n");
                findButton ("CARRILES")->onClick();
                settings.style = bs::findStyle ("funk");
                processor->setGeneratorSettings (settings);
                processor->toggleLock (bs::DrumClass::Kick);
                processor->rollDice();
                processor->setSelection (4.0, 8.0);
                break;
            }
            case 3:
                shot ("carriles");
                processor->makeCandidates (4);
                break;
            case 5:
                shot ("propuestas");
                processor->acceptCandidate();
                root()->setDayMode (true);
                break;
            case 7:
                shot ("dia");
                root()->setDayMode (false);
                root()->startTour (true);
                root()->getGuide().showStep (7);
                break;
            case 9:
                shot ("tour");
                root()->startSectionGuide (BeatShufflerMainView::Section::Dice);
                root()->getGuide().showStep (3);
                break;
            case 11:
                shot ("guia");
                root()->getGuide().stop();
                fakeLive = std::make_unique<FakeLive> (processor->link());
                fakeLive->select (1, "Funk 124", juce::File::getSpecialLocation (juce::File::currentExecutableFile), true, 0.0, 4.0, bpm);
                fakeLive->locators ({ { 0.0, "Intro" }, { 32.0, "Estribillo" } });
                processor->setSectionFills (true);
                fakeLive->scenes ({ "Estrofa", "Estribillo" });
                fakeLive->scene (1, "Estribillo");
                processor->setScenePatterns (true);
                break;
            case 13:
                shot ("live");
                for (const auto* id : { "clip-de-live", "midi-a-live", "fill-de-seccion", "patron-por-escena" })
                    if (auto* c = root()->findChildWithID (id))
                        places->setProperty (id, juce::Array<juce::var> { c->getX(), c->getY(), c->getWidth(), c->getHeight() });
                outDir.getChildFile ("controles.json").replaceWithText (juce::JSON::toString (juce::var (places.get())), false, false, "\n");
                quit();
                break;
            default:
                break;
        }
    }

    void runEditStep (int n)
    {
        if (forManual)
        {
            manualStep (n);
            return;
        }

        const bool lanes = processor->getViewMode() == BeatShufflerProcessor::ViewMode::Lanes;
        auto* pv = findPatternView();
        const auto c = contentArea (lanes);

        switch (n)
        {
            case 0:
            {
                snapshot ("3-analizado.png");
                const auto& s = processor->getSession();
                std::array<int, bs::numDrumClasses> counts {};
                for (const auto& sl : s.slices)
                    ++counts[(size_t) sl.cls];
                log << "golpes: " << (int) s.slices.size() << "\n";
                for (int k = 0; k < bs::numDrumClasses; ++k)
                    if (counts[(size_t) k] > 0)
                        log << bs::getClassName ((bs::DrumClass) k) << ": " << counts[(size_t) k] << "  ";
                if (juce::SystemStats::getEnvironmentVariable ("BS_FEATURES", {}).isNotEmpty())
                {
                    std::vector<float> mono ((size_t) s.recording.audio->getNumSamples());
                    for (int i = 0; i < s.recording.audio->getNumSamples(); ++i)
                        mono[(size_t) i] = s.recording.audio->getSample (0, i);
                    bs::HitClassifier hc (sr);
                    for (size_t i = 0; i < s.slices.size(); ++i)
                    {
                        const auto& sl = s.slices[i];
                        const auto f = hc.extract (mono, sl.start, sl.length, sl.start - (i > 0 ? s.slices[i - 1].start : 0));
                        const auto alone = hc.classify (f);
                        log << "\n" << juce::String (sl.start / spq, 2) << " " << bs::getClassName (sl.cls) << " (solo: " << bs::getClassName (alone.cls) << ")"
                            << " body " << juce::String (f.low + f.lowMid, 2) << " hi " << juce::String (f.high + f.air, 2)
                            << " wire " << juce::String (f.wireNoise, 0) << " lowPk " << juce::String (f.lowPeakHz, 0)
                            << " bodyDb " << juce::String (juce::jmax (f.profile[4], f.profile[5], f.profile[6]), 0)
                            << " hiTon " << juce::String (f.hiTonality, 0) << " dec " << juce::String (f.decaySec * 1000, 0)
                            << " att " << juce::String (f.attackSec * 1000, 0) << " ton " << juce::String (f.tonality, 0);
                    }
                }
                if (juce::SystemStats::getEnvironmentVariable ("BS_TRACE", {}).isNotEmpty())
                {
                    // Lo que pasa en cada etapa con este loop (mismo analisis, con registro)
                    bs::AnalysisTrace trace;
                    bs::AnalysisOptions o;
                    o.separation = bs::SeparationMode::Fast;
                    o.trace = &trace;
                    bs::DrumAnalyzer::analyze (s.recording, o);
                    for (const auto& t : trace.slices)
                    {
                        log << "\n" << juce::String ((double) (t.start + t.attack) / spq, 2) << " " << bs::getClassName (t.cls) << ": " << t.why
                            << " (grupo " << t.cluster << " de " << t.clusterSize << ") | separacion: " << t.separation;
                        for (const auto& l : t.layers)
                            log << "\n      capa " << (l.cls == bs::DrumClass::Count ? juce::String ("-") : bs::getClassName (l.cls)) << ": " << l.why
                                << " valor " << juce::String (l.value, 2) << (l.added ? " ANADIDA" : "");
                    }
                }

                log << "\n";
                const int extra = keepWhatWasPlayed();
                report (countAt (0.0, bs::DrumClass::Kick) == 1 && countAt (2.0, bs::DrumClass::Kick) == 1 && countAt (1.0, bs::DrumClass::Snare) == 1
                            && countAt (3.0, bs::DrumClass::Snare) == 1 && countAt (0.5, bs::DrumClass::ClosedHat) == 1,
                        "encuentra lo que toca el loop de prueba (y " + juce::String (extra) + " golpes de mas, que se quitan antes de editar)");
                log << "\nEdicion con el raton (vista de onda)\n";
                break;
            }

            case 1:
            {
                // Mover la caja (1.0) encima del kick (2.0): intercambio.
                const float y = c.getCentreY();
                drag ({ xFor (1.0, false) + 4.0f, y }, { xFor (2.0, false) + 4.0f, y });
                report (countAt (2.0, bs::DrumClass::Snare) == 1 && countAt (1.0, bs::DrumClass::Kick) == 1,
                        "arrastrar la caja sobre el kick los intercambia");

                // Alt: duplicar el hat (0.5) en 0.75
                drag ({ xFor (0.5, false) + 4.0f, y }, { xFor (0.75, false) + 4.0f, y }, juce::ModifierKeys::altModifier);
                report (countAt (0.5, bs::DrumClass::ClosedHat) == 1 && countAt (0.75, bs::DrumClass::ClosedHat) == 1,
                        "Alt + arrastrar duplica el hat");

                // Mayus: subir el volumen del kick del principio
                drag ({ xFor (0.0, false) + 6.0f, y }, { xFor (0.0, false) + 6.0f, y - 40.0f }, juce::ModifierKeys::shiftModifier);
                const auto* kick = hitAt (0.0, bs::DrumClass::Kick);
                report (kick != nullptr && std::abs (juce::Decibels::gainToDecibels (kick->gain) - 4.0f) < 0.3f,
                        "Mayus + arrastrar sube el volumen (+4 dB)");

                // Zona: arrastrar en la regla del compas 2
                drag ({ xFor (4.0, false) + 2.0f, c.getY() - 10.0f }, { xFor (8.0, false) - 1.0f, c.getY() - 10.0f });
                const auto& s = processor->getSession();
                report (std::abs (s.selectionStart - 4.0) < 1.0e-6 && std::abs (s.selectionEnd - 8.0) < 1.0e-6,
                        "arrastrar en la regla marca la zona (compas 2)");

                auto g = processor->getGroove();
                g.swing = 0.3f;
                processor->setGroove (g);
                break;
            }

            case 2:
                snapshot ("4-onda-editada.png");
                if (auto* b = findButton ("CARRILES"))
                    b->triggerClick();
                log << "\nEdicion con el raton (vista de carriles)\n";
                break;

            case 3:
            {
                report (lanes, "el boton CARRILES cambia de vista");

                // Arrastrar la caja de 3.0 a la fila del kick: pasa a sonar como kick.
                const float x = xFor (3.0, true) + 4.0f;
                drag ({ x, laneY (bs::DrumClass::Snare) }, { x, laneY (bs::DrumClass::Kick) });
                report (countAt (3.0, bs::DrumClass::Kick) == 1 && countAt (3.0, bs::DrumClass::Snare) == 0,
                        "arrastrar a la fila del kick cambia el sonido");

                // Recuadro sobre los hats del compas 2
                const float hy = laneY (bs::DrumClass::ClosedHat);
                drag ({ xFor (4.1, true), hy - 8.0f }, { xFor (7.9, true), hy + 8.0f });
                report (pv->getSelectedHits().size() == 3, "seleccion por recuadro: " + juce::String ((int) pv->getSelectedHits().size()) + " hats");

                // Mute y solo por carril
                click (*pv, laneButton (bs::DrumClass::Snare, false));
                report (processor->getMixState().isMuted (bs::DrumClass::Snare) && ! processor->getMixState().isAudible (bs::DrumClass::Snare),
                        "M silencia el carril de la caja");
                click (*pv, laneButton (bs::DrumClass::Kick, true));
                report (processor->getMixState().isSolo (bs::DrumClass::Kick) && ! processor->getMixState().isAudible (bs::DrumClass::ClosedHat)
                            && processor->getMixState().isAudible (bs::DrumClass::Kick),
                        "S deja sonar solo el kick");
                const auto soloStems = bs::Exporter::classesInPattern (processor->getSession(), processor->getMixState());
                report (soloStems.size() == 1 && soloStems[0] == bs::DrumClass::Kick, "con el solo, solo se exporta el kick");
                click (*pv, laneButton (bs::DrumClass::ClosedHat, true), juce::ModifierKeys::commandModifier);
                report (processor->getMixState().isAudible (bs::DrumClass::Kick) && processor->getMixState().isAudible (bs::DrumClass::ClosedHat)
                            && ! processor->getMixState().isAudible (bs::DrumClass::OpenHat),
                        "Ctrl / Cmd + clic en S anade el hat al solo");
                click (*pv, laneButton (bs::DrumClass::Kick, true));
                report (processor->getMixState().solo == (1u << (int) bs::DrumClass::Kick), "clic normal en S: solo exclusivo otra vez");
                break;
            }

            case 4:
            {
                snapshot ("5-carriles.png");
                click (*pv, laneButton (bs::DrumClass::Kick, true));    // quitar el solo
                click (*pv, laneButton (bs::DrumClass::Snare, false));  // quitar el mute
                report (processor->getMixState().solo == 0 && processor->getMixState().muted == 0, "otro clic en M / S los quita");

                const auto before = processor->getPattern().hits.size();
                pv->keyPressed (juce::KeyPress (juce::KeyPress::deleteKey));
                const auto afterDelete = processor->getPattern().hits.size();
                report (afterDelete == before - 3, "Supr borra los seleccionados");

                processor->undo();
                report (processor->getPattern().hits.size() == before, "deshacer los recupera");

                processor->redo();
                processor->undo();
                processor->resetToOriginal();
                report (countAt (1.0, bs::DrumClass::Snare) == 1 && countAt (0.75, bs::DrumClass::ClosedHat) == 0,
                        "ORIGINAL vuelve al patron grabado");
                processor->undo();
                report (countAt (2.0, bs::DrumClass::Snare) == 1, "y se puede deshacer");

                // El estado guardado incluye las ediciones
                juce::MemoryBlock state;
                processor->getStateInformation (state);
                BeatShufflerProcessor reloaded;
                reloaded.setStateInformation (state.getData(), (int) state.getSize());
                report (reloaded.getPattern().hits.size() == processor->getPattern().hits.size()
                            && reloaded.getViewMode() == BeatShufflerProcessor::ViewMode::Lanes
                            && std::abs (reloaded.getGroove().swing - 0.3f) < 1.0e-6,
                        "al reabrir el proyecto se recupera la edicion, la vista y el swing");

                // Quitar el plugin a mitad de un analisis HQ: se cancela, no se espera a que acabe
                {
                    auto closing = std::make_unique<BeatShufflerProcessor>();
                    closing->setStateInformation (state.getData(), (int) state.getSize());
                    closing->setSeparation (bs::SeparationMode::HQ);
                    juce::Thread::sleep (1500);
                    const bool wasRunning = closing->isAnalyzing();
                    const auto t0 = juce::Time::getMillisecondCounterHiRes();
                    closing.reset();
                    const auto seconds = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
                    report (wasRunning && seconds < 8.0, "quitar el plugin a mitad de un analisis HQ: se cierra en "
                                                             + juce::String (seconds, 1) + " s");
                }
                break;
            }

            case 5:
            {
                log << "\nDado\n";
                processor->setViewMode (BeatShufflerProcessor::ViewMode::Wave);
                processor->setSelection (0.0, 0.0);
                auto* d = find<bs::DiceButton>();

                const auto before = signature();
                click (*d, d->getLocalBounds().getCentre().toFloat());
                report (signature() != before && processor->canUndo(), "clic en el dado: patron nuevo (Variacion, sin genero)");
                processor->undo();
                report (signature() == before, "Ctrl+Z vuelve al patron anterior");

                click (*d, d->getLocalBounds().getCentre().toFloat(), juce::ModifierKeys::shiftModifier);
                report (processor->getNumCandidates() == 4 && processor->getActiveCandidate() == 0,
                        "Mayus + clic: 4 propuestas, suena la A");
                processor->auditionCandidate (1);
                break;
            }

            case 6:
            {
                snapshot ("6-propuestas.png");
                report (find<bs::CandidatesBar>()->isVisible(), "la barra de propuestas aparece");
                const auto chosen = signature();
                processor->acceptCandidate();
                report (processor->getNumCandidates() == 0 && signature() == chosen && processor->canUndo(),
                        "OK: se queda la propuesta B (y se puede deshacer)");

                // Fill de reggaeton al final del loop
                auto s = processor->getGeneratorSettings();
                s.mode = bs::GenMode::Fill;
                s.style = bs::StyleId::Reggaeton;
                s.fillLength = bs::FillLength::OneBar;
                s.intensity = 0.7f;
                processor->setGeneratorSettings (s);
                processor->rollDice();

                const double L = processor->getSession().recording.lengthInQuarters();
                int inFill = 0;
                for (const auto& h : processor->getPattern().hits)
                    inFill += h.ppq >= L - 4.0 ? 1 : 0;
                report (inFill >= 3, "Fill de 1 compas al final del loop: " + juce::String (inFill) + " golpes");

                // Lo mismo con 200 semillas: cuantos fills casi vacios (menos de 3 golpes) y cuales.
                {
                    int sparse = 0;
                    std::map<juce::String, int> names;
                    for (juce::uint32 seed = 1; seed <= 200; ++seed)
                    {
                        bs::GenerationReport rep;
                        const auto p = bs::PatternGenerator::generate (processor->getSession(), processor->getPattern(), s, 0, 0, seed, &rep);
                        int count = 0;
                        for (const auto& h : p.hits) count += h.ppq >= L - 4.0 ? 1 : 0;
                        if (count < 3)
                        {
                            ++sparse;
                            for (const auto& f : rep.fills) ++names[f.name];
                        }
                    }
                    juce::String which;
                    for (const auto& [name, count] : names) which << name << " x" << count << "; ";
                    report (sparse == 0, "200 fills de 1 compas: casi vacios (menos de 3 golpes) " + juce::String (sparse)
                                         + (which.isNotEmpty() ? " (" + which.trim() + ")" : juce::String()));
                }

                // Candado desde la leyenda (el primer sonido es el kick)
                auto* legend = find<bs::ClassLegend>();
                legend->mouseUp (mouseEvent (*legend, { 12.0f, legend->getHeight() * 0.5f }, {}, false));
                report (processor->getGeneratorSettings().isLocked (bs::DrumClass::Kick), "clic en la leyenda bloquea el kick");
                processor->setViewMode (BeatShufflerProcessor::ViewMode::Lanes);
                break;
            }

            case 7:
            {
                const auto kicks = kickPositions();
                auto s = processor->getGeneratorSettings();
                s.mode = bs::GenMode::Chaos;
                s.intensity = 1.0f;
                processor->setGeneratorSettings (s);
                processor->rollDice();
                report (kickPositions() == kicks, "Caos al 100%: el kick bloqueado no se mueve");
                break;
            }

            case 8:
            {
                snapshot ("7-caos-candado.png");
                log << "\nEvolucionar\n";
                auto s = processor->getGeneratorSettings();
                s.mode = bs::GenMode::Variation;
                s.style = bs::StyleId::House;
                s.intensity = 0.6f;
                s.lockedClasses = 0;
                s.evolveBars = 2;
                s.evolve = true;
                processor->setGeneratorSettings (s);
                evolveStartSignature = signature();
                break;
            }

            case 9:
            {
                // Esperar a que suenen dos variaciones (el audio simulado sigue avanzando).
                if (processor->getEvolveGeneration() < 2 && ++waitSteps < 40)
                {
                    --step;
                    break;
                }

                report (processor->getEvolveGeneration() >= 2,
                        "cambia solo cada 2 compases (" + juce::String (processor->getEvolveGeneration()) + " variaciones)");
                snapshot ("8-evolucionar.png");

                const auto playing = signature();
                auto s = processor->getGeneratorSettings();
                s.evolve = false;
                processor->setGeneratorSettings (s);
                report (signature() == playing, "al pararlo te quedas con lo que suena");
                processor->undo();
                report (signature() == evolveStartSignature, "y Ctrl+Z vuelve a antes de evolucionar");
                break;
            }

            case 10:
            {
                log << "\nArrastrar al DAW\n";
                processor->setViewMode (BeatShufflerProcessor::ViewMode::Wave);

                int chips = 0, created = 0, stems = 0;
                for (auto* child : root()->getChildren())
                {
                    if (auto* chip = dynamic_cast<bs::DragChip*> (child))
                    {
                        ++chips;
                        report (chip->isEnabled(), "la ficha esta activa");
                        const auto files = chip->createFiles();   // lo mismo que pasa al empezar a arrastrar
                        for (const auto& f : files)
                            created += juce::File (f).existsAsFile() ? 1 : 0;
                        if (files.size() > 1)
                            stems = files.size();
                    }
                }

                report (chips == 4, "4 fichas para arrastrar: audio, MIDI, MIDI original y stems");
                report (created == 3 + stems && stems >= 4,
                        juce::String (created) + " archivos creados en Documentos/BeatShuffler/Exports (" + juce::String (stems) + " stems)");
                break;
            }

            case 11:
                snapshot ("9-exportar.png");
                log << "\nFase 5: dado 3D, zoom, temas, escala, guia\n";

                // Dado: lanzar la animacion y fotografiar fotogramas mientras rueda.
                find<bs::DiceButton>()->animateRoll();
                diceFrames.clear();
                break;

            case 12:
            {
                // (los fotogramas se toman en tick(); aqui se comprueba el resultado)
                if (find<bs::DiceButton>()->isRolling())
                {
                    --step;   // esperar a que termine de rodar
                    break;
                }

                report (diceFrames.size() >= 6, "el dado 3D rueda y se anima (" + juce::String ((int) diceFrames.size()) + " fotogramas)");
                report (! find<bs::DiceButton>()->isRolling(), "y se detiene en una cara");
                diceSheet();

                // Zoom con Ctrl + rueda sobre la vista del patron
                auto* zoomView = findPatternView();
                processor->setViewMode (BeatShufflerProcessor::ViewMode::Lanes);
                zoomView->sessionChanged();
                const auto at = contentArea (true).getCentre();
                juce::MouseWheelDetails wheel { 0.0f, 0.5f, false, false, false };
                zoomView->mouseWheelMove (mouseEvent (*zoomView, at, juce::ModifierKeys::commandModifier, false), wheel);
                report (zoomView->isZoomed(), "Ctrl + rueda acerca la vista");
                break;
            }

            case 13:
                snapshot ("10-zoom.png");
                findPatternView()->keyPressed (juce::KeyPress ('0', juce::ModifierKeys::commandModifier, 0));
                report (! findPatternView()->isZoomed(), "Ctrl+0 quita el zoom");
                break;

            case 14:
                root()->setDayMode (true);
                report (bs::Palette::isDayMode() && bs::UserSettings::get().isDayMode(), "modo dia: se pone y se guarda");
                contrastCheck ("dia");
                break;

            case 15:
                snapshot ("11-dia-carriles.png");
                findButton ("ONDA")->onClick();
                break;

            case 16:
                snapshot ("11-dia-onda.png");
                helpSheet ("11-dia-ayuda.png");
                for (const auto section : { BeatShufflerMainView::Section::Dice, BeatShufflerMainView::Section::Pattern })
                {
                    root()->startSectionGuide (section);
                    root()->getGuide().showStep (section == BeatShufflerMainView::Section::Dice ? 0 : 5);
                    snapshot ("11-dia-guia-" + BeatShufflerMainView::sectionName (section).retainCharacters ("abcdefghijklmnopqrstuvwxyzD") + ".png");
                }
                root()->getGuide().stop();
                findButton ("CARRILES")->onClick();
                root()->setDayMode (false);
                break;

            case 17:
                report (! bs::Palette::isDayMode() && ! bs::UserSettings::get().isDayMode(), "modo noche otra vez");
                contrastCheck ("noche");
                break;

            case 18:
            {
                helpSheet ("15-ayuda.png");
                // Textos de ayuda: todos los controles visibles tienen uno, corto y sin jerga.
                int controls = 0, missing = 0, longOnes = 0, jargon = 0;
                juce::String missingNames;
                std::function<void (juce::Component&)> walk = [&] (juce::Component& c)
                {
                    for (auto* child : c.getChildren())
                    {
                        if (! child->isVisible())
                            continue;
                        auto* button = dynamic_cast<juce::Button*> (child);
                        const bool control = button != nullptr || dynamic_cast<juce::Slider*> (child) != nullptr
                                          || dynamic_cast<juce::ComboBox*> (child) != nullptr;
                        if (auto* t = dynamic_cast<juce::TooltipClient*> (child); control && t != nullptr)
                        {
                            ++controls;
                            const auto tip = t->getTooltip();
                            if (tip.isEmpty())
                            {
                                ++missing;
                                missingNames << (button != nullptr ? button->getButtonText() : child->getName()) << " ";
                            }
                            longOnes += tip.length() > 260 ? 1 : 0;
                            for (auto w : { "NMF", "Wiener", "LarsNet", "plantilla", "la IA" })
                                jargon += tip.contains (w) ? 1 : 0;
                        }
                        walk (*child);
                    }
                };
                walk (*editor);
                report (controls > 20 && missing == 0 && longOnes == 0 && jargon == 0,
                        "textos de ayuda: " + juce::String (controls) + " controles, sin texto " + juce::String (missing)
                        + (missingNames.isNotEmpty() ? " (" + missingNames.trim() + ")" : juce::String())
                        + ", de mas de 260 letras " + juce::String (longOnes) + ", con jerga tecnica " + juce::String (jargon));
                break;
            }

            case 19:
                // Nada se pisa ni se corta, de la ventana mas pequena a la mas grande
                for (const int percent : { 60, 69, 75, 100, 150 })
                    layoutCheck (percent);
                fakeLive = std::make_unique<FakeLive> (processor->link());      // y con los tres botones de Live, hasta el final
                for (const int percent : { 60, 69, 75, 100, 150 })
                    layoutCheck (percent);
                fakeLive->hello();
                pump (150);
                snapshot ("17-live.png");

               #if JUCE_WINDOWS
                // Y con la letra de Mac: Lucida Sans Unicode es el dibujo de Lucida Grande, y Verdana negrita es aun
                // mas ancha (el 23-12-2026, al 60 % y solo en Mac, el "?" de LLEVAR AL DAW caia encima del primer boton)
                {
                    const auto usual = bs::fontFamily();
                    for (const char* family : { "Lucida Sans Unicode", "Verdana" })
                    {
                        bs::fontFamily() = family;
                        for (const int percent : { 60, 69, 75, 100, 150 })
                        {
                            layoutCheck (percent);
                            if (percent == 60 || percent == 100)
                                snapshot ("16-letra-" + juce::String (family).upToFirstOccurrenceOf (" ", false, false) + "-" + juce::String (percent) + ".png");
                        }
                    }
                    bs::fontFamily() = usual;
                }
               #endif
                break;

            case 20:
                editor->setSize (795, 565);
                report (std::abs (editor->getWidth() - 795) <= 1, "tamano de ventana al 70 %");
                break;

            case 21:
                snapshot ("12-escala-70.png");
                root()->startTour (false);
                root()->getGuide().showStep (7);
                snapshot ("13-tour-70.png");
                guideCheck (795);
                editor->setSize (690, 490);
                guideCheck (690);
                editor->setSize (1150, 816);
                break;

            case 22:
                guideCheck (1150);
                guideSheets();
                break;

            case 23:
                guideKeys();
                if (onlyLook)
                    finish();
                break;

            case 24:
                dropping();
                break;

            case 25:
                modeMemory();
                break;

            case 26:
                addedToms();
                break;

            default:
                finish();
                break;
        }
    }

    void writeSummary()
    {
        report (KilledThreads::watching() && KilledThreads::count() == 0, "ningun hilo muere a la fuerza (dejaria colgado el DAW)");
        log << "\n" << (failures == 0 ? "TODO CORRECTO" : juce::String (failures) + " FALLO(S)") << "\n";
        outDir.getChildFile ("resumen.txt").replaceWithText (log);
    }

    void finish()
    {
        writeSummary();
        quit();
    }

    //==============================================================================
    // La ayuda y el aspecto

    static void pump (int milliseconds = 60)    { juce::MessageManager::getInstance()->runDispatchLoopUntil (milliseconds); }

    bs::Guide& guide() const                    { return root()->getGuide(); }

    juce::TextButton* guideButton (const juce::String& text) const
    {
        for (auto* c : guide().getChildren())
            if (auto* b = dynamic_cast<juce::TextButton*> (c); b != nullptr && b->getButtonText() == text)
                return b;
        return nullptr;
    }

    /** El tour se abre solo en cada instancia nueva, una vez, hasta que se marca que no. */
    void welcomeTour()
    {
        log << "Tour de bienvenida\n";
        pump();
        report (guide().isRunning() && guide().tourName() == "Tour de BeatShuffler" && guide().dontShowButton().isVisible(),
                "en una instancia nueva se abre solo");
        snapshot ("1-tour.png");
        guideButton ("Cerrar")->onClick();
        report (! guide().isRunning() && ! bs::UserSettings::get().isTourDisabled(), "Cerrar lo cierra sin desactivarlo");

        const auto opens = [] (BeatShufflerProcessor& p)
        {
            std::unique_ptr<juce::AudioProcessorEditor> window (p.createEditor());
            pump();
            auto& view = dynamic_cast<BeatShufflerEditor&> (*window).getMainView();
            const bool running = view.getGuide().isRunning();
            if (running)
            {
                view.getGuide().dontShowButton().setToggleState (true, juce::dontSendNotification);
                view.getGuide().stop();
            }
            return running;
        };
        report (! opens (*processor), "al volver a abrir la ventana ya no sale");

        juce::MemoryBlock saved;
        processor->getStateInformation (saved);
        {
            BeatShufflerProcessor reopened;
            reopened.setStateInformation (saved.getData(), (int) saved.getSize());
            report (! opens (reopened), "ni al abrir el proyecto guardado");
        }
        {
            BeatShufflerProcessor second;
            report (opens (second), "en otra instancia si; se marca no volver a mostrarlo");
        }
        BeatShufflerProcessor third;
        report (bs::UserSettings::get().isTourDisabled() && ! opens (third), "desde entonces, en ninguna");
        log << "\n";
    }

    using GuideStart = std::pair<juce::String, std::function<void()>>;
    std::vector<GuideStart> allGuides() const
    {
        std::vector<GuideStart> all { { "tour", [this] { root()->startTour (true); } }, { "rapida", [this] { root()->startQuickGuide(); } } };
        for (int i = 0; i < BeatShufflerMainView::numSections; ++i)
            all.push_back ({ BeatShufflerMainView::sectionName ((BeatShufflerMainView::Section) i),
                             [this, i] { root()->startSectionGuide ((BeatShufflerMainView::Section) i); } });
        return all;
    }

    /** Todos los pasos de todas las guias: la burbuja cabe entera y no tapa lo que explica. */
    void guideCheck (int width)
    {
        juce::String problems;
        int steps = 0;
        const auto window = root()->getLocalBounds().toFloat();

        for (const auto& [name, start] : allGuides())
        {
            if (fakeLive != nullptr)
                fakeLive->hello();
            start();
            for (int i = 0; i < guide().stepCount(); ++i)
            {
                guide().showStep (i);
                ++steps;
                const auto bubble = guide().bubbleArea(), spot = guide().spotArea();
                const auto& step = guide().stepAt (i);
                const auto where = " [" + name + " " + juce::String (i + 1) + "]";
                if (! window.contains (bubble))                                  problems << "se sale" << where;
                if (step.target && spot.isEmpty())                               problems << "sin objetivo" << where;
                // Solo algo tan grande como el patron puede quedar en parte debajo de la burbuja
                if (bubble.intersects (spot) && spot.getHeight() < window.getHeight() * 0.4f)   problems << "tapa" << where;
                if (step.title.isEmpty() || step.text.length() < 30)             problems << "vacio" << where;
                for (const auto& b : { "Cerrar", "Anterior" })
                    if (! bubble.contains (guideButton (b)->getBounds().toFloat()))   problems << "botones" << where;
            }
            guide().stop();
        }
        report (problems.isEmpty() && steps > 45, "guias a " + juce::String (width) + " px: " + juce::String (steps) + " pasos" + (problems.isEmpty() ? juce::String() : ": " + problems));
    }

    /** Una hoja con todos los pasos de cada guia, para leerlos. */
    void guideSheets()
    {
        for (const auto& [name, start] : allGuides())
        {
            start();
            const int n = guide().stepCount(), columns = 4, rows = (n + columns - 1) / columns;
            const int w = 690, h = 490;
            juce::Image sheet (juce::Image::RGB, w * columns, h * rows, true);
            {
                juce::Graphics g (sheet);
                for (int i = 0; i < n; ++i)
                {
                    guide().showStep (i);
                    g.drawImageWithin (editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f), (i % columns) * w, (i / columns) * h, w - 6, h - 6,
                                       juce::RectanglePlacement::stretchToFit);
                }
            }
            guide().stop();
            save (sheet, "13-guia-" + name.retainCharacters ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") + ".png");
        }
    }

    void guideKeys()
    {
        root()->startQuickGuide();
        const int n = guide().stepCount();
        guide().keyPressed (juce::KeyPress (juce::KeyPress::rightKey));
        const bool forward = guide().currentStep() == 1;
        guide().keyPressed (juce::KeyPress (juce::KeyPress::leftKey));
        const bool backward = guide().currentStep() == 0;

        // Lo iluminado sigue funcionando; lo oscurecido no
        guide().showStep (1);
        const auto lit = guide().spotArea().getCentre().toInt();
        const bool usable = ! guide().hitTest (lit.x, lit.y) && guide().hitTest (5, 5);

        for (int i = guide().currentStep(); i < n && guide().isRunning(); ++i)
            (i + 1 < n ? guideButton ("Siguiente") : guideButton ("Terminar"))->onClick();
        const bool finishedAtEnd = ! guide().isRunning();

        root()->startSectionGuide (BeatShufflerMainView::Section::Dice);
        guide().keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
        report (forward && backward && usable && finishedAtEnd && ! guide().isRunning(),
                "las guias se recorren con flechas y botones, dejan usar lo iluminado y Esc las cierra");
    }

    /** Lo que se lee, con contraste suficiente sobre su fondo (WCAG: 4,5 en textos y 3 en dibujos). */
    void contrastCheck (const juce::String& mode)
    {
        namespace P = bs::Palette;
        const auto luminance = [] (juce::Colour c)
        {
            const auto f = [] (float v) { return v <= 0.03928f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); };
            return 0.2126f * f (c.getFloatRed()) + 0.7152f * f (c.getFloatGreen()) + 0.0722f * f (c.getFloatBlue());
        };
        const auto ratio = [&] (juce::Colour a, juce::Colour b)
        {
            const float x = luminance (a), y = luminance (b);
            return (juce::jmax (x, y) + 0.05f) / (juce::jmin (x, y) + 0.05f);
        };

        float text = 99.0f, drawing = 99.0f, onChip = 99.0f;
        juce::String worst;
        for (const auto background : { P::bg, P::panel, P::panelTop, P::well })
            for (const auto colour : { P::text, P::dim })
                text = juce::jmin (text, ratio (colour, background));
        for (int c = 0; c < bs::numDrumClasses; ++c)
        {
            const auto colour = bs::classColour ((bs::DrumClass) c);
            if (const float r = ratio (colour, P::well); r < drawing) { drawing = r; worst = bs::getClassName ((bs::DrumClass) c); }
            onChip = juce::jmin (onChip, ratio (bs::textOn (colour), colour));
        }
        report (text >= 4.5f && drawing >= 2.95f && onChip >= 4.5f,
                "contraste de " + mode + ": textos " + juce::String (text, 1) + ", instrumentos " + juce::String (drawing, 1) + " (" + worst + "), nombre del golpe " + juce::String (onChip, 1));
    }

    /** A este tamano nada se pisa, nada se sale y todos los textos caben. */
    void layoutCheck (int percent)
    {
        editor->setSize (juce::roundToInt (11.5 * percent), juce::roundToInt (8.16 * percent));
        if (fakeLive != nullptr)
            fakeLive->hello();
        pump (fakeLive != nullptr ? 150 : 40);
        auto& lnf = dynamic_cast<bs::BeatShufflerLookAndFeel&> (root()->getLookAndFeel());
        const auto window = root()->getLocalBounds();
        juce::String problems;
        std::vector<std::pair<juce::Component*, juce::String>> shown;

        const auto widthOf = [] (const juce::Font& f, const juce::String& t) { return juce::GlyphArrangement::getStringWidth (f, t); };

        for (auto* c : root()->getChildren())
        {
            if (! c->isVisible() || dynamic_cast<bs::Guide*> (c) != nullptr || dynamic_cast<juce::TooltipWindow*> (c) != nullptr || dynamic_cast<bs::CandidatesBar*> (c) != nullptr)
                continue;

            juce::String name = c->getName(), text;
            float needed = 0.0f, room = 1.0f;
            if (auto* b = dynamic_cast<juce::TextButton*> (c))
            {
                name = text = b->getButtonText();
                needed = widthOf (lnf.getTextButtonFont (*b, b->getHeight()), text) * 0.75f;
                room = (float) b->getWidth() - 8.0f;
            }
            else if (auto* l = dynamic_cast<juce::Label*> (c))
            {
                name = text = l->getText();
                const auto font = lnf.getLabelFont (*l);
                const bool twoLines = (float) l->getHeight() > font.getHeight() * 1.9f;
                needed = widthOf (font, text) * (twoLines ? 0.55f : 0.7f);
                room = (float) l->getWidth();
                if (font.getHeight() > (float) l->getHeight() + 1.5f)
                    problems << " alto de '" << text << "'";
            }
            else if (auto* box = dynamic_cast<juce::ComboBox*> (c))
            {
                name = "lista " + box->getText();
                const auto font = bs::uiFont (13.0f);
                for (int i = 0; i < box->getNumItems(); ++i)
                    if (const float w = widthOf (font, box->getItemText (i)) * 0.75f; w > needed && box->isItemEnabled (box->getItemId (i)))
                    {
                        needed = w;
                        text = box->getItemText (i);
                    }
                room = (float) box->getWidth() - 27.0f;
            }
            if (needed > room)
                problems << " no cabe '" << text << "' (" << juce::roundToInt (needed) << " en " << juce::roundToInt (room) << ")";
            if (! window.contains (c->getBounds()))
                problems << " se sale '" << name << "'";
            shown.push_back ({ c, name });
        }

        for (size_t a = 0; a < shown.size(); ++a)
            for (size_t b = a + 1; b < shown.size(); ++b)
                if (const auto both = shown[a].first->getBounds().getIntersection (shown[b].first->getBounds()); both.getWidth() > 1 && both.getHeight() > 1)
                    problems << " se pisan '" << shown[a].second << "' y '" << shown[b].second << "' en " << both.toString();

        report (problems.isEmpty(), "ventana al " + juce::String (percent) + " %, letra " + bs::fontFamily() + ": " + juce::String ((int) shown.size()) + " controles en su sitio" + (problems.isEmpty() ? juce::String() : ":" + problems));
    }

    bool waitFor (const std::function<bool()>& done, double seconds)
    {
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        while (! done())
        {
            if (juce::Time::getMillisecondCounterHiRes() - t0 > seconds * 1000.0)
                return false;
            juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
        }
        return true;
    }

    /** Quitar el plugin en cualquier momento, con su ventana abierta: a medio cargar, a medio analizar en
        FAST y en HQ, y nada mas acabar. Conviene pasarla tambien con pocos nucleos (start /affinity 1):
        con el ordenador ahogado es cuando un cierre mal hecho deja colgado el DAW. */
    void closing()
    {
        const auto file = outDir.getChildFile ("Cerrar_" + juce::String (bpm, 0) + ".wav");
        {
            const auto samples = makeSong (4);
            const int length = (int) std::llround (4 * 4 * spq);
            juce::AudioBuffer<float> audio (2, length);
            for (int ch = 0; ch < 2; ++ch)
                audio.copyFrom (ch, 0, samples.data(), length);
            file.deleteFile();
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
            if (auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24)))
                writer->writeFromAudioSampleBuffer (audio, 0, length);
        }

        double worst = 0.0;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        int rounds = 0;
        for (; rounds < 60 && juce::Time::getMillisecondCounterHiRes() - t0 < 90000.0; ++rounds)
        {
            auto plugin = std::make_unique<BeatShufflerProcessor>();
            plugin->setPlayConfigDetails (2, 2, sr, blockSize);
            plugin->prepareToPlay (sr, blockSize);
            std::unique_ptr<juce::AudioProcessorEditor> window (plugin->createEditor());
            window->addToDesktop (0);
            window->setVisible (true);

            plugin->setSeparation (rounds % 3 == 2 ? bs::SeparationMode::HQ : bs::SeparationMode::Fast);
            plugin->loadAudioFile (file);
            waitFor ([] { return false; }, 0.05 * (rounds % 8));      // cada vez en un punto distinto
            if (rounds % 6 == 5)
                waitFor ([&] { return ! plugin->isAnalyzing(); }, 20.0);

            const auto closeStart = juce::Time::getMillisecondCounterHiRes();
            window = nullptr;
            plugin = nullptr;
            worst = juce::jmax (worst, juce::Time::getMillisecondCounterHiRes() - closeStart);
        }

        // Quitarlo cuando el hilo del analisis aun esta arrancando, y arranca despacio. Con un juce::ThreadPool
        // ese hilo moria a la fuerza con el cerrojo de carga de Windows cogido y el programa se colgaba.
        {
            const int killedBefore = KilledThreads::count();
            const SlowThreadStart slow (900);
            auto plugin = std::make_unique<BeatShufflerProcessor>();
            plugin->loadAudioFile (file);
            plugin = nullptr;
            report (KilledThreads::watching() && KilledThreads::count() == killedBefore, "quitar el plugin mientras su hilo arranca despacio");
        }

        file.deleteFile();
        std::cout << "  " << rounds << " cierres, el mas lento " << juce::String ((int) worst) << " ms" << std::endl;
        report (rounds >= 3 && worst < 3000.0, "quitar el plugin " + juce::String (rounds) + " veces en cualquier momento; la mas lenta, " + juce::String ((int) worst) + " ms");
    }

    /** Fills con toms en una grabacion de kick, caja y hat. */
    void addedToms()
    {
        const auto dir = outDir.getChildFile ("toms");
        dir.deleteRecursively();
        dir.createDirectory();

        // 4 compases de kick, caja y hat
        const int length = (int) std::llround (16 * spq);
        juce::AudioBuffer<float> audio (2, length);
        audio.clear();
        std::mt19937 rng (3);
        std::uniform_real_distribution<float> noise (-1.0f, 1.0f);
        const auto hit = [&] (double q, double hz, float noisy, double decay, float level)
        {
            for (int i = 0; i < (int) (0.25 * sr) && (int) (q * spq) + i < length; ++i)
            {
                const double t = i / sr;
                const float v = level * (float) std::exp (-t * decay) * ((1.0f - noisy) * (float) std::sin (juce::MathConstants<double>::twoPi * hz * t) + noisy * noise (rng));
                for (int ch = 0; ch < 2; ++ch)
                    audio.addSample (ch, (int) (q * spq) + i, v);
            }
        };
        for (int q = 0; q < 16; ++q)
        {
            if (q % 2 == 0) hit (q, 55.0, 0.0f, 12.0, 0.9f);
            else            hit (q, 190.0, 0.6f, 22.0, 0.7f);
            hit (q + 0.5, 0.0, 1.0f, 70.0, 0.25f);
        }
        const auto file = dir.getChildFile ("Kit_" + juce::String (bpm, 0) + ".wav");
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
            const auto options = juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24);
            if (auto writer = wav.createWriterFor (stream, options))
                writer->writeFromAudioSampleBuffer (audio, 0, length);
        }

        FakePlayHead head;
        auto plugin = std::make_unique<BeatShufflerProcessor>();
        plugin->setPlayHead (&head);
        plugin->setPlayConfigDetails (2, 2, sr, blockSize);
        plugin->prepareToPlay (sr, blockSize);
        plugin->loadAudioFile (file);
        waitFor ([&] { return plugin->isAnalyzing(); }, 2.0);
        waitFor ([&] { return ! plugin->isAnalyzing(); }, 60.0);

        const auto& session = plugin->getSession();
        const auto tomsPlaying = [&]
        {
            int n = 0;
            for (const auto& h : plugin->getPattern().hits)
            {
                const auto& sl = session.slices[(size_t) h.sliceIndex];
                n += sl.generated && sl.cls == bs::DrumClass::Tom ? 1 : 0;
            }
            return n;
        };
        int added = 0;
        for (const auto& s : session.slices)
            added += s.generated && s.cls == bs::DrumClass::Tom && s.variantOf < 0 ? 1 : 0;
        report (! plugin->hasRecordedToms() && added == 3 && tomsPlaying() == 0, "sin toms grabados hay tres toms anadidos, y no suenan en el patron original");

        auto settings = plugin->getGeneratorSettings();
        settings.style = bs::findStyle ("rock");
        settings.mode = bs::GenMode::Variation;
        plugin->setGeneratorSettings (settings);
        bool onlyInFills = true;
        for (juce::uint32 seed = 1; seed <= 24; ++seed)
        {
            bs::GenerationReport generated;
            const auto rolled = bs::PatternGenerator::generate (session, plugin->getPattern(), settings, 0.0, 0.0, seed, &generated);
            for (const auto& h : rolled.hits)
                if (session.slices[(size_t) h.sliceIndex].generated)
                    onlyInFills = onlyInFills && std::any_of (generated.fills.begin(), generated.fills.end(),
                                                              [&] (const auto& f) { return h.ppq > f.range.getStart() - 0.03 && h.ppq < f.range.getEnd() + 0.03; });
        }
        report (onlyInFills, "en las variaciones solo suenan dentro de sus fills");

        plugin->resetToOriginal();
        settings.mode = bs::GenMode::Fill;
        settings.fillLength = bs::FillLength::OneBar;
        plugin->setGeneratorSettings (settings);
        int best = 0;
        for (int i = 0; i < 30 && best == 0; ++i)
        {
            plugin->rollDice();
            best = tomsPlaying();
        }
        report (best > 0, "los fills de rock los usan: " + juce::String (best) + " golpes de tom");

        // Percusion anadida: solo en los generos que la llevan, en groove y fills, y se puede apagar
        const auto addedPercussion = [&] (const bs::Pattern& pattern)
        {
            int n = 0;
            for (const auto& h : pattern.hits)
            {
                const auto& sl = session.slices[(size_t) h.sliceIndex];
                n += sl.generated && sl.cls != bs::DrumClass::Tom ? 1 : 0;
            }
            return n;
        };
        const auto rolledPercussion = [&] (const char* style, bs::GenMode mode, bool enabled)
        {
            auto rolled = plugin->getGeneratorSettings();
            rolled.style = bs::findStyle (style);
            rolled.mode = mode;
            rolled.addedPercussion = enabled;
            int n = 0;
            for (juce::uint32 seed = 1; seed <= 20; ++seed)
                n += addedPercussion (bs::PatternGenerator::generate (session, plugin->getPattern(), rolled, 0.0, 0.0, seed));
            return n;
        };
        plugin->resetToOriginal();
        report (addedPercussion (plugin->getPattern()) == 0, "el patron original no lleva percusion anadida");
        for (const char* style : { "rock", "pop", "funk", "house", "techno", "hiphop", "trap", "none" })
            report (rolledPercussion (style, bs::GenMode::Variation, true) + rolledPercussion (style, bs::GenMode::Fill, true) == 0,
                    juce::String (style) + ": sin percusion anadida");
        for (const char* style : { "salsa", "cumbia", "samba", "merengue", "bachata" })
            report (rolledPercussion (style, bs::GenMode::Variation, true) > 0 && rolledPercussion (style, bs::GenMode::Fill, true) > 0,
                    juce::String (style) + ": percusion en el groove y en los fills");
        report (rolledPercussion ("salsa", bs::GenMode::Variation, false) == 0, "apagada, la salsa no la usa");
        report (rolledPercussion ("salsa", bs::GenMode::Chaos, true) == 0, "CAOS no la usa");

        auto salsa = plugin->getGeneratorSettings();
        salsa.style = bs::findStyle ("salsa");
        salsa.mode = bs::GenMode::Variation;
        plugin->setGeneratorSettings (salsa);
        plugin->rollDice();
        const int beforeOff = addedPercussion (plugin->getPattern());
        plugin->setPercSource (bs::PercSource::Off);
        report (beforeOff > 0 && addedPercussion (plugin->getPattern()) == 0, "al apagarla deja de sonar lo que ya tocaba");
        plugin->setPercSource (bs::PercSource::Made);
        settings.mode = bs::GenMode::Fill;
        plugin->setGeneratorSettings (settings);
        for (int i = 0; i < 30 && tomsPlaying() == 0; ++i)
            plugin->rollDice();
        best = tomsPlaying();
        for (const auto& sl : session.slices)
            if (sl.generated && sl.cls != bs::DrumClass::Tom)
            {
                const auto* audio = session.recording.layers.get();
                report (audio != nullptr && audio->getMagnitude ((int) sl.audioStart(), (int) sl.length) > 0.001f,
                        juce::String (bs::getClassName (sl.cls)) + " creada: tiene sonido");
            }

        // Lo inventado no puede sonar a metralleta: golpes distintos, con acentos y sin caer clavado en la rejilla
        const auto handPlayed = [&] (const char* style, bs::GenMode mode, bs::DrumClass cls, const juce::String& name)
        {
            auto rolled = plugin->getGeneratorSettings();
            rolled.style = bs::findStyle (style);
            rolled.mode = mode;
            std::vector<const bs::PatternHit*> hits;
            bs::Pattern pattern;
            for (juce::uint32 seed = 1; seed <= 40 && hits.size() < 12; ++seed)
            {
                pattern = bs::PatternGenerator::generate (session, plugin->getPattern(), rolled, 0.0, 0.0, seed);
                hits.clear();
                for (const auto& h : pattern.hits)
                    if (session.slices[(size_t) h.sliceIndex].generated && session.slices[(size_t) h.sliceIndex].cls == cls)
                        hits.push_back (&h);
            }
            std::sort (hits.begin(), hits.end(), [] (const auto* x, const auto* y) { return x->ppq < y->ppq; });
            if (hits.size() < 4)
            {
                report (false, name + ": pocos golpes para medir");
                return;
            }
            int repeats = 0;
            double sum = 0.0, squares = 0.0, off = 0.0;
            for (size_t i = 0; i < hits.size(); ++i)
            {
                repeats += i > 0 && hits[i]->sliceIndex == hits[i - 1]->sliceIndex ? 1 : 0;
                const double db = juce::Decibels::gainToDecibels (hits[i]->gain);
                sum += db;
                squares += db * db;
                const double grid = std::round (hits[i]->ppq * 4.0) / 4.0;
                off += std::abs (hits[i]->ppq - grid) * 60000.0 / session.recording.bpm;
            }
            const double n = (double) hits.size();
            const double spread = std::sqrt (juce::jmax (0.0, squares / n - (sum / n) * (sum / n)));
            const double repeatShare = 100.0 * repeats / juce::jmax (1.0, n - 1.0);
            report (repeatShare < 35.0 && spread > 1.0 && off / n > 0.5 && off / n < 15.0,
                    name + ": " + juce::String (repeatShare, 0) + " % de golpes repetidos, fuerza +-" + juce::String (spread, 1) + " dB, "
                        + juce::String (off / n, 1) + " ms fuera de la rejilla");
        };
        for (int kit : { (int) bs::PercSource::Made, (int) bs::PercSource::Acoustic })
        {
            plugin->setPercSource ((bs::PercSource) kit);
            const juce::String label (bs::getPercSourceName ((bs::PercSource) kit));
            handPlayed ("cumbia", bs::GenMode::Variation, bs::DrumClass::Shaker, label + ", cumbia, shaker");
            handPlayed ("salsa", bs::GenMode::Variation, bs::DrumClass::Conga, label + ", salsa, conga");
            handPlayed ("merengue", bs::GenMode::Variation, bs::DrumClass::Conga, label + ", merengue, conga");
        }
        plugin->setPercSource (bs::PercSource::Made);
        handPlayed ("rock", bs::GenMode::Fill, bs::DrumClass::Tom, "rock, toms creados");

        {
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            plugin->setPercSource (bs::PercSource::Acoustic);
            const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
            report (ms < 2000.0, "cambiar de kit tarda " + juce::String (ms, 0) + " ms; capas "
                                     + juce::String ((double) session.recording.layers->getNumSamples() / session.recording.sampleRate, 1) + " s");
            plugin->setPercSource (bs::PercSource::Made);
        }

        const auto layersBefore = session.recording.layers;
        const auto hitsBefore = plugin->getPattern().hits.size();
        for (int t = 1; t < (int) bs::TomSource::Count; ++t)
            plugin->setTomSource ((bs::TomSource) t);
        report (session.recording.layers != layersBefore && plugin->getPattern().hits.size() == hitsBefore && tomsPlaying() == best,
                "cambiar de toms cambia su sonido sin mover el patron");

        float loudest = 0.0f;
        head.samplePos = (juce::int64) (12.0 * spq);
        for (int i = 0; i < 300; ++i)
        {
            juce::AudioBuffer<float> buffer (2, blockSize);
            buffer.clear();
            juce::MidiBuffer midi;
            plugin->processBlock (buffer, midi);
            head.samplePos += blockSize;
            loudest = juce::jmax (loudest, buffer.getMagnitude (0, blockSize));
        }
        report (loudest > 0.05f && loudest < 2.0f, "el fill con toms sampleados suena: pico " + juce::String (loudest, 2));

        // Tres modos de toms por tres fuentes: todos tienen su audio
        for (int t = 0; t < (int) bs::TomSource::Count; ++t)
        {
            plugin->setTomSource ((bs::TomSource) t);
            bool sounds = true;
            for (const auto& s : session.slices)
                if (s.generated)
                {
                    const auto* src = session.recording.audioFor (s);
                    sounds = sounds && src != nullptr && s.audioStart() + s.length <= src->getNumSamples()
                          && src->getMagnitude ((int) s.audioStart(), (int) s.length) > 0.01f;
                }
            report (sounds, "toms " + bs::getTomSourceName ((bs::TomSource) t) + ": tienen sonido");
        }

        // Se guardan con el proyecto
        juce::MemoryBlock state;
        plugin->getStateInformation (state);
        BeatShufflerProcessor reloaded;
        reloaded.setStateInformation (state.getData(), (int) state.getSize());
        int saved = 0;
        for (const auto& h : reloaded.getPattern().hits)
        {
            const auto& sl = reloaded.getSession().slices[(size_t) h.sliceIndex];
            saved += sl.generated && sl.cls == bs::DrumClass::Tom ? 1 : 0;
        }
        report (saved == best && reloaded.getTomSource() == plugin->getTomSource(), "los toms y su eleccion se guardan con el proyecto");

        plugin = nullptr;
        dir.deleteRecursively();
    }

    /** Volver a un modo de separacion ya generado no genera nada. */
    void modeMemory()
    {
        const auto dir = outDir.getChildFile ("modos");
        dir.deleteRecursively();
        dir.createDirectory();

        const auto write = [&] (const juce::String& name, int bars)
        {
            const auto samples = makeSong (bars);
            const int length = (int) std::llround (bars * 4 * spq);
            juce::AudioBuffer<float> audio (2, length);
            for (int ch = 0; ch < 2; ++ch)
                audio.copyFrom (ch, 0, samples.data(), length);

            const auto file = dir.getChildFile (name);
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
            const auto options = juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24);
            if (auto writer = wav.createWriterFor (stream, options))
                writer->writeFromAudioSampleBuffer (audio, 0, length);
            return file;
        };

        FakePlayHead head;
        auto plugin = std::make_unique<BeatShufflerProcessor>();
        plugin->setPlayHead (&head);
        plugin->setPlayConfigDetails (2, 2, sr, blockSize);
        plugin->prepareToPlay (sr, blockSize);

        const auto loudest = [&]
        {
            float peak = 0.0f;
            for (int i = 0; i < 400; ++i)
            {
                juce::AudioBuffer<float> buffer (2, blockSize);
                buffer.clear();
                juce::MidiBuffer midi;
                plugin->processBlock (buffer, midi);
                head.samplePos += blockSize;
                peak = juce::jmax (peak, buffer.getMagnitude (0, blockSize));
            }
            return peak;
        };
        const auto idle = [&] { return waitFor ([&] { return ! plugin->isAnalyzing(); }, 400.0); };
        const auto starts = [&]
        {
            std::vector<juce::int64> list;
            for (const auto& s : plugin->getSession().slices)
                list.push_back (s.audioStart());
            return list;
        };
        // Cambia de modo y dice si ha hecho falta generar, y cuanto ha tardado
        const auto change = [&] (bs::SeparationMode m, double& ms)
        {
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            plugin->setSeparation (m);
            ms = juce::Time::getMillisecondCounterHiRes() - t0;
            return plugin->isAnalyzing();
        };

        double ms = 0.0;
        plugin->loadAudioFile (write ("Modos_" + juce::String (bpm, 0) + ".wav", 8));
        idle();
        const auto fastStarts = starts();
        const auto fastLayers = plugin->getSession().recording.layers;
        const auto fastHits = plugin->getPattern().hits.size();

        report (change (bs::SeparationMode::HQ, ms), "la primera vez en HQ se genera");
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        idle();
        const auto hqSeconds = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        const auto hqStarts = starts();
        const auto hqLayers = plugin->getSession().recording.layers;
        const auto hqHits = plugin->getPattern().hits.size();
        report (hqLayers != fastLayers, "HQ deja su propio audio");

        const bool backToFast = change (bs::SeparationMode::Fast, ms);
        report (! backToFast && starts() == fastStarts && plugin->getSession().recording.layers == fastLayers
                    && plugin->getPattern().hits.size() == fastHits,
                "volver a FAST no genera nada: " + juce::String (ms, 1) + " ms");
        report (loudest() > 0.05f, "y suena");

        const bool backToHq = change (bs::SeparationMode::HQ, ms);
        report (! backToHq && starts() == hqStarts && plugin->getSession().recording.layers == hqLayers
                    && plugin->getPattern().hits.size() == hqHits,
                "volver a HQ no genera nada: " + juce::String (ms, 1) + " ms (generar tardo " + juce::String (hqSeconds, 1) + " s)");
        report (loudest() > 0.05f, "y suena");

        // Lo editado en un modo sigue ahi al volver
        auto edited = plugin->getPattern();
        edited.hits.pop_back();
        plugin->applyPatternEdit (edited, "prueba");
        plugin->setSliceClass (0, bs::DrumClass::Cowbell);
        change (bs::SeparationMode::Fast, ms);
        change (bs::SeparationMode::HQ, ms);
        report (plugin->getPattern().hits.size() == hqHits - 1 && plugin->getSession().slices[0].cls == bs::DrumClass::Cowbell,
                "las ediciones de un modo se conservan al volver a el");

        // Generando un modo nuevo, volver a uno hecho lo cancela y no pisa nada luego
        change (bs::SeparationMode::Off, ms);
        const bool cancelled = ! change (bs::SeparationMode::Fast, ms);
        waitFor ([] { return false; }, 3.0);
        report (cancelled && ! plugin->isAnalyzing() && starts() == fastStarts, "volver a un modo hecho mientras se genera otro");

        // La dado y las propuestas no se quedan a medias
        plugin->makeCandidates();
        const auto beforeCandidates = plugin->getNumCandidates();
        change (bs::SeparationMode::HQ, ms);
        report (beforeCandidates > 0 && plugin->getNumCandidates() == 0 && ! plugin->isAnalyzing(), "las propuestas del dado se cierran al cambiar de modo");
        change (bs::SeparationMode::Fast, ms);
        report (plugin->getPattern().hits.size() == fastHits, "y no se guardan como si fueran el patron");

        // Mover la sensibilidad en HQ no repite la separacion, y da lo mismo que hacerlo desde cero
        {
            const auto file = write ("Sensibilidad_" + juce::String (bpm, 0) + ".wav", 16);
            plugin->setSeparation (bs::SeparationMode::HQ);
            plugin->loadAudioFile (file);
            const auto a0 = juce::Time::getMillisecondCounterHiRes();
            waitFor ([&] { return plugin->isAnalyzing(); }, 2.0);
            idle();
            const auto first = (juce::Time::getMillisecondCounterHiRes() - a0) / 1000.0;

            const auto b0 = juce::Time::getMillisecondCounterHiRes();
            plugin->setSensitivity (0.7f);
            idle();
            const auto second = (juce::Time::getMillisecondCounterHiRes() - b0) / 1000.0;
            report (second < first * 0.5, "cambiar la sensibilidad en HQ: " + juce::String (first, 1) + " s la primera vez, " + juce::String (second, 1) + " s despues");

            BeatShufflerProcessor fresh;
            fresh.setPlayConfigDetails (2, 2, sr, blockSize);
            fresh.prepareToPlay (sr, blockSize);
            fresh.setSensitivity (0.7f);
            fresh.setSeparation (bs::SeparationMode::HQ);
            fresh.loadAudioFile (file);
            waitFor ([&] { return fresh.isAnalyzing(); }, 2.0);
            waitFor ([&] { return ! fresh.isAnalyzing(); }, 400.0);

            const auto& a = plugin->getSession();
            const auto& b = fresh.getSession();
            bool same = a.slices.size() == b.slices.size() && a.slices.size() > 20
                     && a.recording.layers != nullptr && b.recording.layers != nullptr
                     && a.recording.layers->getNumSamples() == b.recording.layers->getNumSamples();
            for (size_t i = 0; same && i < a.slices.size(); ++i)
                same = a.slices[i].start == b.slices[i].start && a.slices[i].cls == b.slices[i].cls && a.slices[i].layerStart == b.slices[i].layerStart;
            for (int ch = 0; same && ch < a.recording.layers->getNumChannels(); ++ch)
                same = std::memcmp (a.recording.layers->getReadPointer (ch), b.recording.layers->getReadPointer (ch),
                                    sizeof (float) * (size_t) a.recording.layers->getNumSamples()) == 0;
            report (same, "con la separacion guardada sale exactamente lo mismo que generando de nuevo: " + juce::String ((int) a.slices.size())
                        + " y " + juce::String ((int) b.slices.size()) + " golpes" + (fresh.isAnalyzing() ? ", pero la segunda no ha acabado a tiempo" : ""));

            // Arrastrar la perilla: muchos cambios seguidos
            for (float v = 0.3f; v < 0.65f; v += 0.05f)
            {
                plugin->setSensitivity (v);
                waitFor ([] { return false; }, 0.03);
            }
            plugin->setSensitivity (0.7f);
            idle();
            report (plugin->getSession().slices.size() == a.slices.size(), "arrastrar la perilla de sensibilidad termina en el mismo resultado");

            // Cancelada a mitad de separar, la siguiente vez separa entera
            plugin->loadAudioFile (file);
            waitFor ([&] { return plugin->getAnalysisStatus().contains ("Separando"); }, 10.0);
            plugin->setSensitivity (0.5f);
            idle();
            report (plugin->getAnalysisNote().isEmpty() && plugin->getPattern().hits.size() > 20, "cambiar la sensibilidad a mitad de separar");

            plugin->setSeparation (bs::SeparationMode::Fast);
            idle();
            plugin->loadAudioFile (write ("Modos2_" + juce::String (bpm, 0) + ".wav", 8));
            waitFor ([&] { return plugin->isAnalyzing(); }, 2.0);
            idle();
            change (bs::SeparationMode::HQ, ms);
            idle();
            change (bs::SeparationMode::Fast, ms);
        }

        // Con otra sensibilidad lo guardado ya no vale
        plugin->setSensitivity (0.7f);
        idle();
        report (change (bs::SeparationMode::HQ, ms), "con otra sensibilidad se vuelve a generar");
        idle();
        plugin->setSensitivity (0.5f);
        idle();

        // Reabrir el proyecto: el modo activo sigue, y lo demas se genera si hace falta
        {
            juce::MemoryBlock state;
            plugin->getStateInformation (state);
            BeatShufflerProcessor reloaded;
            reloaded.setStateInformation (state.getData(), (int) state.getSize());
            reloaded.setSeparation (bs::SeparationMode::Fast);
            report (reloaded.isAnalyzing(), "lo guardado en memoria no va al proyecto: al reabrir se genera");
            reloaded.setSeparation (bs::SeparationMode::HQ);
        }

        // Otro audio: no se mezcla con lo anterior
        plugin->setSeparation (bs::SeparationMode::Fast);
        idle();
        plugin->setSeparation (bs::SeparationMode::HQ);
        idle();
        plugin->loadAudioFile (write ("Otro_" + juce::String (bpm, 0) + ".wav", 2));
        idle();
        report (change (bs::SeparationMode::Fast, ms) && idle() && plugin->getSession().recording.bars == 2,
                "un audio nuevo no aprovecha lo del anterior");

        // Cambiar de modo mientras carga un archivo no lo pierde
        change (bs::SeparationMode::HQ, ms);
        idle();
        plugin->loadAudioFile (write ("Carga_" + juce::String (bpm, 0) + ".wav", 4));
        plugin->setSeparation (bs::SeparationMode::Fast);
        report (idle() && plugin->getSession().recording.bars == 4, "cambiar de modo mientras carga un archivo no lo pierde");

        // Cuanta memoria ocupa cada modo
        plugin->loadAudioFile (write ("Largo_" + juce::String (bpm, 0) + ".wav", 32));
        idle();
        const auto layers = plugin->getSession().recording.layers;
        const double mb = layers != nullptr ? (double) layers->getNumChannels() * layers->getNumSamples() * 4.0 / (1024.0 * 1024.0) : 0.0;
        report (mb < 1024.0, "memoria de un modo con " + juce::String (plugin->getSession().recording.audio->getNumSamples() / sr, 0) + " s de audio: " + juce::String (mb, 0) + " MB");

        plugin = nullptr;
        dir.deleteRecursively();
    }

    /** Soltar clips en la ventana: pasa por el mismo camino que un arrastre real del sistema. */
    std::unique_ptr<FakeLive> fakeLive;
    juce::DynamicObject::Ptr places;

    /** Los dos botones de Ableton Live, con un MASTER LINK simulado. */
    void withLive()
    {
        const auto file = outDir.getChildFile ("cancion.wav");
        file.deleteFile();
        {
            const auto samples = makeSong (8);
            const int length = (int) std::llround (8 * 4 * spq);
            juce::AudioBuffer<float> audio (2, length);
            for (int ch = 0; ch < 2; ++ch)
                audio.copyFrom (ch, 0, samples.data(), length);
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
            juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24))
                ->writeFromAudioSampleBuffer (audio, 0, length);
        }

        BeatShufflerProcessor plugin;
        plugin.setPlayConfigDetails (2, 2, sr, blockSize);
        plugin.prepareToPlay (sr, blockSize);
        std::unique_ptr<juce::AudioProcessorEditor> window (plugin.createEditor());
        auto& view = dynamic_cast<BeatShufflerEditor&> (*window).getMainView();
        auto* load = dynamic_cast<juce::Button*> (view.findChildWithID ("clip-de-live"));
        auto* send = dynamic_cast<juce::Button*> (view.findChildWithID ("midi-a-live"));

        pump (400);
        report (load != nullptr && send != nullptr && ! load->isVisible() && ! send->isVisible(), "sin MASTER LINK, los botones de Live no salen");
        const auto chip = view.findChildWithID ("audio")->getBounds();

        FakeLive live (plugin.link());
        const auto until = [&] (const std::function<bool()>& done, double seconds)
        {
            int n = 0;
            return waitFor ([&] { if (n++ % 40 == 0) live.hello(); live.serve(); return done(); }, seconds);
        };
        report (until ([&] { return load->isVisible() && send->isVisible(); }, 2.0) && ! load->isEnabled() && ! send->isEnabled(), "con el, salen, y apagados: no hay clip ni patron");
        report (load->getTooltip().contains ("Selecciona en Live"), "y dicen por que: " + load->getTooltip());

        live.select (2, "Notas", {}, false, 0.0, 4.0, 0.0);
        until ([] { return false; }, 0.3);
        report (! load->isEnabled() && load->getTooltip().contains ("es MIDI"), "un clip MIDI: " + load->getTooltip());

        // Del compas 3 al 4 de una cancion de 8
        const double bar = 4.0 * 60.0 / bpm;
        live.select (1, juce::String::fromUTF8 ("Batería ñ"), file, true, 2.0 * bar, 4.0 * bar, bpm);
        const bool ready = until ([&] { return load->isEnabled(); }, 1.0);      // aparte: los textos del aviso se calculan antes
        report (ready && load->getTooltip().contains (juce::String::fromUTF8 ("Batería ñ")), "un clip de audio: " + load->getTooltip());
        load->onClick();
        until ([&] { return plugin.isAnalyzing(); }, 2.0);
        const bool analysed = until ([&] { return ! plugin.isAnalyzing() && plugin.getSession().recording.isValid(); }, 60.0);
        const auto& rec = plugin.getSession().recording;
        report (analysed && rec.bars == 2 && std::abs (rec.bpm - bpm) < 0.01 && plugin.getTempoSource() == "del clip de Live" && ! plugin.getPattern().hits.empty(),
                "Clip de Live carga su trozo: " + juce::String (rec.bars) + " compases, " + juce::String (rec.bpm, 2) + " BPM, " + juce::String ((int) plugin.getPattern().hits.size()) + " golpes");

        const auto notesOf = [&] (const bs::Pattern& pattern)
        {
            auto session = plugin.getSession();
            session.pattern = pattern;
            const auto midi = bs::Exporter::buildMidi (session, plugin.getGroove(), false, plugin.getExportMix());
            int n = 0;
            for (const auto* e : *midi.getTrack (0))
                n += e->message.isNoteOn() ? 1 : 0;
            return n;
        };
        const auto notes = [&] { return notesOf (plugin.getPattern()); };
        report (until ([&] { return send->isEnabled(); }, 1.0), "con patron, MIDI a Live se enciende");
        send->onClick();
        report (! send->isEnabled(), "mientras espera a Live no se puede repetir");
        const bool arrived = until ([&] { return live.clips == 1 && send->isEnabled(); }, 3.0);
        report (arrived && live.notes == notes() && live.beats == 8.0 && live.clipName == "BeatShuffler",
                "MIDI a Live crea el clip: " + juce::String (live.notes) + " de " + juce::String (notes()) + " notas, " + juce::String (live.beats, 2) + " pulsos");

        // La cancion y la seccion, en el nombre
        FakePlayHead head;
        plugin.setPlayHead (&head);
        const auto section = [&]
        {
            juce::AudioBuffer<float> block (2, blockSize);
            juce::MidiBuffer none;
            block.clear();
            plugin.processBlock (block, none);
            return plugin.getSongSection();
        };
        live.song ("Verano");
        live.locators ({ { 0.0, "Intro" }, { 32.0, "Estribillo" }, { 64.0, "Final" } });
        head.samplePos = (juce::int64) std::llround (8.0 * spq);
        const auto first = section();
        head.samplePos = (juce::int64) std::llround (32.0 * spq);
        const auto second = section();
        report (plugin.getSongName() == "Verano" && first == "Intro" && second == "Estribillo", "la seccion es el ultimo localizador: " + first + ", " + second);
        live.scene (2, "Puente");
        report (section() == "Puente", "y con clips de Session en marcha, la escena: " + section());
        live.scene (3, "");
        report (section().isEmpty(), "una escena sin nombre no pone nada");
        live.scene (2, "Puente");

        // Las propuestas del dado, cada una en su clip
        auto* strip = view.findChildWithID ("propuestas");
        auto* all = dynamic_cast<juce::Button*> (strip->findChildWithID ("propuestas-a-live"));
        plugin.makeCandidates (4);
        report (until ([&] { return strip->isVisible() && all->isVisible() && all->isEnabled(); }, 1.0) && view.getLocalBounds().contains (strip->getBounds())
                    && strip->getLocalBounds().contains (all->getBounds()) && all->getWidth() >= 50 && all->getHeight() >= 24, "con propuestas y MASTER LINK, sale A Live");
        for (const bool day : { false, true })
        {
            view.setDayMode (day);
            const auto picture = outDir.getChildFile (day ? "propuestas-a-live-dia.png" : "propuestas-a-live.png");
            picture.deleteFile();
            juce::FileOutputStream out (picture);
            juce::PNGImageFormat().writeImageToStream (view.createComponentSnapshot (view.getLocalBounds(), true, 1.5f), out);
        }
        view.setDayMode (false);
        live.arrived.clear();
        live.clips = 0;
        const int groupsBefore = live.groups;
        all->onClick();
        report (! all->isEnabled() && ! send->isEnabled(), "mientras las envia no se puede repetir");
        const bool four = until ([&] { return all->isEnabled(); }, 5.0);
        report (four && live.groups == groupsBefore + 1 && live.groupSize == 4 && live.arrived.joinIntoString ("|")
                    == "BeatShuffler A - Puente|BeatShuffler B - Puente|BeatShuffler C - Puente|BeatShuffler D - Puente",
                "llegan las cuatro, en orden y juntas: " + live.arrived.joinIntoString (", "));
        report (plugin.getNumCandidates() == 4 && live.notes == notesOf (plugin.getCandidate (3)), "la ultima lleva las notas de la D, y siguen ahi para elegir");

        live.clips = 0;
        live.refuseAt = 3;
        all->onClick();
        until ([&] { return all->isEnabled(); }, 5.0);
        until ([] { return false; }, 0.5);
        report (live.clips == 3, "si Live no acepta la tercera, no sigue: " + juce::String (live.clips) + " pedidas");
        live.refuseAt = 0;

        live.clips = 0;
        live.older = true;
        all->onClick();
        until ([&] { return all->isEnabled(); }, 5.0);
        report (live.clips == 0, "con un MASTER LINK anterior no manda nada: serian cuatro pistas");
        live.older = false;
        plugin.cancelCandidates();
        plugin.setPlayHead (nullptr);
        live.clips = 1;
        live.scene (-1);

        live.reply = FakeLive::Reply::error;
        send->onClick();
        report (until ([&] { return live.clips == 2 && send->isEnabled(); }, 3.0), "si Live dice que no, se puede repetir");
        live.reply = FakeLive::Reply::silence;
        send->onClick();
        const auto t0 = juce::Time::getMillisecondCounter();
        const bool back = until ([&] { return send->isEnabled(); }, 9.0);
        report (back && juce::Time::getMillisecondCounter() - t0 > 5500, "si no contesta, deja de esperar a los " + juce::String ((juce::Time::getMillisecondCounter() - t0) / 1000.0, 1) + " s");

        report (waitFor ([&] { return ! load->isVisible() && ! send->isVisible(); }, 6.0) && view.findChildWithID ("audio")->getBounds() == chip, "al quitar MASTER LINK los botones se van y todo vuelve a su sitio");
    }

    /** Fill antes de cada localizador, con un MASTER LINK simulado y comparando el audio con el del patron solo. */
    /** Un loop de cuatro compases en un WAV. */
    juce::File writeLoop (const juce::String& name)
    {
        const auto file = outDir.getChildFile (name);
        file.deleteFile();
        {
            const auto samples = makeSong (4);
            const int length = (int) std::llround (4 * 4 * spq);
            juce::AudioBuffer<float> audio (2, length);
            for (int ch = 0; ch < 2; ++ch)
                audio.copyFrom (ch, 0, samples.data(), length);
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
            juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24))
                ->writeFromAudioSampleBuffer (audio, 0, length);
        }
        return file;
    }

    /** El programa suelto: transporte propio, barra y tempo, y nada de eso en un plugin. */
    void standaloneApp()
    {
        const auto create = [] (bool alone)
        {
            juce::AudioProcessor::setTypeOfNextNewPlugin (alone ? juce::AudioProcessor::wrapperType_Standalone : juce::AudioProcessor::wrapperType_VST3);
            auto p = std::make_unique<BeatShufflerProcessor>();
            juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
            p->setPlayConfigDetails (2, 2, sr, blockSize);
            p->prepareToPlay (sr, blockSize);
            return p;
        };
        {
            auto plugin = create (false);
            std::unique_ptr<juce::AudioProcessorEditor> window (plugin->createEditor());
            report (plugin->getStandaloneTransport() == nullptr && std::abs ((double) window->getHeight() / window->getWidth() - (double) BeatShufflerMainView::baseHeight / BeatShufflerMainView::baseWidth) < 0.003, "en un plugin no hay ni transporte ni barra");
        }

        auto plugin = create (true);
        auto* transport = plugin->getStandaloneTransport();
        report (transport != nullptr, "el programa suelto lleva su transporte");
        if (transport == nullptr)
            return;
        // JUCE pone un cabezal propio que nunca esta en marcha: no tiene que mandar
        FakePlayHead silent;
        silent.playing = false;
        plugin->setPlayHead (&silent);

        std::unique_ptr<juce::AudioProcessorEditor> window (plugin->createEditor());
        const double tall = BeatShufflerMainView::baseHeight + bs::StandaloneBar::height;
        const auto fits = [&]
        {
            const double scale = (double) window->getWidth() / BeatShufflerMainView::baseWidth;
            auto& view = dynamic_cast<BeatShufflerEditor&> (*window).getMainView();
            const auto inside = window->getLocalArea (&view, view.getLocalBounds());
            return std::abs (window->getHeight() - tall * scale) < 2.0 && std::abs (inside.getY() - bs::StandaloneBar::height * scale) < 2.0 && std::abs (inside.getBottom() - window->getHeight()) < 3;
        };
        bool allFit = fits();
        for (const double scale : { 0.6, 1.5, 1.0 })
        {
            window->setSize ((int) std::llround (BeatShufflerMainView::baseWidth * scale), (int) std::llround (tall * scale));
            allFit = allFit && fits();
        }
        report (allFit, "la barra va encima y la vista entera debajo, a cualquier tamano");

        std::vector<float> out;
        const auto song = makeSong (12);
        size_t at = 0;
        const auto run = [&] (double beats, bool feed)
        {
            juce::AudioBuffer<float> block (2, blockSize);
            juce::MidiBuffer midi;
            out.clear();
            for (juce::int64 done = 0; done < (juce::int64) (beats * spq); done += blockSize)
            {
                block.clear();
                for (int i = 0; feed && i < blockSize && at < song.size(); ++i, ++at)
                    for (int ch = 0; ch < 2; ++ch)
                        block.setSample (ch, i, song[at]);
                plugin->processBlock (block, midi);
                out.insert (out.end(), block.getReadPointer (0), block.getReadPointer (0) + blockSize);
            }
        };
        const auto loudest = [&] { float m = 0.0f; for (const float v : out) m = juce::jmax (m, std::abs (v)); return m; };
        const auto idle = [&] { return waitFor ([&] { return ! plugin->isAnalyzing() && ! plugin->getPattern().hits.empty(); }, 60.0); };

        // Grabar: armado y parado espera; al tocar, empieza en el compas
        using State = bs::SyncRecorder::State;
        transport->setBpm (bpm);
        plugin->setBars (2);
        plugin->startRecording();
        run (4.0, false);
        report (plugin->getRecorder().getState() == State::Armed, "armado y parado, espera");
        window->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey));
        report (transport->isPlaying(), "la barra espaciadora toca");
        at = 0;
        run (2 * 4 + 0.5, true);
        const bool recorded = idle();
        report (recorded && std::abs (plugin->getSession().recording.bpm - bpm) < 0.01, "graba dos compases a su tempo y los analiza: " + juce::String ((int) plugin->getPattern().hits.size()) + " golpes");
        transport->play();
        run (8.0, false);
        report (loudest() > 0.05f, "y el patron suena");
        const auto first = out;
        transport->play();
        run (8.0, false);
        double most = 0.0;
        for (size_t i = (size_t) spq; i < juce::jmin (first.size(), out.size()); ++i)
            most = juce::jmax (most, (double) std::abs (first[i] - out[i]));
        report (most < 1.0e-4, "Tocar vuelve al principio y suena igual (" + juce::String (most, 7) + ")");
        window->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey));
        run (1.0, false);
        run (2.0, false);
        report (! transport->isPlaying() && loudest() < 1.0e-6f, "al parar se calla");

        // Un clip pone su tempo; el proyecto guardado, tambien
        transport->setBpm (150.0);
        const auto file = writeLoop ("Loop_" + juce::String (bpm, 0) + ".wav");
        plugin->loadAudioFile (file);
        waitFor ([&] { return plugin->isAnalyzing(); }, 2.0);
        const bool loaded = idle();
        report (loaded && std::abs (transport->getBpm() - plugin->getSession().recording.bpm) < 1.0e-6 && std::abs (transport->getBpm() - bpm) < 0.5, "un clip pone su tempo: " + juce::String (transport->getBpm(), 2));
        juce::MemoryBlock state;
        plugin->getStateInformation (state);
        auto other = create (true);
        other->setStateInformation (state.getData(), (int) state.getSize());
        report (std::abs (other->getStandaloneTransport()->getBpm() - transport->getBpm()) < 1.0e-6, "al abrir una sesion guardada vuelve su tempo");
        transport->setBpm (transport->getBpm() * 1.5);
        transport->play();
        run (4.0, false);
        report (loudest() > 0.05f && std::abs (transport->getPpq() - 6.0) < 0.1, "a vez y media el tempo va vez y media de rapido: " + juce::String (transport->getPpq(), 2) + " negras");

        transport->setBpm (bpm);
        pump (300);
        save (window->createComponentSnapshot (window->getLocalBounds(), true, 2.0f), "suelto.png");
        bs::Palette::setDayMode (true);
        pump (300);
        save (window->createComponentSnapshot (window->getLocalBounds(), true, 1.0f), "suelto-dia.png");
        bs::Palette::setDayMode (false);
        window = nullptr;
        other = nullptr;
        plugin = nullptr;
        file.deleteFile();
    }

    void scenePatterns()
    {
        const auto file = writeLoop ("escenas.wav");
        FakePlayHead head;
        head.playing = false;
        auto plugin = std::make_unique<BeatShufflerProcessor>();
        plugin->setPlayHead (&head);
        plugin->setPlayConfigDetails (2, 2, sr, blockSize);
        plugin->prepareToPlay (sr, blockSize);
        std::unique_ptr<juce::AudioProcessorEditor> window (plugin->createEditor());
        auto& view = dynamic_cast<BeatShufflerEditor&> (*window).getMainView();
        auto* button = dynamic_cast<juce::Button*> (view.findChildWithID ("patron-por-escena"));
        pump (300);
        report (button != nullptr && ! button->isVisible() && ! plugin->getScenePatterns(), "sin MASTER LINK, Patron por escena no sale y esta apagado");

        FakeLive live (plugin->link());
        const auto until = [&] (const std::function<bool()>& done, double seconds)
        {
            int n = 0;
            return waitFor ([&] { if (n++ % 40 == 0) live.hello(); return done(); }, seconds);
        };
        const auto rest = [&] (double seconds) { until ([] { return false; }, seconds); };

        // Suena un tramo. Cada pocos bloques corren los temporizadores, como en el DAW; `at` manda los avisos de Live en su pulso
        juce::AudioBuffer<float> block (2, blockSize);
        juce::MidiBuffer midi;
        const auto play = [&] (double from, double to, std::vector<std::pair<double, std::function<void()>>> at = {})
        {
            std::vector<float> out;
            head.playing = false;
            for (int i = 0; i < 40; ++i) { block.clear(); plugin->processBlock (block, midi); }
            head.playing = true;
            size_t done = 0;
            int n = 0;
            for (auto p = (juce::int64) std::llround (from * spq); p < (juce::int64) (to * spq); p += blockSize)
            {
                while (done < at.size() && (double) p / spq >= at[done].first)
                    at[done++].second();
                head.samplePos = p;
                block.clear();
                plugin->processBlock (block, midi);
                out.insert (out.end(), block.getReadPointer (0), block.getReadPointer (0) + blockSize);
                if (++n % 8 == 0)
                    juce::MessageManager::getInstance()->runDispatchLoopUntil (at.empty() ? 1 : 12);
                if (n % 200 == 0)
                    live.hello();
            }
            head.playing = false;
            block.clear();
            plugin->processBlock (block, midi);
            return out;
        };
        const auto differs = [] (const std::vector<float>& a, const std::vector<float>& b, double from, double to)
        {
            double most = 0.0;
            for (auto i = (size_t) std::llround (from * spq); i < juce::jmin (a.size(), b.size(), (size_t) std::llround (to * spq)); ++i)
                most = juce::jmax (most, (double) std::abs (a[i] - b[i]));
            return most;
        };
        const auto pattern = [] (const BeatShufflerProcessor& p) { double s = 0.0; for (const auto& h : p.getPattern().hits) s = s * 1.0001 + h.ppq * 7.0 + h.sliceIndex + h.gain; return s; };
        const auto launch = [&] (int index, const std::string& name) { live.scene (index, name); return until ([&] { return plugin->getSceneName() == juce::String::fromUTF8 (name.c_str()); }, 1.0); };

        plugin->loadAudioFile (file);
        until ([&] { return plugin->isAnalyzing(); }, 2.0);
        report (until ([&] { return ! plugin->isAnalyzing() && ! plugin->getPattern().hits.empty() && button->isVisible(); }, 60.0), "con MASTER LINK sale el boton");
        double tail = 0.0;
        for (const auto& slice : plugin->getSession().slices)
            tail = juce::jmax (tail, (double) slice.length / spq);

        const auto common = pattern (*plugin);
        const auto commonSound = play (0.0, 40.0);
        button->onClick();
        rest (0.3);
        report (button->getToggleState() && button->getTooltip().contains ("Lanza una escena") && pattern (*plugin) == common, "encendido y sin escenas no cambia nada: " + button->getTooltip());

        // Estrofa con su patron
        live.scenes ({ "Estrofa", "Estribillo", "Puente \xc3\xb1", "" });
        report (launch (0, "Estrofa") && pattern (*plugin) == common && until ([&] { return button->getButtonText() == "Escena: Estrofa"; }, 1.0), "una escena nueva empieza con el patron que habia: " + button->getButtonText());
        plugin->rollDice();
        const auto verse = pattern (*plugin);
        const auto verseSound = play (0.0, 40.0);
        report (verse != common && plugin->getNumScenePatterns() == 1, "al cambiarlo pasa a ser el suyo (" + juce::String (common, 4) + " -> " + juce::String (verse, 4) + ", propios " + juce::String (plugin->getNumScenePatterns()) + ", escena " + plugin->getSceneName() + ")");

        // El Estribillo espera al compas 3 (pulso 8); Live tarda en decir que ya suena
        juce::String waiting;
        auto changed = play (0.0, 40.0, { { 5.0, [&] { live.next (1, "Estribillo", 8.0); } },
                                          { 7.0, [&] { waiting = plugin->getNextSceneName(); } },
                                          { 8.5, [&] { live.next (-1); live.scene (1, "Estribillo"); } } });
        report (waiting == "Estribillo" && plugin->getSceneName() == "Estribillo" && pattern (*plugin) == common, "la escena lanzada se prepara y entra: " + waiting);
        report (differs (changed, verseSound, 0.0, 7.95) < 1.0e-6 && differs (changed, commonSound, 8.0 + tail, 40.0) < 1.0e-6 && differs (changed, verseSound, 8.0, 12.0) > 0.05,
                "hasta el compas suena la Estrofa y desde el compas el Estribillo, muestra a muestra");

        plugin->rollDice();
        const auto chorus = pattern (*plugin);
        const auto chorusSound = play (0.0, 40.0);
        report (chorus != common && chorus != verse && plugin->getNumScenePatterns() == 2 && launch (0, "Estrofa") && pattern (*plugin) == verse, "cada una guarda el suyo");

        // Se anula antes de entrar
        changed = play (0.0, 24.0, { { 5.0, [&] { live.next (1, "Estribillo", 8.0); } }, { 6.5, [&] { live.next (-1); } } });
        report (pattern (*plugin) == verse && differs (changed, verseSound, 0.0, 24.0) < 1.0e-6 && plugin->getNextSceneName().isEmpty(), "anulada antes de entrar, no cambia nada");

        // Con latencia, Live la da por sonando un poco antes de que el audio llegue al compas
        changed = play (0.0, 40.0, { { 5.0, [&] { live.next (1, "Estribillo", 8.0); } }, { 7.7, [&] { live.next (-1); } }, { 7.85, [&] { live.scene (1, "Estribillo"); } } });
        report (pattern (*plugin) == chorus && differs (changed, verseSound, 0.0, 7.95) < 1.0e-6 && differs (changed, chorusSound, 8.0 + tail, 40.0) < 1.0e-6, "aunque Live la de por lanzada un poco antes, entra en su compas");
        launch (0, "Estrofa");

        // Se edita mientras otra espera
        changed = play (0.0, 24.0, { { 4.0, [&] { live.next (1, "Estribillo", 8.0); } }, { 6.0, [&] { auto g = plugin->getGroove(); plugin->setGroove (g); } },
                                     { 8.6, [&] { live.next (-1); live.scene (1, "Estribillo"); } } });
        report (pattern (*plugin) == chorus && differs (changed, chorusSound, 8.0 + tail, 24.0) < 1.0e-6 && differs (changed, chorusSound, 8.0, 8.0 + tail) < 1.5, "tocar un ajuste mientras espera no la pierde");

        // Prevista, pero Live acaba lanzando otra cosa: manda Live
        launch (0, "Estrofa");
        play (0.0, 24.0, { { 5.0, [&] { live.next (1, "Estribillo", 8.0); } }, { 9.0, [&] { live.next (-1); } } });
        report (until ([&] { return plugin->getSceneName() == "Estrofa"; }, 2.0) && pattern (*plugin) == verse, "si Live no la confirma, vuelve a la que suena");

        // Un dispositivo anterior no avisa: cambia en cuanto suena, sin cortar ni repetir
        changed = play (0.0, 40.0, { { 8.2, [&] { live.scene (1, "Estribillo"); } } });
        report (pattern (*plugin) == chorus && differs (changed, verseSound, 0.0, 8.19) < 1.0e-6 && differs (changed, chorusSound, 12.0 + tail, 40.0) < 1.0e-6, "sin aviso previo, cambia en cuanto suena");
        double step = 0.0;
        for (size_t i = (size_t) std::llround (8.2 * spq); i < (size_t) std::llround (10.0 * spq); ++i)
            step = juce::jmax (step, (double) std::abs (changed[i] - changed[i - 1]));
        double usual = 0.0;
        for (const auto* a : { &verseSound, &chorusSound })
            for (size_t i = 1; i < a->size(); ++i)
                usual = juce::jmax (usual, (double) std::abs ((*a)[i] - (*a)[i - 1]));
        report (step <= usual * 1.5, "y sin chasquido (" + juce::String (step, 3) + " de " + juce::String (usual, 3) + ")");

        // Deshacer sigue a su escena
        launch (0, "Estrofa");
        plugin->undo();
        report (pattern (*plugin) == verse, "deshacer algo del Estribillo no toca la Estrofa");
        report (launch (1, "Estribillo") && pattern (*plugin) == common, "y en el Estribillo queda deshecho");
        plugin->redo();
        report (pattern (*plugin) == chorus, "rehacer");

        // Escuchando propuestas se lanza otra escena
        plugin->makeCandidates (3);
        plugin->auditionCandidate (2);
        const auto chosen = pattern (*plugin);
        report (launch (0, "Estrofa") && plugin->getNumCandidates() == 0 && pattern (*plugin) == verse && launch (1, "Estribillo") && pattern (*plugin) == chosen, "la propuesta que sonaba se queda en su escena");
        plugin->undo();
        report (pattern (*plugin) == chorus, "y se puede deshacer");

        // Cambio de nombre y copia
        live.scenes ({ "Estrofa", "Coro", "Puente \xc3\xb1", "" });
        rest (0.3);
        report (launch (1, "Coro") && pattern (*plugin) == chorus && plugin->getNumScenePatterns() == 2, "al cambiar el nombre de una escena, su patron la sigue");
        live.scenes ({ "Estrofa", "Coro", "Coro", "Puente \xc3\xb1", "" });
        rest (0.3);
        live.scenes ({ "Estrofa", "Coro", "Coro 2", "Puente \xc3\xb1", "" });
        rest (0.3);
        report (launch (2, "Coro 2") && pattern (*plugin) == chorus && plugin->getNumScenePatterns() == 3, "duplicada y con otro nombre, se lleva una copia");
        plugin->rollDice();
        const auto second = pattern (*plugin);
        report (launch (1, "Coro") && pattern (*plugin) == chorus && second != chorus, "que ya va por su cuenta");
        live.scene (4, "");
        report (until ([&] { return plugin->getSceneName() == "5"; }, 1.0) && pattern (*plugin) == common && until ([&] { return button->getButtonText() == "Escena: 5"; }, 1.0), "una escena sin nombre va por su numero, y sin patron propio usa el comun");

        // El proyecto guardado
        launch (0, "Estrofa");
        juce::MemoryBlock state;
        plugin->getStateInformation (state);
        {
            BeatShufflerProcessor other;
            other.setPlayConfigDetails (2, 2, sr, blockSize);
            other.prepareToPlay (sr, blockSize);
            other.setStateInformation (state.getData(), (int) state.getSize());
            const auto is = [&] (int index, const std::string& name, double wanted)
            {
                live.scene (index, name);
                return until ([&] { return other.getSceneName() == juce::String::fromUTF8 (name.c_str()); }, 1.0) && std::abs (pattern (other) - wanted) < 1.0e-3;
            };
            report (other.getScenePatterns() && other.getSceneName() == "Estrofa" && std::abs (pattern (other) - verse) < 1.0e-3 && other.getNumScenePatterns() == 3, "al reabrir el proyecto estan todos y en su escena");
            report (is (1, "Coro", chorus) && is (2, "Coro 2", second) && is (3, "Puente \xc3\xb1", common) && is (0, "Estrofa", verse), "y cada escena suena con el suyo");
        }
        rest (0.2);

        // Evolucionar: las variaciones no se quedan con el patron de la escena
        auto settings = plugin->getGeneratorSettings();
        settings.evolve = true;
        settings.evolveBars = 1;
        plugin->setGeneratorSettings (settings);
        play (0.0, 24.0, { { 9.0, [&] { live.next (1, "Coro", 16.0); } }, { 16.5, [&] { live.next (-1); live.scene (1, "Coro"); } } });
        report (plugin->getEvolveGeneration() >= 2 && plugin->getSceneName() == "Coro", "Evolucionar sigue en la escena nueva (" + juce::String (plugin->getEvolveGeneration()) + " variaciones)");
        launch (0, "Estrofa");
        report (pattern (*plugin) == verse, "y al volver, la Estrofa esta como estaba");
        settings.evolve = false;
        plugin->setGeneratorSettings (settings);
        report (launch (1, "Coro") && pattern (*plugin) == chorus, "el Coro tambien");

        // Apagarlo deja lo que suena; encenderlo sigue donde estaba
        button->onClick();
        live.scene (0, "Estrofa");
        rest (0.4);
        report (! button->getToggleState() && pattern (*plugin) == chorus && button->getButtonText() == juce::String::fromUTF8 ("Patr\xc3\xb3n por escena"), "apagado, se queda el que suena");
        button->onClick();
        report (until ([&] { return plugin->getSceneName() == "Estrofa"; }, 1.0) && pattern (*plugin) == verse, "al encenderlo vuelven los de antes");
        live.scene (-1);
        rest (0.3);
        report (plugin->getSceneName() == "Estrofa" && pattern (*plugin) == verse, "al parar los clips se queda la ultima, para seguir editandola");

        // Otra separacion y vuelta
        const auto own = plugin->getNumScenePatterns();
        plugin->setSeparation (bs::SeparationMode::Off);
        report (until ([&] { return ! plugin->isAnalyzing(); }, 60.0) && plugin->getNumScenePatterns() == 0, "con otro analisis se empieza de nuevo");
        plugin->setSeparation (bs::SeparationMode::Fast);
        report (plugin->getNumScenePatterns() == own && pattern (*plugin) == verse && launch (1, "Coro") && pattern (*plugin) == chorus, "y al volver al anterior estan todos");

        // Sin percusion en ninguna escena
        plugin->setPercSource (bs::PercSource::Off);
        bool clean = true;
        for (const auto& [index, name] : std::vector<std::pair<int, std::string>> { { 0, "Estrofa" }, { 1, "Coro" }, { 2, "Coro 2" } })
        {
            launch (index, name);
            for (const auto& h : plugin->getPattern().hits)
                clean = clean && ! (plugin->getSession().slices[(size_t) h.sliceIndex].generated && plugin->getSession().slices[(size_t) h.sliceIndex].cls != bs::DrumClass::Tom);
        }
        report (clean, "apagar la percusion la quita de todas las escenas");

        report (waitFor ([&] { return ! plugin->link().alive(); }, 6.0) && button->isVisible() && until ([&] { return true; }, 0.1), "sin MASTER LINK, encendido, el boton se queda para poder apagarlo");
        window = nullptr;
        plugin = nullptr;
        file.deleteFile();
    }

    void sectionFills()
    {
        const auto file = writeLoop ("secciones.wav");
        FakePlayHead head;
        head.playing = false;
        auto plugin = std::make_unique<BeatShufflerProcessor>();
        plugin->setPlayHead (&head);
        plugin->setPlayConfigDetails (2, 2, sr, blockSize);
        plugin->prepareToPlay (sr, blockSize);
        std::unique_ptr<juce::AudioProcessorEditor> window (plugin->createEditor());
        auto& view = dynamic_cast<BeatShufflerEditor&> (*window).getMainView();
        auto* button = dynamic_cast<juce::Button*> (view.findChildWithID ("fill-de-seccion"));
        pump (300);
        report (button != nullptr && ! button->isVisible() && ! plugin->getSectionFills(), "sin MASTER LINK, Fill de sección no sale y esta apagado");

        // Un tramo de cancion, como lo pide el DAW
        const auto render = [&] (BeatShufflerProcessor& p, double from, double to)
        {
            std::vector<float> out;
            juce::AudioBuffer<float> block (2, blockSize);
            juce::MidiBuffer midi;
            head.playing = false;
            for (int i = 0; i < 40; ++i) { block.clear(); p.processBlock (block, midi); }
            head.playing = true;
            for (auto at = (juce::int64) std::llround (from * spq); at < (juce::int64) (to * spq); at += blockSize)
            {
                head.samplePos = at;
                block.clear();
                p.processBlock (block, midi);
                out.insert (out.end(), block.getReadPointer (0), block.getReadPointer (0) + blockSize);
            }
            head.playing = false;
            block.clear();
            p.processBlock (block, midi);
            return out;
        };
        const auto differs = [] (const std::vector<float>& a, const std::vector<float>& b, double from, double to)
        {
            double most = 0.0;
            for (auto i = (size_t) std::llround (from * spq); i < juce::jmin (a.size(), b.size(), (size_t) std::llround (to * spq)); ++i)
                most = juce::jmax (most, (double) std::abs (a[i] - b[i]));
            return most;
        };

        FakeLive live (plugin->link());
        const auto until = [&] (const std::function<bool()>& done, double seconds)
        {
            int n = 0;
            return waitFor ([&] { if (n++ % 40 == 0) live.hello(); return done(); }, seconds);
        };
        plugin->loadAudioFile (file);
        until ([&] { return plugin->isAnalyzing(); }, 2.0);
        report (until ([&] { return ! plugin->isAnalyzing() && ! plugin->getPattern().hits.empty() && button->isVisible(); }, 60.0), "con MASTER LINK sale el boton");

        const auto plain = render (*plugin, 0.0, 72.0);
        const auto signatureOf = [] (const BeatShufflerProcessor& p) { double s = 0.0; for (const auto& h : p.getPattern().hits) s = s * 1.0001 + h.ppq * 7.0 + h.sliceIndex + h.gain; return s; };
        const auto before = signatureOf (*plugin);

        auto settings = plugin->getGeneratorSettings();
        settings.fillLength = bs::FillLength::OneBar;
        settings.intensity = 0.8f;
        plugin->setGeneratorSettings (settings);
        button->onClick();
        until ([] { return false; }, 0.4);
        report (button->getToggleState() && button->getTooltip().contains ("no hay ninguno") && render (*plugin, 0.0, 72.0) == plain, "encendido y sin localizadores no cambia nada: " + button->getTooltip());

        // Principio, final del loop, a mitad del loop, casi en el compas (se ajusta) y muy junto al anterior
        live.locators ({ { 0.0, "Intro" }, { 32.0, "Estribillo" }, { 40.03, "Puente \xc3\xb1" }, { 56.0, "Estrofa" }, { 58.0, "Corte" } });
        const bool prepared = until ([&] { return plugin->getNumSectionFills() == 4; }, 3.0);
        report (prepared, "prepara un fill por localizador, salvo el del principio: " + juce::String (plugin->getNumSectionFills()));
        report (until ([&] { return button->getTooltip().contains ("El siguiente: Estribillo"); }, 1.0), "y dice cual viene: " + button->getTooltip());

        const auto filled = render (*plugin, 0.0, 72.0);
        for (const double at : { 32.0, 40.0, 56.0, 58.0 })
            report (differs (plain, filled, at - (at == 58.0 ? 1.5 : 3.9), at) > 0.05, "hay fill antes del pulso " + juce::String (at, 0));
        // Un golpe del fill puede seguir sonando tras la seccion: como mucho, lo que dura el recorte mas largo
        double tail = 0.0;
        for (const auto& slice : plugin->getSession().slices)
            tail = juce::jmax (tail, (double) slice.length / spq);
        report (differs (plain, filled, 0.0, 27.9) < 1.0e-6 && differs (plain, filled, 58.2 + tail, 72.0) < 1.0e-6, "antes del primer fill y despues del ultimo suena el patron, muestra a muestra");
        report (juce::jmax (differs (plain, filled, 34.0, 35.9), differs (plain, filled, 43.0, 51.9)) < 0.1, "y entre uno y otro, el patron con la cola de los golpes del fill (el recorte mas largo dura " + juce::String (tail, 2) + " pulsos)");
        report (signatureOf (*plugin) == before && ! plugin->canUndo(), "el patron no cambia y no hay nada que deshacer");
        report (render (*plugin, 0.0, 72.0) == filled, "la segunda vez suena igual");
        report (differs (render (*plugin, 30.0, 34.0), std::vector<float> (filled.begin() + (std::ptrdiff_t) std::llround (30.0 * spq), filled.end()), 1.0, 1.9) < 1.0e-3, "tambien si se arranca en mitad del fill");

        live.scene (2);
        report (until ([&] { return plugin->areSectionFillsPaused(); }, 1.0) && render (*plugin, 0.0, 72.0) == plain, "con clips de Session sonando, espera");
        live.scene (-1);
        report (until ([&] { return ! plugin->areSectionFillsPaused(); }, 1.0) && render (*plugin, 0.0, 72.0) == filled, "y al volver al Arrangement, los mismos fills");

        // El proyecto guardado suena igual sin MASTER LINK y sin abrir la ventana
        juce::MemoryBlock state;
        plugin->getStateInformation (state);
        {
            BeatShufflerProcessor other;
            other.setPlayHead (&head);
            other.setPlayConfigDetails (2, 2, sr, blockSize);
            other.prepareToPlay (sr, blockSize);
            other.setStateInformation (state.getData(), (int) state.getSize());
            const bool ready = waitFor ([&] { return other.getNumSectionFills() == 4; }, 3.0);
            const auto again = render (other, 0.0, 72.0);
            const double most = differs (filled, again, 0.0, 72.0);
            report (ready && other.getSectionFills() && most < 1.0e-5, "al reabrir el proyecto suena igual (" + juce::String (most, 7) + ")");
        }

        live.locators ({ { 0.0, "Intro" }, { 24.0, "Estribillo" } });
        report (until ([&] { return plugin->getNumSectionFills() == 1; }, 2.0), "al mover los localizadores se rehacen");
        const auto moved = render (*plugin, 0.0, 72.0);
        report (differs (plain, moved, 20.1, 24.0) > 0.05 && differs (plain, moved, 0.0, 19.9) < 1.0e-6 && differs (plain, moved, 24.2 + tail, 72.0) < 1.0e-6, "y suenan en el sitio nuevo");

        // Con Evolucionar a la vez
        settings.evolve = true;
        settings.evolveBars = 2;
        plugin->setGeneratorSettings (settings);
        head.playing = true;
        juce::AudioBuffer<float> block (2, blockSize);
        juce::MidiBuffer midi;
        for (juce::int64 at = 0; at < (juce::int64) (30.0 * spq); at += 4 * blockSize)
        {
            for (int i = 0; i < 4; ++i)
            {
                head.samplePos = at + i * blockSize;
                block.clear();
                plugin->processBlock (block, midi);
            }
            juce::MessageManager::getInstance()->runDispatchLoopUntil (12);
            if (at % (juce::int64) (64 * blockSize) == 0)
                live.hello();
        }
        report (plugin->getEvolveGeneration() >= 1 && until ([&] { return plugin->getNumSectionFills() == 1; }, 1.0), "convive con Evolucionar (" + juce::String (plugin->getEvolveGeneration()) + " variaciones)");
        settings.evolve = false;
        plugin->setGeneratorSettings (settings);
        head.playing = false;

        report (waitFor ([&] { return ! plugin->link().alive(); }, 6.0) && button->isVisible(), "sin MASTER LINK, encendido, el boton se queda para poder apagarlo");
        const auto last = signatureOf (*plugin);
        button->onClick();
        pump (300);
        report (! button->isVisible() && ! plugin->getSectionFills() && signatureOf (*plugin) == last, "y al apagarlo se va");
        plugin->undo();
        report (differs (plain, render (*plugin, 0.0, 72.0), 0.0, 72.0) < 1.0e-6, "y vuelve a sonar el patron de siempre");

        window = nullptr;
        plugin = nullptr;
        file.deleteFile();
    }

    void dropping()
    {
        const auto dir = outDir.getChildFile ("soltar");
        dir.deleteRecursively();
        dir.createDirectory();

        const auto write = [&] (const juce::String& name, int bars, bool silent = false)
        {
            const auto samples = makeSong (bars);
            const int length = (int) std::llround (bars * 4 * spq);
            juce::AudioBuffer<float> audio (2, length);
            audio.clear();
            if (! silent)
                for (int ch = 0; ch < 2; ++ch)
                    audio.copyFrom (ch, 0, samples.data(), length);

            const auto file = dir.getChildFile (name);
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
            const auto options = juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24);
            if (auto writer = wav.createWriterFor (stream, options))
                writer->writeFromAudioSampleBuffer (audio, 0, length);
            return file;
        };

        FakePlayHead head;
        auto plugin = std::make_unique<BeatShufflerProcessor>();
        plugin->setPlayHead (&head);
        plugin->setPlayConfigDetails (2, 2, 48000.0, blockSize);
        plugin->prepareToPlay (48000.0, blockSize);

        const auto block = [&]
        {
            juce::AudioBuffer<float> buffer (2, blockSize);
            buffer.clear();
            juce::MidiBuffer midi;
            plugin->processBlock (buffer, midi);
            head.samplePos += blockSize;
            return buffer.getMagnitude (0, blockSize);
        };
        block();

        std::unique_ptr<juce::AudioProcessorEditor> window (plugin->createEditor());
        window->setSize (795, 565);         // al 70 %: la vista va escalada, como en un DAW
        window->addToDesktop (0);
        window->setVisible (true);
        auto* peer = window->getPeer();
        auto& view = dynamic_cast<BeatShufflerEditor&> (*window).getMainView();
        report (peer != nullptr, "la ventana del plugin tiene ventana del sistema");
        if (peer == nullptr)
            return;

        const auto idle = [&] (BeatShufflerProcessor& q) { return waitFor ([&] { return ! q.isAnalyzing(); }, 300.0); };
        const auto hits = [] (BeatShufflerProcessor& q) { return (int) q.getPattern().hits.size(); };

        // Arrastre real: entra, se ve la zona, sale sin soltar
        juce::ComponentPeer::DragInfo info;
        info.files = { write ("Bateria_" + juce::String (bpm, 0) + ".wav", 4).getFullPathName() };
        info.position = { 400, 300 };
        report (peer->handleDragMove (info), "arrastrar un archivo por encima de la ventana lo admite");
        {
            outDir.getChildFile ("15-soltar.png").deleteFile();
            juce::FileOutputStream out (outDir.getChildFile ("15-soltar.png"));
            juce::PNGImageFormat().writeImageToStream (window->createComponentSnapshot (window->getLocalBounds(), true, 1.0f), out);
        }
        peer->handleDragExit (info);
        juce::Thread::sleep (50);
        report (! plugin->getSession().recording.isValid(), "salir sin soltar no carga nada");

        // Soltar: con el proyecto a 48 kHz y el archivo a 44,1
        peer->handleDragMove (info);
        report (peer->handleDragDrop (info), "soltar el archivo en la ventana");
        waitFor ([&] { return plugin->isAnalyzing(); }, 2.0);   // JUCE entrega el archivo con un mensaje
        const bool analysed = idle (*plugin);
        report (analysed && hits (*plugin) > 20 && plugin->getSession().recording.bars == 4
                    && plugin->getSession().recording.sampleRate == 48000.0
                    && plugin->getTempoSource() == "del nombre",
                "el archivo se carga y se analiza: " + juce::String (hits (*plugin)) + " golpes, "
                    + juce::String (plugin->getSession().recording.bars) + " compases, " + plugin->getTempoSource());
        waitFor ([] { return false; }, 5.0);    // que pase el aviso de "cargando"
        {
            outDir.getChildFile ("16-cargado.png").deleteFile();
            juce::FileOutputStream out (outDir.getChildFile ("16-cargado.png"));
            juce::PNGImageFormat().writeImageToStream (window->createComponentSnapshot (window->getLocalBounds(), true, 1.0f), out);
        }

        // Suena con el DAW en marcha
        float loudest = 0.0f;
        for (int i = 0; i < 400; ++i)
            loudest = juce::jmax (loudest, block());
        report (loudest > 0.05f, "lo cargado suena con el DAW en marcha: pico " + juce::String (loudest, 2));

        // Sobre un boton: la ventana entera acepta el archivo
        info.files = { write ("Sobre_boton_" + juce::String (bpm, 0) + ".wav", 2).getFullPathName() };
        info.position = { 60, 90 };
        peer->handleDragMove (info);
        peer->handleDragDrop (info);
        waitFor ([&] { return plugin->isAnalyzing(); }, 2.0);
        const bool overButton = idle (*plugin);
        report (overButton && plugin->getSession().recording.bars == 2, "soltar encima de un boton tambien carga");

        // Guardar y reabrir el proyecto
        {
            juce::MemoryBlock state;
            plugin->getStateInformation (state);
            BeatShufflerProcessor reloaded;
            reloaded.setStateInformation (state.getData(), (int) state.getSize());
            report (reloaded.getSession().recording.isValid() && hits (reloaded) == hits (*plugin)
                        && reloaded.getSession().recording.bars == 2,
                    "lo cargado se guarda con el proyecto");
        }

        // Lo que no vale: se avisa y lo que habia se queda
        const int before = hits (*plugin);
        const auto text = dir.getChildFile ("notas.txt");
        text.replaceWithText ("hola");
        const auto refused = plugin->loadAudioFile (text);
        report (refused.isNotEmpty() && ! plugin->isAnalyzing() && hits (*plugin) == before, "un .txt se rechaza: " + refused);

        {
            // Sin ventana: si no, el aviso se lo lleva ella
            BeatShufflerProcessor alone;
            alone.loadAudioFile (juce::File (info.files[0]));
            waitFor ([&] { return alone.isAnalyzing(); }, 2.0);
            idle (alone);
            const int kept = hits (alone);
            const auto quiet = alone.loadAudioFile (write ("silencio.wav", 2, true));
            juce::String lateError;
            waitFor ([&] { lateError = alone.takeLoadError(); return lateError.isNotEmpty(); }, 20.0);
            report (quiet.isEmpty() && lateError.isNotEmpty() && idle (alone) && hits (alone) == kept && kept > 0,
                    "un archivo en silencio avisa y deja el loop anterior: " + lateError);
        }

        // Con la grabacion armada no se toca nada
        plugin->startRecording();
        const auto whileArmed = plugin->loadAudioFile (juce::File (info.files[0]));
        report (whileArmed.isNotEmpty(), "con la grabacion armada se rechaza: " + whileArmed);
        plugin->cancelRecording();

        // Mientras HQ analiza, el archivo nuevo manda
        plugin->setSeparation (bs::SeparationMode::HQ);
        juce::Thread::sleep (300);
        const auto eight = write ("Ocho_" + juce::String (bpm, 0) + ".wav", 8);
        plugin->loadAudioFile (eight);
        report (idle (*plugin) && plugin->getSession().recording.bars == 8 && hits (*plugin) > 20,
                "soltar a mitad de un analisis HQ carga lo nuevo");
        plugin->setSeparation (bs::SeparationMode::Fast);
        idle (*plugin);

        // Dos archivos seguidos: gana el ultimo. Cambiar el modo mientras carga no lo pierde.
        plugin->loadAudioFile (eight);
        plugin->loadAudioFile (juce::File (info.files[0]));
        plugin->setSensitivity (0.55f);
        report (idle (*plugin) && plugin->getSession().recording.bars == 2 && hits (*plugin) > 10,
                "dos archivos seguidos y un ajuste a la vez: queda el ultimo");

        // Ruta como texto, como la pasan algunos DAW
        const auto asText = juce::URL (juce::File (info.files[0])).toString (false);
        report (view.isInterestedInTextDrag (asText) && view.isInterestedInTextDrag (info.files[0])
                    && ! view.isInterestedInTextDrag ("hola que tal"),
                "se reconoce una ruta arrastrada como texto: " + asText);

        // Compases que no se pueden grabar con los botones; el dado y el editor siguen funcionando
        for (const int bars : { 1, 3, 5 })
        {
            plugin->loadAudioFile (write ("Raro_" + juce::String (bars) + "_" + juce::String (bpm, 0) + ".wav", bars));
            const bool loaded = idle (*plugin) && plugin->getSession().recording.bars == bars;
            plugin->rollDice();
            waitFor ([] { return false; }, 0.1);
            window->createComponentSnapshot (window->getLocalBounds(), true, 1.0f);
            report (loaded && hits (*plugin) > 0, juce::String (bars) + " compases: " + juce::String (hits (*plugin)) + " golpes tras el dado");
        }

        // Tres minutos de audio
        {
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            plugin->loadAudioFile (write ("Larga_" + juce::String (bpm, 0) + ".wav", (int) std::llround (180.0 * bpm / 240.0)));
            const bool loaded = waitFor ([&] { return ! plugin->isAnalyzing(); }, 200.0);
            plugin->rollDice();
            window->createComponentSnapshot (window->getLocalBounds(), true, 1.0f);
            report (loaded && hits (*plugin) > 100, "tres minutos de audio: " + juce::String (hits (*plugin)) + " golpes en "
                        + juce::String ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0, 1) + " s");
        }

        // Quitar el plugin mientras carga
        {
            auto closing = std::make_unique<BeatShufflerProcessor>();
            closing->loadAudioFile (eight);
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            closing.reset();
            report ((juce::Time::getMillisecondCounterHiRes() - t0) < 8000.0, "quitar el plugin mientras carga un archivo");
        }

        window = nullptr;
        plugin = nullptr;
        dir.deleteRecursively();
    }

    void processBlock()
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < blockSize; ++i)
            {
                const auto idx = (size_t) (playHead.samplePos + i);
                buffer.setSample (ch, i, idx < song.size() ? song[idx] : 0.0f);
            }

        juce::MidiBuffer midi;
        processor->processBlock (buffer, midi);
        playHead.samplePos += blockSize;

        if (playHead.samplePos + blockSize >= (juce::int64) (song.size() - (size_t) sr))
            playHead.samplePos = 0;   // el DAW vuelve al principio (salto de transporte)
    }

    void pumpEditor()
    {
        // El editor se refresca con su propio Timer; aqui solo forzamos un repintado.
        editor->repaint();
    }

    /** Pomos de 0 a 100 % (pasos de 10) en dos tamaÃ±os, para revisar el dibujo. */
    /** Todos los textos de ayuda y un menu, como los dibuja el plugin: no salen en las capturas de la ventana. */
    void helpSheet (const juce::String& name)
    {
        juce::StringArray tips;
        std::function<void (juce::Component&)> walk = [&] (juce::Component& c)
        {
            for (auto* child : c.getChildren())
                if (child->isVisible())
                {
                    if (auto* t = dynamic_cast<juce::TooltipClient*> (child))
                        tips.addIfNotAlreadyThere (t->getTooltip());
                    walk (*child);
                }
        };
        walk (*editor);
        tips.removeEmptyStrings();

        auto& lnf = editor->getLookAndFeel();
        auto* own = root() != nullptr ? &root()->getLookAndFeel() : &lnf;
        juce::Image sheet (juce::Image::ARGB, 1500, 1500, true);
        {
            juce::Graphics g (sheet);
            g.fillAll (bs::Palette::bg);
            int x = 10, y = 10;
            const auto place = [&] (int w, int h)
            {
                if (y + h > sheet.getHeight() - 10) { x += 370; y = 10; }
                const juce::Rectangle<int> r (x, y, w, h);
                y += h + 8;
                return r;
            };
            {
                const auto menu = place (280, 9 * 26 + 10);
                juce::Graphics::ScopedSaveState save (g);
                g.setOrigin (menu.getPosition());
                own->drawPopupMenuBackground (g, menu.getWidth(), menu.getHeight());
                auto item = [&, row = 5] (const juce::String& text, bool active, bool highlighted, bool ticked) mutable
                {
                    own->drawPopupMenuItem (g, { 1, row, menu.getWidth() - 2, 26 }, text.isEmpty(), active, highlighted, ticked, false, text, {}, nullptr, nullptr);
                    row += 26;
                };
                item ("Tour de bienvenida", true, false, false);
                item (juce::String::fromUTF8 ("Guía rápida: tu primer patrón"), true, true, false);
                own->drawPopupMenuSectionHeader (g, { 1, 5 + 2 * 26, menu.getWidth() - 2, 26 }, juce::String::fromUTF8 ("Guía de cada sección"));
                g.setOrigin (0, 26);
                item ("Grabar", true, false, false);
                item ({}, true, false, false);
                item (juce::String::fromUTF8 ("Modo día"), true, false, true);
                item (juce::String::fromUTF8 ("Guía completa (PDF): no está en esta copia"), false, false, false);
            }
            for (const auto& tip : tips)
            {
                const auto size = own->getTooltipBounds (tip, { 0, 0 }, { 0, 0, 4000, 4000 });
                const auto r = place (size.getWidth(), size.getHeight());
                juce::Graphics::ScopedSaveState save (g);
                g.setOrigin (r.getPosition());
                own->drawTooltip (g, tip, r.getWidth(), r.getHeight());
            }
        }
        save (sheet, name);
    }

    void knobSheet()
    {
        bs::BeatShufflerLookAndFeel lnf;
        juce::Image sheet (juce::Image::ARGB, 11 * 70, 150, true);
        {
        juce::Graphics g (sheet);   // se vuelca a la imagen al salir de este bloque
        g.fillAll (bs::Palette::panel);

        for (int row = 0; row < 2; ++row)
        {
            const int size = row == 0 ? 32 : 64;
            for (int i = 0; i <= 10; ++i)
            {
                juce::Slider knob (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox);
                knob.setLookAndFeel (&lnf);
                knob.setRange (0.0, 1.0);
                knob.setValue (i / 10.0, juce::dontSendNotification);
                knob.setSize (size, size);
                const auto params = knob.getRotaryParameters();
                const int x = i * 70 + (70 - size) / 2, y = row == 0 ? 10 : 60;
                juce::Graphics::ScopedSaveState s (g);
                g.setOrigin (x, y);
                lnf.drawRotarySlider (g, 0, 0, size, size, (float) knob.valueToProportionOfLength (knob.getValue()),
                                      params.startAngleRadians, params.endAngleRadians, knob);
                knob.setLookAndFeel (nullptr);
            }
        }
        }

        juce::PNGImageFormat png;
        juce::FileOutputStream out (outDir.getChildFile ("0-pomos.png"));
        if (out.openedOk()) { out.setPosition (0); out.truncate(); png.writeImageToStream (sheet, out); }
    }

    void save (const juce::Image& image, const juce::String& name) const
    {
        juce::PNGImageFormat png;
        juce::FileOutputStream out (outDir.getChildFile (name));
        if (out.openedOk())
        {
            out.setPosition (0);
            out.truncate();
            png.writeImageToStream (image, out);
        }
    }

    void snapshot (const juce::String& name) const
    {
        save (editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f), name);
    }

    juce::File outDir;
    std::vector<float> song;
    FakePlayHead playHead;
    std::unique_ptr<BeatShufflerProcessor> processor;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    int ticks = 0, idleTicks = 0, step = 0, failures = 0, waitSteps = 0;
    std::vector<juce::Image> diceFrames;

    /** Hoja con 10 fotogramas de la tirada del dado, de principio a fin. */
    void diceSheet()
    {
        if (diceFrames.empty())
            return;

        const int n = 10;
        const int w = diceFrames.front().getWidth(), h = diceFrames.front().getHeight();
        juce::Image sheet (juce::Image::ARGB, w * n, h, true);
        {
            juce::Graphics g (sheet);
            g.fillAll (bs::Palette::panel);
            for (int i = 0; i < n; ++i)
            {
                const auto& frame = diceFrames[(size_t) juce::jmin ((int) diceFrames.size() - 1, i * ((int) diceFrames.size() - 1) / (n - 1))];
                g.drawImageAt (frame, i * w, 0);
            }
        }

        juce::PNGImageFormat png;
        juce::FileOutputStream out (outDir.getChildFile ("14-dado-tirada.png"));
        if (out.openedOk()) { out.setPosition (0); out.truncate(); png.writeImageToStream (sheet, out); }
    }
    std::vector<std::tuple<double, int, float>> evolveStartSignature;
    bool tookRecordingShot = false;
    juce::String log;
};

/** Imprime el resumen. Sin "TODO CORRECTO" el programa sale con error: quien lo lanza (build_mac.sh) solo mira eso. */
static int printSummary (const juce::File& folder)
{
    const auto summary = folder.getChildFile ("resumen.txt").loadFileAsString();
    std::cout << summary;
    return summary.contains ("TODO CORRECTO") ? 0 : 1;
}

int main (int argc, char** argv)
{
    const OwnUserData ownData;   // nunca los datos de quien la pasa
    const KilledThreads killedThreads {};
    juce::ScopedJuceInitialiser_GUI juceInit;
    UICheck app;
    const auto part = argc > 2 ? juce::String (argv[2]) : juce::String();   // vista, soltar, memoria, toms, live, secciones, escenas, suelto o manual: solo esa parte
    if (part.isNotEmpty() && part != "vista" && part != "manual")
    {
        app.runAlone (part, juce::File (juce::String (argv[1])));
        return printSummary (juce::File (juce::String (argv[1])));
    }
    app.onlyLook = part == "vista";
    app.forManual = part == "manual";
    app.initialise (argc > 1 ? juce::String (argv[1]) : juce::String());

    // Bucle propio: audio simulado + mensajes (temporizadores del plugin y del editor).
    while (! app.finished)
    {
        app.tick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (15);
    }

    app.shutdown();
    return printSummary (juce::File (argc > 1 ? juce::String (argv[1]) : juce::String()));
}
