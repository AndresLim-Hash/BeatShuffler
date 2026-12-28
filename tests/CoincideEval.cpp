// Que pasa con cada golpe segun lo que suena a la vez (kick solo, kick + hat, kick + caja + hat...).
// Con las pistas reales se sabe que sonaba en cada golpe: se mide si la red deja cada instrumento en
// su pista en esos milisegundos y si el analisis encuentra el golpe.
//
// Uso: BeatShufflerCoincideEval --stemgmd|--idmt|--carpeta <carpeta> [--max N] [--reparar 0|1] [--reconstruir 0|1]
//      [--oido 0|1] [--solo nombre,nombre...] [--sin nombre,nombre...] [--pistas carpeta] [--volcar archivo.txt]
//   --oido    el segundo detector (HitListener)
//   --pistas  guarda ahi las pistas de la red y las reutiliza: separar es casi todo el tiempo
//   --volcar  cada golpe real (R) y cada golpe encontrado (G), para analizarlos aparte

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/AudioFileLoader.h"
#include "dsp/CoincidenceRepair.h"
#include "dsp/DrumAnalyzer.h"
#include "dsp/StemSeparator.h"
#include <array>
#include <iostream>
#include <map>
#include <set>

using namespace bs;

namespace
{
    constexpr int K = 0, S = 1, H = 2, numTracked = 3;

    struct Item
    {
        juce::String name;
        juce::File mix;
        std::array<juce::Array<juce::File>, numTracked> parts;
        juce::Array<juce::File> others;     // toms y platos
        double bpm = 0.0;
    };

    juce::Array<Item> stemGmd (const juce::File& root)
    {
        juce::Array<Item> items;
        for (const auto& drummer : root.getChildFile ("StemGMD").getChildFile ("audio").findChildFiles (juce::File::findDirectories, false))
            for (const auto& kit : drummer.getChildFile ("eval_session").findChildFiles (juce::File::findDirectories, false))
            {
                auto grooves = kit.getChildFile ("kick").findChildFiles (juce::File::findFiles, false, "*.wav");
                grooves.sort();
                for (const auto& g : grooves)
                {
                    Item it;
                    it.name = kit.getFileName() + "/" + g.getFileNameWithoutExtension();
                    it.parts[K].add (kit.getChildFile ("kick").getChildFile (g.getFileName()));
                    it.parts[S].add (kit.getChildFile ("snare").getChildFile (g.getFileName()));
                    for (const char* p : { "hihat_closed", "hihat_open" })
                        if (auto f = kit.getChildFile (p).getChildFile (g.getFileName()); f.existsAsFile())
                            it.parts[H].add (f);
                    for (const char* p : { "hi_tom", "mid_tom", "low_tom", "crash_left", "ride" })
                        if (auto f = kit.getChildFile (p).getChildFile (g.getFileName()); f.existsAsFile())
                            it.others.add (f);
                    const auto tokens = juce::StringArray::fromTokens (g.getFileNameWithoutExtension(), "_", "");
                    for (int t = 1; t < tokens.size(); ++t)
                        if (tokens[t] == "beat" && tokens[t - 1].containsOnly ("0123456789"))
                            it.bpm = tokens[t - 1].getDoubleValue();
                    items.add (it);
                }
            }
        return items;
    }

    juce::Array<Item> idmt (const juce::File& audio)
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
            const std::array<const char*, numTracked> parts { "KD", "SD", "HH" };
            bool all = true;
            for (int g = 0; g < numTracked; ++g)
            {
                const auto f = audio.getChildFile (base + "#" + parts[(size_t) g] + ".wav");
                all = all && f.existsAsFile();
                it.parts[(size_t) g].add (f);
            }
            if (all)
                items.add (it);
        }
        return items;
    }

    /** Carpetas con kick.flac, snare.flac y hihat.flac; el tempo va en el nombre (00_124).
        Con mix.flac se separa esa mezcla real; sin el, la suma de las pistas. */
    juce::Array<Item> folder (const juce::File& root)
    {
        juce::Array<Item> items;
        auto dirs = root.findChildFiles (juce::File::findDirectories, false);
        dirs.sort();
        for (const auto& d : dirs)
        {
            Item it;
            it.name = d.getFileName();
            it.parts[K].add (d.getChildFile ("kick.flac"));
            it.parts[S].add (d.getChildFile ("snare.flac"));
            it.parts[H].add (d.getChildFile ("hihat.flac"));
            if (const auto toms = d.getChildFile ("toms.flac"); toms.existsAsFile())
                it.others.add (toms);
            if (const auto mix = d.getChildFile ("mix.flac"); mix.existsAsFile())
                it.mix = mix;
            it.bpm = it.name.fromLastOccurrenceOf ("_", false, false).getDoubleValue();
            items.add (it);
        }
        return items;
    }

    bool addTo (juce::AudioFormatManager& fm, const juce::File& f, std::vector<float>& mono, double& sr, juce::AudioBuffer<float>* stereo = nullptr)
    {
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
        if (r == nullptr)
            return false;
        sr = r->sampleRate;
        const int n = (int) r->lengthInSamples;
        juce::AudioBuffer<float> b ((int) r->numChannels, n);
        r->read (&b, 0, n, 0, true, true);
        if (mono.size() < (size_t) n)
            mono.resize ((size_t) n, 0.0f);
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < n; ++i)
                mono[(size_t) i] += b.getSample (ch, i) / (float) b.getNumChannels();
        if (stereo != nullptr)
        {
            if (stereo->getNumSamples() < n)
            {
                stereo->setSize (2, n, true, true);
            }
            for (int ch = 0; ch < 2; ++ch)
                stereo->addFrom (ch, 0, b, juce::jmin (ch, b.getNumChannels() - 1), 0, n);
        }
        return true;
    }

    /** Ataques de una pista: suben 9 dB y llegan a floor de su pico. En el kick la ventana tiene que
        cubrir un ciclo entero del grave: con 4 ms la onda misma parecia una lluvia de ataques. */
    std::vector<int> onsetsOf (const std::vector<float>& x, double sr, double winSeconds = 0.004, float floor = 0.016f, int gapFrames = 20)
    {
        const int hop = (int) (0.002 * sr), win = (int) (winSeconds * sr);
        const int back = juce::jmax (5, (int) (winSeconds / 0.002));
        const int frames = ((int) x.size() - win) / hop;
        std::vector<float> e ((size_t) juce::jmax (0, frames));
        float peak = 0.0f;
        for (int f = 0; f < frames; ++f)
        {
            double s = 0.0;
            for (int i = 0; i < win; ++i)
                s += (double) x[(size_t) (f * hop + i)] * x[(size_t) (f * hop + i)];
            e[(size_t) f] = (float) std::sqrt (s / win);
            peak = juce::jmax (peak, e[(size_t) f]);
        }
        std::vector<int> out;
        int last = -100000;
        for (int f = back; f < frames; ++f)
            if (e[(size_t) f] > peak * floor && e[(size_t) f] > e[(size_t) f - back] * 2.8f && f - last > gapFrames)
            {
                out.push_back (f * hop);
                last = f;
            }
        return out;
    }

    struct Cell
    {
        double e = 0.0, err = 0.0;             // energia real y error en la ventana
        double attackE = 0.0, attackErr = 0.0; // los primeros 8 ms
        double kept = 0.0;                     // parte de lo real que queda en su pista
        std::array<double, numTracked> inOther {};
        int hits = 0, found = 0;
        double level = 0.0, levelOff = 0.0;    // lo que suena en su carril frente al golpe real (dB)
        int levelHits = 0;
    };

    /** Las pistas de la red en un WAV de 12 canales en coma flotante. */
    bool readStems (juce::AudioFormatManager& fm, const juce::File& file, int numSamples, StemSeparator::Stems& stems)
    {
        if (! file.existsAsFile())
            return false;
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (file));
        if (r == nullptr || r->numChannels != 2 * StemSeparator::NumStems || r->lengthInSamples != numSamples)
            return false;
        juce::AudioBuffer<float> all (2 * StemSeparator::NumStems, numSamples);
        if (! r->read (all.getArrayOfWritePointers(), all.getNumChannels(), 0, numSamples))
            return false;
        for (int f = 0; f < StemSeparator::NumStems; ++f)
        {
            stems[(size_t) f] = std::make_shared<juce::AudioBuffer<float>> (2, numSamples);
            for (int ch = 0; ch < 2; ++ch)
                stems[(size_t) f]->copyFrom (ch, 0, all, 2 * f + ch, 0, numSamples);
        }
        return true;
    }

    void writeStems (const juce::File& file, double sr, const StemSeparator::Stems& stems)
    {
        if (file == juce::File() || ! file.getParentDirectory().createDirectory())
            return;
        file.deleteFile();
        juce::AudioBuffer<float> all (2 * StemSeparator::NumStems, stems[0]->getNumSamples());
        for (int f = 0; f < StemSeparator::NumStems; ++f)
            for (int ch = 0; ch < 2; ++ch)
                if (stems[(size_t) f] != nullptr) all.copyFrom (2 * f + ch, 0, *stems[(size_t) f], ch, 0, all.getNumSamples());
                else all.clear (2 * f + ch, 0, all.getNumSamples());
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        juce::WavAudioFormat wav;
        if (auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (all.getNumChannels()).withBitsPerSample (32)
                                                           .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint)))
            writer->writeFromAudioSampleBuffer (all, 0, all.getNumSamples());
    }

    double db (double a, double b) { return 10.0 * std::log10 ((a + 1.0e-12) / (b + 1.0e-12)); }
}

int main (int argc, char* argv[])
{
    if (argc < 3)
    {
        std::cout << "Uso: BeatShufflerCoincideEval --stemgmd|--idmt <carpeta> [--max N]\n";
        return 1;
    }

    const juce::String mode (argv[1]);
    const juce::File root (argv[2]);
    int maxItems = 24;
    bool repair = true, rebuild = true, detail = false, listen = true;
    juce::StringArray only, except;
    juce::File stemCache, dumpFile;
    for (int i = 3; i + 1 < argc; i += 2)
    {
        if (juce::String (argv[i]) == "--max")
            maxItems = juce::String (argv[i + 1]).getIntValue();
        else if (juce::String (argv[i]) == "--reparar")
            repair = juce::String (argv[i + 1]).getIntValue() != 0;
        else if (juce::String (argv[i]) == "--detalle")
            detail = juce::String (argv[i + 1]).getIntValue() != 0;
        else if (juce::String (argv[i]) == "--oido")
            listen = juce::String (argv[i + 1]).getIntValue() != 0;
        else if (juce::String (argv[i]) == "--solo")
            only.addTokens (juce::String (argv[i + 1]), ",", "");
        else if (juce::String (argv[i]) == "--sin")
            except.addTokens (juce::String (argv[i + 1]), ",", "");
        else if (juce::String (argv[i]) == "--pistas")
            stemCache = juce::File (juce::String (argv[i + 1]));
        else if (juce::String (argv[i]) == "--volcar")
            dumpFile = juce::File (juce::String (argv[i + 1]));
        else if (juce::String (argv[i]) == "--reconstruir")
            rebuild = juce::String (argv[i + 1]).getIntValue() != 0;
    }

    auto all = mode == "--stemgmd" ? stemGmd (root) : mode == "--carpeta" ? folder (root) : idmt (root);
    const auto named = [] (const juce::StringArray& list, const Item& it)
    {
        return std::any_of (list.begin(), list.end(), [&] (const juce::String& n) { return it.name.startsWith (n); });
    };
    for (int i = all.size(); --i >= 0;)
        if ((! only.isEmpty() && ! named (only, all.getReference (i))) || named (except, all.getReference (i)))
            all.remove (i);
    juce::Array<Item> items;
    for (int i = 0; i < maxItems && i < all.size(); ++i)
        items.add (all[(int) ((juce::int64) i * all.size() / juce::jmin (maxItems, all.size()))]);

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    // grupo (mascara de K, S, H) -> instrumento -> celda
    std::map<int, std::array<Cell, numTracked>> table;
    const std::array<StemSeparator::Stem, numTracked> stemOf { StemSeparator::Kick, StemSeparator::Snare, StemSeparator::HiHat };

    int done = 0;
    std::array<int, numTracked> laneHits {}, falseHits {};
    for (const auto& it : items)
    {
        double sr = 44100.0;
        std::array<std::vector<float>, numTracked> truth;
        std::vector<float> rest;
        juce::AudioBuffer<float> mix (2, 0);
        std::vector<float> scratch;

        for (int g = 0; g < numTracked; ++g)
            for (const auto& f : it.parts[(size_t) g])
                addTo (fm, f, truth[(size_t) g], sr, it.mix.existsAsFile() ? nullptr : &mix);
        for (const auto& f : it.others)
            addTo (fm, f, rest, sr, it.mix.existsAsFile() ? nullptr : &mix);
        if (it.mix.existsAsFile())
            addTo (fm, it.mix, scratch, sr, &mix);

        const int n = mix.getNumSamples();
        if (n <= 0)
            continue;
        for (auto& t : truth)
            t.resize ((size_t) n, 0.0f);
        rest.resize ((size_t) n, 0.0f);

        StemSeparator::Stems stems;
        const auto cached = stemCache == juce::File() ? juce::File() : stemCache.getChildFile (juce::File::createLegalFileName (it.name.replaceCharacter ('/', '_')) + ".wav");
        if (! readStems (fm, cached, n, stems))
        {
            if (! StemSeparator::separate (mix, sr, stems))
                continue;
            writeStems (cached, sr, stems);
        }

        const double tempo = it.bpm > 0.0 ? it.bpm : AudioFileLoader::estimateTempo (mix, sr, 120.0);
        const auto rawStems = stems;
        if (repair)
            stems = CoincidenceRepair::repaired (stems, sr, tempo, 4.0);

        std::array<std::vector<float>, numTracked> est;
        for (int g = 0; g < numTracked; ++g)
        {
            est[(size_t) g].assign ((size_t) n, 0.0f);
            const auto& b = *stems[(size_t) stemOf[(size_t) g]];
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                for (int i = 0; i < n && i < b.getNumSamples(); ++i)
                    est[(size_t) g][(size_t) i] += b.getSample (ch, i) / (float) b.getNumChannels();
        }

        // El analisis HQ con esas mismas pistas: que golpes encuentra
        Recording rec;
        rec.audio = std::make_shared<juce::AudioBuffer<float>> (mix);
        rec.sampleRate = sr;
        const double bpm = tempo > 0.0 ? tempo : 120.0;
        rec.bpm = bpm;
        rec.bars = juce::jmax (1, (int) std::llround (n / sr / (240.0 / bpm)));
        rec.bpm = 240.0 * rec.bars * sr / n;
        AnalysisOptions options;
        options.separation = SeparationMode::HQ;
        options.knownStems = rawStems;
        options.repairCoincidences = repair;
        options.rebuildCoincidences = rebuild;
        options.secondEar = listen;
        AnalysisTrace trace;
        if (dumpFile != juce::File())
            options.trace = &trace;
        const auto result = DrumAnalyzer::analyze (rec, options);

        const auto groupOf = [] (DrumClass c)
        {
            return c == DrumClass::Kick ? K : c == DrumClass::Snare || c == DrumClass::Clap || c == DrumClass::Rim ? S
                 : c == DrumClass::ClosedHat || c == DrumClass::OpenHat ? H : -1;
        };

        // Golpes reales agrupados por lo que suena a la vez (15 ms); nada de toms ni platos cerca
        std::vector<std::pair<int, int>> onsets;
        for (int g = 0; g < numTracked; ++g)
            for (int at : g == K ? onsetsOf (truth[(size_t) g], sr, 0.02, 0.06f, 40) : onsetsOf (truth[(size_t) g], sr))
                onsets.push_back ({ g == K ? juce::jmax (0, at + (int) (0.016 * sr)) : at, g });
        std::sort (onsets.begin(), onsets.end());
        const auto others = onsetsOf (rest, sr);

        if (dumpFile != juce::File())
        {
            juce::String text;
            text << "I " << it.name << " " << n / sr << "\n";
            for (const auto& o : onsets)
                text << "R " << o.first / sr << " " << o.second << "\n";
            for (const auto o : others)
                text << "O " << o / sr << "\n";
            for (const auto& s : result.slices)
                text << "G " << (double) (s.start + s.attack) / sr << " " << getClassName (s.cls).replaceCharacter (' ', '_') << " " << groupOf (s.cls) << " "
                     << s.confidence << " " << (int) s.isLayer() << " " << s.velocity << " " << (int) (s.rebuiltFrom >= 0) << " " << s.electronic << "\n";
            for (const auto& t : trace.slices)
                text << "T " << (double) (t.start + t.attack) / sr << " " << t.scores[(size_t) DrumClass::ClosedHat] + t.scores[(size_t) DrumClass::OpenHat] << " "
                     << t.scores[(size_t) DrumClass::Ride] << " " << t.scores[(size_t) DrumClass::Crash] << " " << t.scores[(size_t) DrumClass::Snare] << " " << t.scores[(size_t) DrumClass::Tom] << "\n";
            dumpFile.appendText (text);
        }
        const int near = (int) (0.015 * sr), window = (int) (0.05 * sr), attack = (int) (0.008 * sr), lead = (int) (0.002 * sr);

        for (size_t i = 0; i < onsets.size();)
        {
            size_t j = i;
            int mask = 0;
            const int t0 = onsets[i].first;
            while (j < onsets.size() && onsets[j].first - t0 <= near)
                mask |= 1 << onsets[j++].second;

            const bool clean = std::none_of (others.begin(), others.end(), [&] (int o) { return std::abs (o - t0) < window; })
                            && (j >= onsets.size() || onsets[j].first - t0 > window)
                            && (i == 0 || t0 - onsets[i - 1].first > (int) (0.03 * sr));

            if (clean && t0 + window < n && t0 > lead)
            {
                auto& row = table[mask];
                for (size_t k = i; k < j; ++k)
                {
                    const int g = onsets[k].second;
                    const int at = onsets[k].first;
                    auto& c = row[(size_t) g];
                    ++c.hits;

                    double e = 0.0, cross = 0.0;
                    std::array<double, numTracked> crossOther {};
                    for (int s = at - lead; s < at + window && s < n; ++s)
                    {
                        const double t = truth[(size_t) g][(size_t) s], x = est[(size_t) g][(size_t) s];
                        e += t * t;
                        c.err += (x - t) * (x - t);
                        cross += t * x;
                        for (int o = 0; o < numTracked; ++o)
                            crossOther[(size_t) o] += t * est[(size_t) o][(size_t) s];
                        if (s < at + attack)
                        {
                            c.attackE += t * t;
                            c.attackErr += (x - t) * (x - t);
                        }
                    }
                    c.e += e;
                    if (e > 0.0)
                    {
                        c.kept += cross / e;
                        for (int o = 0; o < numTracked; ++o)
                            c.inOther[(size_t) o] += crossOther[(size_t) o] / e;
                    }

                    for (const auto& s : result.slices)
                        if (groupOf (s.cls) == g && std::abs ((int) (s.start + s.attack) - at) < (int) (0.03 * sr))
                        {
                            ++c.found;

                            // Lo que suena ese golpe en su carril frente al golpe real
                            const auto* audio = s.isLayer() ? result.layers.get() : rec.audio.get();
                            const int span = (int) (0.03 * sr);
                            const auto from = (s.cleanStart >= 0 ? s.cleanStart : s.audioStart()) + s.attack;
                            double heard = 0.0, real = 0.0;
                            if (audio != nullptr && from + span < audio->getNumSamples() && at + span < n)
                            {
                                for (int k = 0; k < span; ++k)
                                {
                                    double v = 0.0;
                                    for (int ch = 0; ch < audio->getNumChannels(); ++ch)
                                        v += audio->getSample (ch, (int) from + k) / audio->getNumChannels();
                                    heard += v * v;
                                    real += (double) truth[(size_t) g][(size_t) (at + k)] * truth[(size_t) g][(size_t) (at + k)];
                                }
                                const double level = 10.0 * std::log10 ((heard + 1.0e-12) / (real + 1.0e-12));
                                c.level += level;
                                c.levelOff += std::abs (level);
                                ++c.levelHits;
                            }
                            break;
                        }
                }
            }
            i = j;
        }

        // Golpes del carril que no tienen detras un golpe real de ese instrumento
        std::array<int, numTracked> itemHits {}, itemFalse {};
        for (const auto& sl : result.slices)
        {
            const int g = groupOf (sl.cls);
            if (g < 0 || sl.generated)
                continue;
            const int at = (int) (sl.start + sl.attack);
            bool real = false;
            for (const auto& o : onsets)
                real = real || (o.second == g && std::abs (o.first - at) < (int) (0.03 * sr));
            ++laneHits[(size_t) g];
            falseHits[(size_t) g] += real ? 0 : 1;
            ++itemHits[(size_t) g];
            itemFalse[(size_t) g] += real ? 0 : 1;

            // Que hay de verdad donde el carril dice que hay un golpe
            if (! real && detail)
            {
                juce::String near;
                for (const auto& o : onsets)
                    if (std::abs (o.first - at) < (int) (0.03 * sr))
                        near << (o.second == K ? "K" : o.second == S ? "S" : "H");
                std::array<double, numTracked> stemLevel {};
                for (int k = 0; k < numTracked; ++k)
                    for (int i = at; i < juce::jmin (n, at + (int) (0.03 * sr)); ++i)
                        stemLevel[(size_t) k] += (double) est[(size_t) k][(size_t) i] * est[(size_t) k][(size_t) i];
                std::cout << "  FALSO " << it.name << " " << getClassName (sl.cls) << " en " << juce::String ((double) at / sr, 3) << " s, reales cerca: " << near
                          << ", capa " << (int) sl.isLayer() << ", confianza " << sl.confidence << ", pista K/S/H "
                          << juce::String (10.0 * std::log10 (stemLevel[K] + 1.0e-9), 0) << " " << juce::String (10.0 * std::log10 (stemLevel[S] + 1.0e-9), 0) << " "
                          << juce::String (10.0 * std::log10 (stemLevel[H] + 1.0e-9), 0) << std::endl;
            }
        }
        std::cout << "  " << it.name << ": falsos kick " << itemFalse[K] << "/" << itemHits[K] << ", caja " << itemFalse[S] << "/" << itemHits[S] << ", hat " << itemFalse[H] << "/" << itemHits[H] << std::endl;

        std::cout << ++done << "/" << items.size() << " " << it.name << std::endl;
    }

    std::cout << "Golpes falsos en el carril: kick " << falseHits[K] << " de " << laneHits[K] << ", caja " << falseHits[S] << " de " << laneHits[S]
              << ", hat " << falseHits[H] << " de " << laneHits[H] << std::endl;

    const auto nameOf = [] (int mask)
    {
        juce::StringArray p;
        if (mask & 1) p.add ("kick");
        if (mask & 2) p.add ("caja");
        if (mask & 4) p.add ("hat");
        return p.joinIntoString (" + ");
    };
    const std::array<const char*, numTracked> names { "kick", "caja", "hat" };

    std::cout << "\n| Suenan a la vez | Instrumento | Golpes | SDR 50 ms (dB) | SDR ataque 8 ms (dB) | Queda en su pista | En kick | En caja | En hat | Golpe encontrado | Nivel en su carril (dB) | Error de nivel (dB) |\n|---|---|---|---|---|---|---|---|---|---|---|---|\n";
    for (const int mask : { 1, 2, 4, 5, 6, 3, 7 })
        for (int g = 0; g < numTracked; ++g)
        {
            const auto& c = table[mask][(size_t) g];
            if (c.hits == 0)
                continue;
            std::cout << "| " << nameOf (mask) << " | " << names[(size_t) g] << " | " << c.hits
                      << " | " << juce::String (db (c.e, c.err), 1) << " | " << juce::String (db (c.attackE, c.attackErr), 1)
                      << " | " << juce::String (100.0 * c.kept / c.hits, 0) << " %";
            for (int o = 0; o < numTracked; ++o)
                std::cout << " | " << juce::String (100.0 * c.inOther[(size_t) o] / c.hits, 0) << " %";
            std::cout << " | " << juce::String (100.0 * c.found / c.hits, 0) << " %"
                      << " | " << juce::String (c.level / juce::jmax (1, c.levelHits), 1) << " | " << juce::String (c.levelOff / juce::jmax (1, c.levelHits), 1) << " |\n";
        }
    return 0;
}
