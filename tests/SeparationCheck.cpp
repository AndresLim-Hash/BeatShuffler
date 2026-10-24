// Comprueba la separacion HQ (LarsNet en C++) con mezclas de golpes reales cuyas
// pistas por separado se conocen: calcula la calidad (SDR) de cada pista y que
// las 5 pistas sumen la mezcla.
//
// Uso: BeatShufflerSepCheck <carpeta 29kSamplesDrumsDataset> [loops=3] [samplerate=44100]

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/StemSeparator.h"
#include <iostream>

using namespace bs;

namespace
{
    std::vector<float> load (juce::AudioFormatManager& fm, const juce::File& f, double rate)
    {
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
        if (r == nullptr) return {};
        juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
        r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
        std::vector<float> m ((size_t) b.getNumSamples());
        for (int i = 0; i < b.getNumSamples(); ++i)
            m[(size_t) i] = b.getSample (0, i);
        if (std::abs (r->sampleRate - rate) > 1.0)
        {
            std::vector<float> out ((size_t) (m.size() * rate / r->sampleRate));
            juce::LagrangeInterpolator li;
            li.process (r->sampleRate / rate, m.data(), out.data(), (int) out.size());
            m = out;
        }
        return m;
    }
}

int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::cout << "Uso: BeatShufflerSepCheck <carpeta 29kSamplesDrumsDataset> [loops] [samplerate]\n";
        return 1;
    }

    const juce::File root (argv[1]);
    const int loops = argc > 2 ? juce::String (argv[2]).getIntValue() : 3;
    const double rate = argc > 3 ? juce::String (argv[3]).getDoubleValue() : 44100.0;
    const bool fromCsv = root.getFileExtension() == ".csv";
    const juce::String machine = argc > 4 ? juce::String (argv[4]) : juce::String();
    const float inputGain = argc > 5 ? juce::String (argv[5]).getFloatValue() : 1.0f;
    const juce::String hatLabel = argc > 6 ? juce::String (argv[6]) : juce::String ("ClosedHat");
    juce::StringArray csvLines;
    if (fromCsv) root.readLines (csvLines);

    std::cout << "Prueba interna (convoluciones y STFT): error maximo " << StemSeparator::selfTest() << std::endl;
    std::cout << "Modelo: " << StemSeparator::findModelFile().getFullPathName() << std::endl;
    if (! StemSeparator::isModelAvailable())
        return 1;

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    // Carpeta del dataset de cada pista
    const std::pair<StemSeparator::Stem, std::vector<const char*>> sources[] = {
        { StemSeparator::Kick, { "kd" } }, { StemSeparator::Snare, { "sd" } }, { StemSeparator::Toms, { "ht", "mt", "ft" } },
        { StemSeparator::HiHat, { "hh" } }, { StemSeparator::Cymbals, { "cy", "cr" } } };

    juce::Random rng (11);
    std::array<double, StemSeparator::NumStems> sdrSum {};
    int bad = 0;

    for (int l = 0; l < loops; ++l)
    {
        const double bpm = 100.0 + 20.0 * l;
        const double spq = rate * 60.0 / bpm;
        const int len = (int) (8 * spq);
        std::array<std::vector<float>, StemSeparator::NumStems> truth;
        for (auto& t : truth) t.assign ((size_t) len, 0.0f);

        for (const auto& [stem, dirs] : sources)
        {
            juce::Array<juce::File> files;
            if (fromCsv)
            {
                // Kit de una caja de ritmos (columnas ruta;tipo;maquina)
                for (const auto& line : csvLines)
                {
                    const auto parts = juce::StringArray::fromTokens (line, ";", "");
                    if (parts.size() < 3 || ! parts[2].containsIgnoreCase (machine)) continue;
                    const auto& c = parts[1];
                    const bool match = (stem == StemSeparator::Kick && c == "Kick") || (stem == StemSeparator::Snare && c == "Snare")
                                    || (stem == StemSeparator::Toms && c == "Tom") || (stem == StemSeparator::HiHat && c == hatLabel)
                                    || (stem == StemSeparator::Cymbals && (c == "Crash" || c == "Ride"));
                    if (match) files.add (juce::File (parts[0]));
                }
            }
            else
            {
                const auto dir = root.getChildFile (dirs[(size_t) rng.nextInt ((int) dirs.size())]);
                files = dir.findChildFiles (juce::File::findFiles, false, "*.wav");
            }
            if (files.isEmpty()) continue;
            const auto sound = load (fm, files[rng.nextInt (files.size())], rate);

            for (int step = 0; step < 32; ++step)
            {
                double p = 0.0;
                if (stem == StemSeparator::Kick)    p = step % 8 == 0 ? 1.0 : step % 4 == 2 ? 0.3 : 0.0;
                if (stem == StemSeparator::Snare)   p = step % 8 == 4 ? 1.0 : 0.05;
                if (stem == StemSeparator::HiHat)   p = step % 2 == 0 ? 0.9 : 0.2;
                if (stem == StemSeparator::Toms)    p = step >= 28 ? 0.7 : 0.0;
                if (stem == StemSeparator::Cymbals) p = step == 0 || step == 16 ? 1.0 : 0.0;
                if (rng.nextDouble() >= p) continue;

                const int at = (int) (step * spq / 4.0);
                const float gain = inputGain * (0.5f + 0.4f * rng.nextFloat());
                for (size_t i = 0; i < sound.size() && at + (int) i < len; ++i)
                    truth[(size_t) stem][(size_t) at + i] += gain * sound[i];
            }
        }

        juce::AudioBuffer<float> mix (2, len);
        mix.clear();
        for (const auto& t : truth)
            for (int i = 0; i < len; ++i)
            {
                mix.addSample (0, i, t[(size_t) i]);
                mix.addSample (1, i, t[(size_t) i]);
            }

        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        StemSeparator::Stems stems;
        juce::String error;
        if (! StemSeparator::separate (mix, rate, stems, {}, &error))
        {
            std::cout << "fallo: " << error << std::endl;
            return 1;
        }
        const double seconds = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;

        // Suma de las pistas frente a la mezcla
        double err = 0.0, ref = 0.0;
        for (int i = 0; i < len; ++i)
        {
            float s = 0.0f;
            for (const auto& st : stems) s += st->getSample (0, i);
            err += (double) (s - mix.getSample (0, i)) * (s - mix.getSample (0, i));
            ref += (double) mix.getSample (0, i) * mix.getSample (0, i);
        }

        std::cout << "Loop " << l + 1 << " (" << juce::String (len / rate, 1) << " s de audio, " << juce::String (seconds, 1)
                  << " s de calculo). Suma de pistas frente a la mezcla: " << juce::String (10.0 * std::log10 (ref / juce::jmax (1.0e-12, err)), 1) << " dB\n";

        // Diagnostico: correlacion de cada pista estimada con cada pista real y
        // desfase (en muestras) que mejor alinea la pista con la suya.
        for (int s = 0; s < StemSeparator::NumStems; ++s)
        {
            std::cout << "    " << juce::String (StemSeparator::getStemName ((StemSeparator::Stem) s)).paddedRight (' ', 8) << " corr:";
            for (int t = 0; t < StemSeparator::NumStems; ++t)
            {
                double ab = 0.0, aa = 0.0, bb = 0.0;
                for (int i = 0; i < len; ++i)
                {
                    const double a = stems[(size_t) s]->getSample (0, i), b = truth[(size_t) t][(size_t) i];
                    ab += a * b; aa += a * a; bb += b * b;
                }
                std::cout << " " << juce::String (ab / std::sqrt (juce::jmax (1.0e-12, aa * bb)), 2);
            }
            int bestLag = 0;
            double bestCorr = -1.0;
            for (int lag = -2048; lag <= 2048; lag += 4)
            {
                double ab = 0.0;
                for (int i = 4096; i < len - 4096; i += 3)
                    ab += (double) stems[(size_t) s]->getSample (0, i + lag) * truth[(size_t) s][(size_t) i];
                if (ab > bestCorr) { bestCorr = ab; bestLag = lag; }
            }
            double energyEst = 0.0, energyTrue = 0.0;
            for (int i = 0; i < len; ++i)
            {
                energyEst += (double) stems[(size_t) s]->getSample (0, i) * stems[(size_t) s]->getSample (0, i);
                energyTrue += (double) truth[(size_t) s][(size_t) i] * truth[(size_t) s][(size_t) i];
            }
            std::cout << "   desfase " << bestLag << "   energia est/real " << juce::String (10.0 * std::log10 ((energyEst + 1e-12) / (energyTrue + 1e-12)), 1) << " dB\n";
        }

        // Cada instrumento solo: a que pista va su energia
        if (l == 0)
            for (int t = 0; t < StemSeparator::NumStems; ++t)
            {
                juce::AudioBuffer<float> solo (2, len);
                for (int i = 0; i < len; ++i)
                {
                    solo.setSample (0, i, truth[(size_t) t][(size_t) i]);
                    solo.setSample (1, i, truth[(size_t) t][(size_t) i]);
                }
                StemSeparator::Stems part;
                StemSeparator::separate (solo, rate, part);
                double total = 0.0;
                std::array<double, StemSeparator::NumStems> e {};
                for (int s = 0; s < StemSeparator::NumStems; ++s)
                {
                    for (int i = 0; i < len; ++i)
                        e[(size_t) s] += (double) part[(size_t) s]->getSample (0, i) * part[(size_t) s]->getSample (0, i);
                    total += e[(size_t) s];
                }
                std::cout << "    solo " << juce::String (StemSeparator::getStemName ((StemSeparator::Stem) t)).paddedRight (' ', 8) << " ->";
                for (int s = 0; s < StemSeparator::NumStems; ++s)
                    std::cout << " " << StemSeparator::getStemName ((StemSeparator::Stem) s) << " " << juce::roundToInt (100.0 * e[(size_t) s] / juce::jmax (1.0e-12, total)) << "%";
                std::cout << "\n";
            }

        for (int s = 0; s < StemSeparator::NumStems; ++s)
        {
            double sig = 0.0, noise = 0.0;
            for (int i = 0; i < len; ++i)
            {
                const double a = truth[(size_t) s][(size_t) i], b = stems[(size_t) s]->getSample (0, i);
                sig += a * a;
                noise += (a - b) * (a - b);
            }
            const double sdr = 10.0 * std::log10 (juce::jmax (1.0e-12, sig) / juce::jmax (1.0e-12, noise));
            sdrSum[(size_t) s] += sdr;
            std::cout << "  " << juce::String (StemSeparator::getStemName ((StemSeparator::Stem) s)).paddedRight (' ', 8)
                      << " SDR " << juce::String (sdr, 1) << " dB" << std::endl;
        }
    }

    std::cout << "\nMedia:";
    for (int s = 0; s < StemSeparator::NumStems; ++s)
    {
        const double m = sdrSum[(size_t) s] / loops;
        bad += m < 4.0 ? 1 : 0;
        std::cout << " " << StemSeparator::getStemName ((StemSeparator::Stem) s) << " " << juce::String (m, 1) << " dB";
    }
    std::cout << "\n" << (bad == 0 ? "SEPARACION CORRECTA" : "SEPARACION DEFICIENTE") << std::endl;
    return bad == 0 ? 0 : 1;
}
