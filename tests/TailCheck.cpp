// Lo que suena en la cola de un golpe y no es suyo. Con las pistas reales se sabe donde ataca cada instrumento:
// se mide, en el audio de cada golpe tal como suena en su carril, lo que hay de mas cuando ataca otro
// instrumento, y si el golpe se pasa del ataque siguiente de su propio instrumento.
//
// Uso: BeatShufflerTailCheck <carpeta con carpetas de kick.flac, snare.flac, hihat.flac> [--max N] [--detalle 1]

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/AudioFileLoader.h"
#include "dsp/DrumAnalyzer.h"
#include <array>
#include <iostream>
#include <map>

using namespace bs;

namespace
{
    constexpr int K = 0, S = 1, H = 2, numTracked = 3;
    const std::array<const char*, numTracked> trackFile { "kick.flac", "snare.flac", "hihat.flac" };
    const std::array<const char*, numTracked> trackName { "kick", "caja", "hat" };

    int groupOf (DrumClass c)
    {
        return c == DrumClass::Kick ? K : c == DrumClass::Snare || c == DrumClass::Clap || c == DrumClass::Rim ? S
             : c == DrumClass::ClosedHat || c == DrumClass::OpenHat ? H : -1;
    }

    /** Ataques de una pista: la energia sube 9 dB en 10 ms y pasa del 1,6 % del pico. */
    std::vector<int> onsetsOf (const std::vector<float>& x, double sr)
    {
        const int hop = (int) (0.002 * sr), win = (int) (0.012 * sr), back = 6;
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
            if (e[(size_t) f] > peak * 0.016f && e[(size_t) f] > e[(size_t) f - back] * 2.8f && f - last > 20)
            {
                // Muestra exacta: hacia atras desde el maximo cercano, hasta donde apenas sale del silencio previo
                const int from = f * hop, to = juce::jmin ((int) x.size(), from + win + (int) (0.01 * sr));
                float top = 0.0f;
                int at = from;
                for (int i = from; i < to; ++i)
                    if (std::abs (x[(size_t) i]) > top)
                    {
                        top = std::abs (x[(size_t) i]);
                        at = i;
                    }
                while (at > juce::jmax (0, from - win) && std::abs (x[(size_t) at]) > 0.02f * top)
                {
                    // Un cruce por cero no es el principio: tiene que haber 1 ms casi en silencio
                    float before = 0.0f;
                    for (int i = juce::jmax (0, at - (int) (0.001 * sr)); i < at; ++i)
                        before = juce::jmax (before, std::abs (x[(size_t) i]));
                    if (before < 0.02f * top)
                        break;
                    --at;
                }
                out.push_back (at);
                last = f;
            }
        return out;
    }

    struct Cell
    {
        int clips = 0, events = 0, audible = 0, overrun = 0;
        double bleed = 0.0, pre = 0.0, over = 0.0;
    };

    double db (double ratio) { return 10.0 * std::log10 (ratio + 1.0e-12); }
}

/** Sin pistas reales (loops de verdad): cuanto salta el agudo de un golpe justo cuando ataca otro instrumento. */
static int measureLoops (const juce::File& folder, int maxItems)
{
    auto files = folder.findChildFiles (juce::File::findFiles, false, "*.wav");
    files.sort();
    struct Jump { int clips = 0, events = 0, clicks = 0; double rise = 0.0, level = 0.0; };
    std::map<juce::String, Jump> table;

    for (int f = 0; f < files.size() && f < maxItems; ++f)
    {
        Recording rec;
        juce::String source;
        if (AudioFileLoader::load (files[f], {}, rec, source).isNotEmpty())
            continue;
        const double sr = rec.sampleRate;

        for (const auto mode : { SeparationMode::Fast, SeparationMode::HQ })
            for (const bool clean : { false, true })
            {
                AnalysisOptions options;
                options.separation = mode;
                options.cleanTails = clean;
                const auto result = DrumAnalyzer::analyze (rec, options);
                if (result.layers == nullptr)
                    continue;

                for (const auto& s : result.slices)
                {
                    const int g = groupOf (s.cls);
                    if ((g != K && g != S) || s.generated || ! s.isLayer())
                        continue;

                    // Agudos del golpe: diferencia de muestras, que deja casi solo el chasquido
                    const int length = (int) s.length;
                    std::vector<float> high ((size_t) juce::jmax (0, length), 0.0f);
                    for (int ch = 0; ch < result.layers->getNumChannels(); ++ch)
                        for (int i = 1; i < length && s.audioStart() + i < result.layers->getNumSamples(); ++i)
                            high[(size_t) i] += result.layers->getSample (ch, (int) s.audioStart() + i) - result.layers->getSample (ch, (int) s.audioStart() + i - 1);

                    const auto energy = [&] (int from, int to)
                    {
                        double e = 0.0;
                        for (int i = juce::jmax (0, from); i < juce::jmin (length, to); ++i)
                            e += (double) high[(size_t) i] * high[(size_t) i];
                        return e / juce::jmax (1, to - from);
                    };
                    const double own = energy (s.attack, s.attack + (int) (0.01 * sr));
                    if (own <= 0.0)
                        continue;

                    auto& cell = table[juce::String (mode == SeparationMode::HQ ? "HQ" : "FAST") + (clean ? " con limpieza" : " sin limpieza") + " | " + trackName[(size_t) g]];
                    ++cell.clips;
                    for (const auto& o : result.slices)
                    {
                        const int at = (int) (o.start + o.attack - s.start);
                        if (o.generated || groupOf (o.cls) == g || at < s.attack + (int) (0.04 * sr) || at >= length)
                            continue;
                        const double before = energy (at - (int) (0.03 * sr), at - (int) (0.012 * sr)), after = energy (at - (int) (0.002 * sr), at + (int) (0.008 * sr));
                        const double rise = db (after / (before + 1.0e-14)), level = db (after / own);
                        ++cell.events;
                        cell.rise += rise;
                        cell.level += level;
                        cell.clicks += rise > 6.0 && level > -50.0 ? 1 : 0;
                    }
                }
            }
        std::cout << (f + 1) << " " << files[f].getFileName() << std::endl;
    }

    std::cout << "\n| Modo | Golpes de | Golpes | Ataques ajenos | Salto del agudo (dB) | Nivel frente a su ataque (dB) | Chasquidos |\n|---|---|---|---|---|---|---|\n";
    for (const auto& [name, c] : table)
        std::cout << "| " << name << " | " << c.clips << " | " << c.events << " | " << juce::String (c.rise / juce::jmax (1, c.events), 1) << " | "
                  << juce::String (c.level / juce::jmax (1, c.events), 1) << " | " << juce::String (100.0 * c.clicks / juce::jmax (1, c.events), 1) << " % |\n";
    return 0;
}

int main (int argc, char* argv[])
{
    if (argc >= 3 && juce::String (argv[1]) == "--loops")
        return measureLoops (juce::File (juce::String::fromUTF8 (argv[2])), argc > 3 ? juce::String (argv[3]).getIntValue() : 8);

    if (argc < 2)
    {
        std::cout << "Uso: BeatShufflerTailCheck <carpeta> [--max N] [--detalle 1]\n";
        return 1;
    }

    const juce::File root (juce::String::fromUTF8 (argv[1]));
    int maxItems = 16;
    bool detail = false, cleanTails = true;
    for (int i = 2; i + 1 < argc; i += 2)
    {
        if (juce::String (argv[i]) == "--max") maxItems = juce::String (argv[i + 1]).getIntValue();
        if (juce::String (argv[i]) == "--detalle") detail = juce::String (argv[i + 1]).getIntValue() != 0;
        if (juce::String (argv[i]) == "--limpiar") cleanTails = juce::String (argv[i + 1]).getIntValue() != 0;
    }

    auto dirs = root.findChildFiles (juce::File::findDirectories, false);
    dirs.sort();
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    std::array<std::array<Cell, numTracked>, 2> table {};
    const std::array<SeparationMode, 2> modes { SeparationMode::Fast, SeparationMode::HQ };
    const std::array<const char*, 2> modeName { "FAST", "HQ" };

    for (int d = 0; d < dirs.size() && d < maxItems; ++d)
    {
        double sr = 44100.0;
        std::array<std::vector<float>, numTracked> truth;
        juce::AudioBuffer<float> mix (2, 0);

        for (int g = 0; g < numTracked; ++g)
        {
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (dirs[d].getChildFile (trackFile[(size_t) g])));
            if (r == nullptr)
                continue;
            sr = r->sampleRate;
            const int n = (int) r->lengthInSamples;
            juce::AudioBuffer<float> b ((int) r->numChannels, n);
            r->read (&b, 0, n, 0, true, true);
            truth[(size_t) g].assign ((size_t) n, 0.0f);
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                for (int i = 0; i < n; ++i)
                    truth[(size_t) g][(size_t) i] += b.getSample (ch, i) / (float) b.getNumChannels();
            if (mix.getNumSamples() < n)
                mix.setSize (2, n, true, true);
            for (int ch = 0; ch < 2; ++ch)
                mix.addFrom (ch, 0, b, juce::jmin (ch, b.getNumChannels() - 1), 0, n);
        }

        const int n = mix.getNumSamples();
        if (n <= 0)
            continue;
        for (auto& t : truth)
            t.resize ((size_t) n, 0.0f);

        std::array<std::vector<int>, numTracked> onsets;
        for (int g = 0; g < numTracked; ++g)
            onsets[(size_t) g] = onsetsOf (truth[(size_t) g], sr);

        Recording rec;
        rec.audio = std::make_shared<juce::AudioBuffer<float>> (mix);
        rec.sampleRate = sr;
        const double named = dirs[d].getFileName().fromLastOccurrenceOf ("_", false, false).getDoubleValue();
        const double tempo = named > 0.0 ? named : 120.0;
        rec.bars = juce::jmax (1, (int) std::llround (n / sr / (240.0 / tempo)));
        rec.bpm = 240.0 * rec.bars * sr / n;

        for (size_t m = 0; m < modes.size(); ++m)
        {
            AnalysisOptions options;
            options.separation = modes[m];
            options.cleanTails = cleanTails;
            const auto result = DrumAnalyzer::analyze (rec, options);

            for (const auto& s : result.slices)
            {
                const int g = groupOf (s.cls);
                if (g < 0 || s.generated)
                    continue;

                const auto* audio = s.isLayer() ? result.layers.get() : rec.audio.get();
                if (audio == nullptr)
                    continue;

                // El golpe tal como suena, y su instrumento real en el mismo sitio
                const int start = (int) s.start, length = (int) s.length;
                std::vector<float> heard ((size_t) length, 0.0f);
                for (int ch = 0; ch < audio->getNumChannels(); ++ch)
                    for (int i = 0; i < length && s.audioStart() + i < audio->getNumSamples(); ++i)
                        heard[(size_t) i] += audio->getSample (ch, (int) s.audioStart() + i) / (float) audio->getNumChannels();

                double level = 0.0;
                const int span = juce::jmin (length, s.attack + (int) (0.03 * sr));
                for (int i = s.attack; i < span; ++i)
                    level += (double) heard[(size_t) i] * heard[(size_t) i];
                level /= juce::jmax (1, span - s.attack);
                if (level <= 0.0)
                    continue;

                auto& cell = table[m][(size_t) g];
                ++cell.clips;

                // Lo que hay de mas (lo que oyes y el instrumento no tocaba), en potencia media, relativo al golpe
                const auto excess = [&] (int from, int to)
                {
                    double e = 0.0;
                    int count = 0;
                    for (int i = juce::jmax (0, from); i < juce::jmin (length, to); ++i)
                    {
                        const int at = start + i;
                        const double diff = (double) heard[(size_t) i] - (at < n ? truth[(size_t) g][(size_t) at] : 0.0f);
                        e += diff * diff;
                        ++count;
                    }
                    return count > 0 ? e / count / level : 0.0;
                };

                for (int o = 0; o < numTracked; ++o)
                {
                    if (o == g)
                        continue;
                    for (const int t : onsets[(size_t) o])
                    {
                        const int at = t - start;
                        if (at < s.attack + (int) (0.03 * sr) || at >= length)
                            continue;
                        // Si su propio instrumento ataca ahi, ese golpe no es un resto
                        const bool own = std::any_of (onsets[(size_t) g].begin(), onsets[(size_t) g].end(),
                                                      [&] (int v) { return std::abs (v - t) < (int) (0.02 * sr); });
                        if (own)
                            continue;

                        const double bleed = db (excess (at - (int) (0.003 * sr), at + (int) (0.02 * sr)));
                        ++cell.events;
                        cell.bleed += bleed;
                        cell.pre += db (excess (at - (int) (0.025 * sr), at - (int) (0.003 * sr)));
                        cell.audible += bleed > -36.0 ? 1 : 0;
                        if (detail && bleed > -36.0)
                            std::cout << dirs[d].getFileName() << " " << modeName[m] << " " << trackName[(size_t) g] << " en " << start
                                      << ": ataque de " << trackName[(size_t) o] << " a " << juce::String (1000.0 * at / sr, 0) << " ms, " << juce::String (bleed, 1) << " dB" << std::endl;
                    }
                }

                // El siguiente ataque de su instrumento, si cae dentro del golpe
                for (const int t : onsets[(size_t) g])
                    if (t - start > s.attack + (int) (0.03 * sr))
                    {
                        const double past = (double) (start + length - t) / sr * 1000.0;
                        if (past > 0.5)
                        {
                            ++cell.overrun;
                            cell.over += past;
                            if (detail)
                                std::cout << dirs[d].getFileName() << " " << modeName[m] << " " << trackName[(size_t) g] << " en " << start << " largo " << length
                                          << ": se pasa " << juce::String (past, 1) << " ms de su ataque en " << t << std::endl;
                        }
                        break;
                    }
            }
        }
        std::cout << (d + 1) << " " << dirs[d].getFileName() << std::endl;
    }

    std::cout << "\n| Modo | Golpes de | Golpes | Ataques ajenos en su cola | Exceso en el ataque (dB bajo el golpe) | Exceso 25 ms antes | Audibles (> -36 dB) | Se pasan de su ataque siguiente | Ms de media |\n|---|---|---|---|---|---|---|---|---|\n";
    for (size_t m = 0; m < modes.size(); ++m)
        for (int g = 0; g < numTracked; ++g)
        {
            const auto& c = table[m][(size_t) g];
            const int e = juce::jmax (1, c.events);
            std::cout << "| " << modeName[m] << " | " << trackName[(size_t) g] << " | " << c.clips << " | " << c.events << " | " << juce::String (c.bleed / e, 1) << " | " << juce::String (c.pre / e, 1)
                      << " | " << juce::String (100.0 * c.audible / e, 1) << " % | " << juce::String (100.0 * c.overrun / juce::jmax (1, c.clips), 1) << " % | " << juce::String (c.over / juce::jmax (1, c.overrun), 1) << " |\n";
        }
    return 0;
}
