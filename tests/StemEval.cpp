/*
    Calidad de los stems con la verdad exacta en bateria tocada:
      - StemGMD, sesion de evaluacion (Mezza et al., 2024, CC BY 4.0): interpretaciones del Groove
        MIDI Dataset con 10 kits acusticos y cada pieza en su pista (kick, caja, toms, hats, platos);
        la mezcla es la suma de las pistas.
      - IDMT-SMT-Drums (Fraunhofer IDMT, CC BY-NC-ND 4.0, solo para medir): loops de kick, caja y
        hat (acustica, samples y sintetizadores) con sus pistas separadas (#KD, #SD, #HH).

    Para cada grabacion se separa como el plugin y se compara cada grupo (kick, caja, hat, tom,
    platos) con su pista real: SDR en toda la grabacion (dB, mas es mejor), sumando energias de
    todas las grabaciones. Metodos: recortes (antes de los stems continuos), stems continuos del
    plugin en FAST y en HQ, y la red HQ (HTDemucs propia o LarsNet) con sus pistas tal cual.

    Uso: BeatShufflerStemEval --stemgmd <carpeta con StemGMD/audio> <salida.md> [--max N] [--larsnet 0|1] [--motor demucs|larsnet] [--fs Hz]
         BeatShufflerStemEval --idmt <carpeta audio de IDMT-SMT-Drums> <salida.md> [--max N] [--larsnet 0|1] [--motor demucs|larsnet] [--fs Hz]
         BeatShufflerStemEval --carpeta <carpeta prueba5 de ingerir.py> <salida.md> [...]   (cada subcarpeta: kick, snare, hihat, toms, cymbals .flac)
         --fs: pasa todo el audio a esa frecuencia antes de analizarlo, como en una sesion del DAW a esa frecuencia.
*/

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/DrumAnalyzer.h"
#include "dsp/StemSeparator.h"
#include "export/Exporter.h"
#include "model/Pattern.h"
#include <array>
#include <iostream>
#include <set>

using namespace bs;

namespace
{
    constexpr int numGroups = 5;
    const char* groupNames[numGroups] = { "Kick", "Caja", "Hat", "Tom", "Platos" };

    int groupOf (DrumClass c)
    {
        switch (c)
        {
            case DrumClass::Kick: return 0;
            case DrumClass::Snare: case DrumClass::Clap: case DrumClass::Rim: return 1;
            case DrumClass::ClosedHat: case DrumClass::OpenHat: case DrumClass::Shaker: return 2;
            case DrumClass::Tom: return 3;
            case DrumClass::Ride: case DrumClass::Crash: return 4;
            default: return -1;   // percusion: no tiene pista real con la que compararla
        }
    }

    struct Item
    {
        juce::String name;
        juce::File mix;                                        // vacio: la mezcla es la suma de las pistas
        std::array<juce::Array<juce::File>, numGroups> parts;  // pistas reales de cada grupo
        double bpm = 0.0;                                      // 0: sin tempo (un solo compas que dura todo)
    };

    struct Acc
    {
        std::array<double, numGroups> e {}, err {};
        double sumErr = 0.0, mixE = 0.0, seconds = 0.0;
        int items = 0;
    };

    double forcedRate = 0.0;   // --fs

    std::unique_ptr<juce::AudioBuffer<float>> load (juce::AudioFormatManager& fm, const juce::File& f, double& sr)
    {
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
        if (r == nullptr)
            return nullptr;
        sr = r->sampleRate;
        auto b = std::make_unique<juce::AudioBuffer<float>> ((int) r->numChannels, (int) r->lengthInSamples);
        r->read (b.get(), 0, (int) r->lengthInSamples, 0, true, true);

        if (forcedRate > 0.0 && std::abs (forcedRate - sr) > 0.5)
        {
            std::vector<std::vector<float>> channels;
            for (int ch = 0; ch < b->getNumChannels(); ++ch)
                channels.push_back (StemSeparator::resampled (b->getReadPointer (ch), b->getNumSamples(), sr, forcedRate));
            b->setSize (b->getNumChannels(), (int) channels[0].size());
            for (int ch = 0; ch < b->getNumChannels(); ++ch)
                b->copyFrom (ch, 0, channels[(size_t) ch].data(), b->getNumSamples());
            sr = forcedRate;
        }
        return b;
    }

    std::vector<float> monoOf (const juce::AudioBuffer<float>& b, int n)
    {
        std::vector<float> m ((size_t) n, 0.0f);
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < n && i < b.getNumSamples(); ++i)
                m[(size_t) i] += b.getSample (ch, i) / (float) b.getNumChannels();
        return m;
    }

    double db (double a, double b) { return 10.0 * std::log10 ((a + 1.0e-12) / (b + 1.0e-12)); }

    void evaluate (Acc& a, const std::array<std::vector<float>, numGroups>& est, const std::array<std::vector<float>, numGroups>& truth,
                   const std::vector<float>& mix, const std::vector<float>& rest)
    {
        for (int g = 0; g < numGroups; ++g)
        {
            double e = 0.0, d = 0.0;
            for (size_t i = 0; i < mix.size(); ++i)
            {
                e += (double) truth[(size_t) g][i] * truth[(size_t) g][i];
                const double x = est[(size_t) g][i] - truth[(size_t) g][i];
                d += x * x;
            }
            if (e > 1.0e-6) { a.e[(size_t) g] += e; a.err[(size_t) g] += d; }
        }
        for (size_t i = 0; i < mix.size(); ++i)
        {
            double s = rest[i] - mix[i];
            for (const auto& g : est) s += g[i];
            a.sumErr += s * s;
            a.mixE += (double) mix[i] * mix[i];
        }
        ++a.items;
    }

    juce::Array<Item> stemGmdItems (const juce::File& root)
    {
        // <root>/StemGMD/audio/<drummer>/eval_session/<kit>/<pieza>/<groove>.wav
        const std::pair<const char*, int> pieces[] = { { "kick", 0 }, { "snare", 1 }, { "hihat_closed", 2 }, { "hihat_open", 2 }, { "hi_tom", 3 },
                                                       { "mid_tom", 3 }, { "low_tom", 3 }, { "crash_left", 4 }, { "ride", 4 } };
        juce::Array<Item> items;
        auto audio = root.getChildFile ("StemGMD").getChildFile ("audio");
        for (const auto& drummer : audio.findChildFiles (juce::File::findDirectories, false))
            for (const auto& kit : drummer.getChildFile ("eval_session").findChildFiles (juce::File::findDirectories, false))
            {
                auto grooves = kit.getChildFile ("kick").findChildFiles (juce::File::findFiles, false, "*.wav");
                grooves.sort();
                for (const auto& g : grooves)
                {
                    Item it;
                    it.name = drummer.getFileName() + "/" + kit.getFileName() + "/" + g.getFileNameWithoutExtension();
                    for (const auto& [p, grp] : pieces)
                        if (auto f = kit.getChildFile (p).getChildFile (g.getFileName()); f.existsAsFile())
                            it.parts[(size_t) grp].add (f);
                    // "1_funk-groove1_138_beat_4-4": el tempo es el numero antes de "beat"/"fill"
                    const auto tokens = juce::StringArray::fromTokens (g.getFileNameWithoutExtension(), "_", "");
                    for (int t = 1; t < tokens.size(); ++t)
                        if ((tokens[t] == "beat" || tokens[t] == "fill") && tokens[t - 1].containsOnly ("0123456789"))
                            it.bpm = tokens[t - 1].getDoubleValue();
                    items.add (it);
                }
            }
        return items;
    }

    juce::Array<Item> folderItems (const juce::File& root)
    {
        // <root>/<nombre>/{kick,snare,hihat,toms,cymbals}.flac (ingerir.py)
        const char* stems[numGroups] = { "kick", "snare", "hihat", "toms", "cymbals" };
        juce::Array<Item> items;
        auto folders = root.findChildFiles (juce::File::findDirectories, false);
        folders.sort();
        for (const auto& d : folders)
        {
            Item it;
            it.name = d.getFileName();
            for (int g = 0; g < numGroups; ++g)
                if (auto f = d.getChildFile (juce::String (stems[g]) + ".flac"); f.existsAsFile())
                    it.parts[(size_t) g].add (f);
            items.add (it);
        }
        return items;
    }

    juce::Array<Item> idmtItems (const juce::File& audio)
    {
        juce::Array<Item> items;
        auto mixes = audio.findChildFiles (juce::File::findFiles, false, "*#MIX.wav");
        mixes.sort();
        for (const auto& m : mixes)
        {
            const auto base = m.getFileNameWithoutExtension().upToFirstOccurrenceOf ("#", false, false);
            Item it;
            it.name = base;
            it.mix = m;
            const std::pair<const char*, int> parts[] = { { "KD", 0 }, { "SD", 1 }, { "HH", 2 } };
            bool all = true;
            for (const auto& [p, g] : parts)
            {
                const auto f = audio.getChildFile (base + "#" + p + ".wav");
                all = all && f.existsAsFile();
                it.parts[(size_t) g].add (f);
            }
            if (all)   // solo los loops con pistas separadas (TechnoDrum02 y WaveDrum02)
                items.add (it);
        }
        return items;
    }
}

int main (int argc, char* argv[])
{
    if (argc < 4)
    {
        std::cout << "Uso: BeatShufflerStemEval --stemgmd|--idmt <carpeta> <salida.md> [--max N] [--larsnet 0|1] [--motor demucs|larsnet]\n";
        return 1;
    }
    const juce::String mode (argv[1]);
    const juce::File folder { juce::String (argv[2]) }, out { juce::String (argv[3]) };
    int maxItems = 0;
    bool withLarsNet = true;
    for (int i = 4; i + 1 < argc; i += 2)
    {
        const juce::String k (argv[i]), v (argv[i + 1]);
        if (k == "--max") maxItems = v.getIntValue();
        else if (k == "--larsnet") withLarsNet = v.getIntValue() != 0;
        else if (k == "--motor") StemSeparator::setEngine (v == "larsnet" ? StemSeparator::Engine::LarsNet : StemSeparator::Engine::Demucs);
        else if (k == "--fs") forcedRate = v.getDoubleValue();
    }

    auto items = mode == "--stemgmd" ? stemGmdItems (folder) : mode == "--carpeta" ? folderItems (folder) : idmtItems (folder);
    if (maxItems > 0 && items.size() > maxItems)
    {
        // repartidos por toda la lista (todos los kits y baterias)
        juce::Array<Item> picked;
        for (int k = 0; k < maxItems; ++k)
            picked.add (items[(int) ((double) k * items.size() / maxItems)]);
        items = picked;
    }
    std::cout << items.size() << " grabaciones\n";

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    Acc before, now, nowHq, larsnet;

    for (const auto& it : items)
    {
        double sr = 44100.0;
        std::array<std::unique_ptr<juce::AudioBuffer<float>>, numGroups> partAudio;
        int n = 0, channels = 1;
        std::vector<std::unique_ptr<juce::AudioBuffer<float>>> loaded;
        std::array<std::vector<int>, numGroups> partIndex;
        for (int g = 0; g < numGroups; ++g)
            for (const auto& f : it.parts[(size_t) g])
                if (auto b = load (fm, f, sr))
                {
                    n = juce::jmax (n, b->getNumSamples());
                    channels = juce::jmax (channels, b->getNumChannels());
                    partIndex[(size_t) g].push_back ((int) loaded.size());
                    loaded.push_back (std::move (b));
                }
        std::unique_ptr<juce::AudioBuffer<float>> mixFile;
        if (it.mix.existsAsFile())
            if ((mixFile = load (fm, it.mix, sr)) != nullptr)
            {
                n = mixFile->getNumSamples();
                channels = mixFile->getNumChannels();
            }
        if (n <= 0)
            continue;

        // Con tempo: compases enteros (el plugin graba compases); sin tempo, un compas que lo ocupa todo
        Recording rec;
        rec.sampleRate = sr;
        if (it.bpm > 0.0)
        {
            rec.bpm = it.bpm;
            rec.bars = juce::jmax (1, (int) std::floor ((double) n / (sr * 240.0 / it.bpm)));
            n = juce::jmin (n, (int) std::llround (rec.lengthInQuarters() * rec.samplesPerQuarter()));
        }
        else
        {
            rec.bars = 1;
            rec.bpm = 240.0 * sr / n;
        }

        auto mixBuf = std::make_shared<juce::AudioBuffer<float>> (channels, n);
        mixBuf->clear();
        std::array<std::vector<float>, numGroups> truth;
        for (int g = 0; g < numGroups; ++g)
        {
            truth[(size_t) g].assign ((size_t) n, 0.0f);
            for (int idx : partIndex[(size_t) g])
            {
                const auto& b = *loaded[(size_t) idx];
                const auto m = monoOf (b, n);
                for (int i = 0; i < n; ++i) truth[(size_t) g][(size_t) i] += m[(size_t) i];
                if (mixFile == nullptr)
                    for (int ch = 0; ch < channels; ++ch)
                        mixBuf->addFrom (ch, 0, b, juce::jmin (ch, b.getNumChannels() - 1), 0, juce::jmin (n, b.getNumSamples()));
            }
        }
        if (mixFile != nullptr)
            for (int ch = 0; ch < channels; ++ch)
                mixBuf->copyFrom (ch, 0, *mixFile, ch, 0, n);
        rec.audio = mixBuf;
        const auto mix = monoOf (*mixBuf, n);

        auto pluginStems = [&] (bool continuous, Acc& acc, SeparationMode mode)
        {
            AnalysisOptions o;
            o.separation = mode;
            o.continuousStems = continuous;
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            const auto res = DrumAnalyzer::analyze (rec, o);
            acc.seconds += (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
            Session s;
            s.recording = rec;
            s.recording.layers = res.layers;
            s.slices = res.slices;
            s.pattern = PatternOps::makeOriginal (s.recording, s.slices);
            std::array<std::vector<float>, numGroups> est;
            for (auto& e : est) e.assign ((size_t) n, 0.0f);
            std::vector<float> rest ((size_t) n, 0.0f);   // percusion sin pista real: cuenta para la suma
            std::set<int> present;
            for (const auto& sl : res.slices) present.insert ((int) sl.cls);
            for (int c : present)
            {
                const auto m = monoOf (Exporter::render (s, Groove {}, c), n);
                auto& dst = groupOf ((DrumClass) c) >= 0 ? est[(size_t) groupOf ((DrumClass) c)] : rest;
                for (int i = 0; i < n; ++i) dst[(size_t) i] += m[(size_t) i];
            }
            evaluate (acc, est, truth, mix, rest);
        };
        pluginStems (false, before, SeparationMode::Fast);
        pluginStems (true, now, SeparationMode::Fast);
        if (withLarsNet && StemSeparator::isModelAvailable())
            pluginStems (true, nowHq, SeparationMode::HQ);

        if (withLarsNet)
        {
            StemSeparator::Stems stems;
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            if (StemSeparator::separate (*mixBuf, sr, stems))
            {
                larsnet.seconds += (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
                const int groupOfStem[] = { 0, 1, 3, 2, 4 };   // Kick, Snare, Toms, HiHat, Cymbals
                std::array<std::vector<float>, numGroups> est;
                for (auto& e : est) e.assign ((size_t) n, 0.0f);
                for (int k = 0; k < StemSeparator::NumStems; ++k)
                    if (stems[(size_t) k] != nullptr)
                    {
                        const auto m = monoOf (*stems[(size_t) k], n);
                        for (int i = 0; i < n; ++i) est[(size_t) groupOfStem[k]][(size_t) i] += m[(size_t) i];
                    }
                evaluate (larsnet, est, truth, mix, std::vector<float> ((size_t) n, 0.0f));
            }
        }
        std::cout << "  " << it.name << std::endl;
    }

    juce::String md;
    md << "## " << (mode == "--stemgmd" ? "StemGMD, sesion de evaluacion" : mode == "--carpeta" ? "Carpeta de prueba del usuario" : "IDMT-SMT-Drums (loops con pistas separadas)") << " (" << before.items << " grabaciones)\n\n"
       << "SDR de cada stem frente a su pista real, en toda la grabacion (dB, mas es mejor). Suma: los stems juntos frente a la mezcla.\n\n"
       << "| Metodo | Kick | Caja | Hat | Tom | Platos | Suma | Analisis (s por grabacion) |\n|---|---|---|---|---|---|---|---|\n";
    auto row = [&] (const juce::String& name, const Acc& a)
    {
        if (a.items == 0) return;
        md << "| " << name << " | ";
        for (int g = 0; g < numGroups; ++g)
            md << (a.e[(size_t) g] > 0.0 ? juce::String (db (a.e[(size_t) g], a.err[(size_t) g]), 1) : juce::String ("-")) << " | ";
        md << juce::String (db (a.sumErr, a.mixE), 1) << " dB | " << juce::String (a.seconds / a.items, 1) << " |\n";
    };
    row ("Recortes (antes)", before);
    row ("Stems continuos (hoy, FAST)", now);
    row (juce::String ("Stems continuos HQ (") + StemSeparator::getEngineName (StemSeparator::activeEngine()) + ")", nowHq);
    row (juce::String ("Red HQ: ") + StemSeparator::getEngineName (StemSeparator::activeEngine()) + " (sus pistas tal cual)", larsnet);
    out.replaceWithText (md);
    std::cout << md;
    return 0;
}
