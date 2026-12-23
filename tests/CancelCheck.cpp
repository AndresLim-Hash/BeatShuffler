// Dejar a medias un analisis: al quitar el plugin, el DAW espera a que el hilo del analisis pare, asi que
// tiene que parar enseguida este donde este.
//
//   BeatShufflerCancelCheck [segundos de audio, por defecto 60] [ms permitidos, por defecto 500]
//
// 1. Un analisis entero (FAST y HQ) apuntando el rato mas largo que pasa sin preguntar si sigue haciendo
//    falta, y en que etapa: es lo que puede tardar en parar.
// 2. Cancelado en varios momentos: cuanto tarda de verdad, y que no devuelve golpes a medias.
// 3. Con la pregunta puesta y sin ella sale exactamente lo mismo.

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/AudioFileLoader.h"
#include "dsp/Cancellation.h"
#include "dsp/DrumAnalyzer.h"
#include "dsp/HitListener.h"
#include "dsp/StemSeparator.h"
#include "DrumSynth.h"
#include <iostream>

namespace
{
    int failures = 0;
    void report (bool ok, const juce::String& what)
    {
        failures += ok ? 0 : 1;
        std::cout << (ok ? "  [OK]    " : "  [FALLO] ") << what << std::endl;
    }

    double now()   { return juce::Time::getMillisecondCounterHiRes(); }

    constexpr double sr = drumsynth::sr, bpm = 120.0;

    bs::Recording makeRecording (double seconds)
    {
        const double beat = 60.0 / bpm;
        const int bars = juce::jmax (1, (int) std::lround (seconds / (4.0 * beat)));
        const int n = (int) std::llround (bars * 4 * beat * sr);
        std::vector<float> x ((size_t) n + (size_t) sr, 0.0f);
        drumsynth::Rng random (7);
        for (int eighth = 0; eighth < bars * 8; ++eighth)
        {
            const double t = eighth * beat / 2.0;
            const auto add = [&] (const std::vector<float>& hit, float gain)
            {
                const auto at = (size_t) std::llround (t * sr);
                for (size_t i = 0; i < hit.size() && at + i < x.size(); ++i)
                    x[at + i] += gain * hit[i];
            };
            if (eighth % 8 == 0 || eighth % 8 == 5)  add (drumsynth::kick (random), 0.8f);
            if (eighth % 4 == 2)                     add (drumsynth::snare (random), 0.6f);
            add (drumsynth::hat (random, false), eighth % 2 == 0 ? 0.35f : 0.25f);
        }
        bs::Recording r;
        r.audio = std::make_shared<juce::AudioBuffer<float>> (2, n);
        for (int ch = 0; ch < 2; ++ch)
            r.audio->copyFrom (ch, 0, x.data(), n);
        r.sampleRate = sr;
        r.bpm = bpm;
        r.bars = bars;
        return r;
    }

    bool same (const bs::AnalysisResult& a, const bs::AnalysisResult& b)
    {
        if (a.slices.size() != b.slices.size() || (a.layers == nullptr) != (b.layers == nullptr))
            return false;
        for (size_t i = 0; i < a.slices.size(); ++i)
            if (a.slices[i].start != b.slices[i].start || a.slices[i].cls != b.slices[i].cls || a.slices[i].layerStart != b.slices[i].layerStart
                || a.slices[i].velocity != b.slices[i].velocity)
                return false;
        if (a.layers == nullptr)
            return true;
        if (a.layers->getNumSamples() != b.layers->getNumSamples())
            return false;
        for (int ch = 0; ch < a.layers->getNumChannels(); ++ch)
            if (std::memcmp (a.layers->getReadPointer (ch), b.layers->getReadPointer (ch), sizeof (float) * (size_t) a.layers->getNumSamples()) != 0)
                return false;
        return true;
    }
}

int main (int argc, char** argv)
{
    const double seconds = argc > 1 ? juce::String (argv[1]).getDoubleValue() : 60.0;
    const double allowed = argc > 2 ? juce::String (argv[2]).getDoubleValue() : 500.0;
    report (bs::StemSeparator::isModelAvailable() && bs::HitListener::isAvailable(), "las redes estan junto al programa");

    const auto recording = makeRecording (seconds);
    std::cout << "  " << recording.audio->getNumSamples() / sr << " s de audio, " << std::thread::hardware_concurrency() << " hilos" << std::endl;

    // La primera vez se cargan las redes y la biblioteca de samples, de un tiron: se mide aparte
    {
        const double t0 = now();
        bs::AnalysisOptions options;
        options.separation = bs::SeparationMode::Fast;
        bs::DrumAnalyzer::analyze (makeRecording (2.0), options);
        std::cout << "  primera vez, dos segundos de audio: " << (int) (now() - t0) << " ms" << std::endl;
    }

    for (const auto mode : { bs::SeparationMode::Fast, bs::SeparationMode::HQ })
    {
        const auto name = bs::getSeparationName (mode);
        bs::AnalysisOptions options;
        options.separation = mode;

        // 1. El hueco mas largo entre dos preguntas
        juce::CriticalSection lock;
        juce::String stage = "inicio";
        struct Gap { double ms = 0.0, at = 0.0; juce::String stage; };
        std::vector<Gap> gaps;
        const double start = now();
        double last = start;
        const auto asked = [&]
        {
            const juce::ScopedLock sl (lock);
            const double t = now();
            if (t - last > 40.0)
                gaps.push_back ({ t - last, last - start, stage });
            last = t;
        };
        options.cancelled = [&] { asked(); return false; };
        options.progress = [&] (float, const juce::String& s)
        {
            asked();
            const juce::ScopedLock sl (lock);
            stage = s;
            return true;
        };
        const auto whole = bs::DrumAnalyzer::analyze (recording, options);
        asked();
        const double total = now() - start;
        std::sort (gaps.begin(), gaps.end(), [] (const Gap& a, const Gap& b) { return a.ms > b.ms; });
        std::cout << "  " << name << " entero: " << juce::String (total / 1000.0, 1) << " s, " << whole.slices.size() << " golpes. Ratos sin preguntar:" << std::endl;
        for (size_t i = 0; i < juce::jmin ((size_t) 8, gaps.size()); ++i)
            std::cout << "      " << juce::String ((int) gaps[i].ms) << " ms a los " << juce::String (gaps[i].at / 1000.0, 2) << " s (" << gaps[i].stage << ")" << std::endl;
        report (gaps.empty() || gaps.front().ms < allowed, name + ": pregunta como mucho cada " + juce::String (gaps.empty() ? 40 : (int) gaps.front().ms) + " ms");

        // 2. Cancelado de verdad
        double worst = 0.0;
        bool clean = true;
        constexpr int points = 8;
        for (int i = 0; i < points; ++i)
        {
            const double t0 = now(), stopAt = total * (i + 0.5) / points;
            bs::AnalysisOptions cut;
            cut.separation = mode;
            cut.cancelled = [&] { return now() - t0 > stopAt; };
            const auto result = bs::DrumAnalyzer::analyze (recording, cut);
            const double late = now() - t0 - stopAt;
            if (late < 0.0)
                continue;       // esta vez acabo antes
            worst = juce::jmax (worst, late);
            clean = clean && result.cancelled && result.slices.empty();
        }
        report (worst < allowed && clean, name + ": cancelado en " + juce::String (points) + " momentos para en " + juce::String ((int) worst) + " ms como mucho, sin golpes a medias");

        // 3. Preguntar no cambia el resultado
        bs::AnalysisOptions plain;
        plain.separation = mode;
        report (same (whole, bs::DrumAnalyzer::analyze (recording, plain)), name + ": preguntar no cambia el resultado");
    }

    std::cout << (failures == 0 ? "TODO CORRECTO" : juce::String (failures) + " FALLO(S)") << std::endl;
    return failures;
}
