// Latencia, fase y estereo del plugin real: graba un loop estereo con el procesador, lo analiza en cada
// modo, lo reproduce y lo compara muestra a muestra con lo que entro. Sin DAW: el transporte es simulado.

#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include "OwnUserData.h"
#include "dsp/DrumAnalyzer.h"
#include "dsp/HitListener.h"
#include "export/Exporter.h"
#include "ui/UserSettings.h"
#include <iostream>
#include <random>
#include <thread>
#include <windows.h>
#include <psapi.h>
#pragma comment (lib, "psapi.lib")

namespace
{
    constexpr double bpm = 120.0;
    constexpr int loopBars = 2;
    int failures = 0;

    void report (bool ok, const juce::String& what)
    {
        std::cout << (ok ? "  [OK]    " : "  [FALLO] ") << what << std::endl;
        failures += ok ? 0 : 1;
    }

    struct Transport : juce::AudioPlayHead
    {
        double sampleRate = 44100.0;
        juce::int64 samplePos = 0;
        bool playing = true;

        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo info;
            info.setIsPlaying (playing);
            info.setBpm (bpm);
            info.setTimeSignature (TimeSignature { 4, 4 });
            const double ppq = (double) samplePos * bpm / (60.0 * sampleRate);
            info.setPpqPosition (ppq);
            info.setPpqPositionOfLastBarStart (std::floor (ppq / 4.0) * 4.0);
            info.setTimeInSamples (samplePos);
            return info;
        }
    };

    int loopSamples (double sr)
    {
        return (int) std::llround (loopBars * 4.0 * 60.0 / bpm * sr);
    }

    /** Loop estereo que delata cada problema: kick al centro, caja a la izquierda, hat a la derecha, un
        tom con 0,3 ms de diferencia entre canales y un golpe con el canal derecho invertido. */
    juce::AudioBuffer<float> makeLoop (double sr)
    {
        const int n = loopSamples (sr);
        juce::AudioBuffer<float> out (2, n);
        out.clear();
        std::mt19937 rng (11);
        std::uniform_real_distribution<float> noise (-1.0f, 1.0f);
        const double spq = 60.0 / bpm * sr;

        const auto hit = [&] (double ppq, float left, float right, int rightDelay, auto&& sound, double seconds)
        {
            const auto start = (int) std::llround (ppq * spq);
            const int length = (int) (seconds * sr);
            for (int i = 0; i < length; ++i)
            {
                const float v = sound ((double) i / sr);
                out.addSample (0, (start + i) % n, left * v);
                out.addSample (1, (start + i + rightDelay) % n, right * v);
            }
        };
        const auto kick = [] (double t) { return (float) (std::sin (juce::MathConstants<double>::twoPi * (50.0 * t + 2.0 * (1.0 - std::exp (-t * 30.0)))) * std::exp (-t * 12.0)); };
        const auto snare = [&] (double t) { return (float) ((0.6 * std::sin (juce::MathConstants<double>::twoPi * 190.0 * t) + 0.6 * noise (rng)) * std::exp (-t * 22.0)); };
        const auto hat = [&] (double t) { return (float) (0.5 * noise (rng) * std::exp (-t * 70.0)); };
        const auto tom = [] (double t) { return (float) (std::sin (juce::MathConstants<double>::twoPi * 120.0 * t) * std::exp (-t * 14.0)); };

        for (int bar = 0; bar < loopBars; ++bar)
        {
            const double b = bar * 4.0;
            hit (b + 0.0, 0.8f, 0.8f, 0, kick, 0.25);
            hit (b + 1.5, 0.8f, 0.8f, 0, kick, 0.25);
            hit (b + 1.0, 0.7f, 0.25f, 0, snare, 0.2);
            hit (b + 3.0, 0.7f, 0.25f, 0, snare, 0.2);
            for (int k = 0; k < 8; ++k)
                hit (b + k * 0.5 + 0.25, 0.1f, 0.6f, 0, hat, 0.06);
            hit (b + 2.0, 0.6f, 0.6f, (int) (0.0003 * sr), tom, 0.25);
            hit (b + 2.5, 0.5f, -0.5f, 0, tom, 0.2);
        }
        return out;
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

    struct Player
    {
        Transport head;
        std::unique_ptr<BeatShufflerProcessor> plugin = std::make_unique<BeatShufflerProcessor>();
        double sr;
        int block;

        Player (double rate, int blockSize, int channels = 2) : sr (rate), block (blockSize)
        {
            head.sampleRate = sr;
            plugin->setPlayHead (&head);
            plugin->setPlayConfigDetails (channels, channels, sr, block);
            plugin->prepareToPlay (sr, block);
        }

        /** Hace pasar el audio (repetido en bucle) y devuelve lo que sale. */
        juce::AudioBuffer<float> run (const juce::AudioBuffer<float>& input, juce::int64 from, int length)
        {
            const int channels = plugin->getTotalNumOutputChannels();
            juce::AudioBuffer<float> out (channels, length), buffer (channels, block);
            juce::MidiBuffer midi;
            head.samplePos = from;
            for (int done = 0; done < length; done += block)
            {
                const int count = juce::jmin (block, length - done);
                juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), channels, count);
                for (int ch = 0; ch < channels; ++ch)
                    for (int i = 0; i < count; ++i)
                    {
                        const auto at = (int) ((head.samplePos + i) % input.getNumSamples());
                        view.setSample (ch, i, input.getSample (juce::jmin (ch, input.getNumChannels() - 1), at));
                    }
                plugin->processBlock (view, midi);
                for (int ch = 0; ch < channels; ++ch)
                    out.copyFrom (ch, done, view, ch, 0, count);
                head.samplePos += count;
            }
            return out;
        }

        bool record (const juce::AudioBuffer<float>& loop, bs::SeparationMode mode)
        {
            const auto before = plugin->getSession().recording.audio;
            plugin->setBars (loopBars);
            plugin->setSeparation (mode);
            plugin->startRecording();
            run (loop, 0, loopSamples (sr) + block);
            // La grabacion entra y su analisis empieza en el mismo mensaje. No vale esperar a verlo en marcha:
            // sin nada que separar puede acabar antes de la primera mirada
            return waitFor ([&] { return plugin->getSession().recording.audio != before; }, 10.0)
                && waitFor ([&] { return ! plugin->isAnalyzing(); }, 300.0);
        }

        /** Una vuelta del patron, despues de otra para que las colas ya esten dentro. */
        juce::AudioBuffer<float> playLoop()
        {
            const int n = loopSamples (sr);
            plugin->setListenMode (BeatShufflerProcessor::ListenMode::Pattern);
            juce::AudioBuffer<float> silence (2, n);
            silence.clear();
            run (silence, 0, n);
            return run (silence, n, n);
        }
    };

    double energy (const juce::AudioBuffer<float>& b, int ch, int n)
    {
        double e = 0.0;
        for (int i = 0; i < n; ++i)
            e += (double) b.getSample (ch, i) * b.getSample (ch, i);
        return e;
    }

    double db (double ratio) { return 10.0 * std::log10 (ratio + 1.0e-20); }

    /** Desfase (muestras) con el que mejor encaja b sobre a, y el signo de ese encaje. */
    std::pair<int, double> bestLag (const float* a, const float* b, int n, int reach)
    {
        int best = 0;
        double top = 0.0;
        for (int lag = -reach; lag <= reach; ++lag)
        {
            double c = 0.0;
            for (int i = 0; i < n; ++i)
                c += (double) a[i] * b[(i + lag + n) % n];
            if (std::abs (c) > std::abs (top))
            {
                top = c;
                best = lag;
            }
        }
        return { best, top };
    }

    double correlation (const juce::AudioBuffer<float>& b, int n)
    {
        double lr = 0.0;
        for (int i = 0; i < n; ++i)
            lr += (double) b.getSample (0, i) * b.getSample (1, i);
        return lr / std::sqrt (energy (b, 0, n) * energy (b, 1, n) + 1.0e-20);
    }

    /** Lo que sale frente a lo que entro: desfase, polaridad, nulo por canal e imagen estereo. */
    void compare (const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>& out, double nullLimit, const juce::String& what)
    {
        const int n = juce::jmin (in.getNumSamples(), out.getNumSamples());
        double worstNull = -300.0;
        int worstLag = 0;
        bool polarity = true;
        for (int ch = 0; ch < 2; ++ch)
        {
            const auto [lag, top] = bestLag (in.getReadPointer (ch), out.getReadPointer (ch), n, 64);
            worstLag = std::abs (lag) > std::abs (worstLag) ? lag : worstLag;
            polarity = polarity && top > 0.0;
            double err = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const double d = (double) in.getSample (ch, i) - out.getSample (ch, i);
                err += d * d;
            }
            worstNull = juce::jmax (worstNull, db (err / (energy (in, ch, n) + 1.0e-20)));
        }
        const double inBalance = db (energy (in, 0, n) / energy (in, 1, n)), outBalance = db (energy (out, 0, n) / (energy (out, 1, n) + 1.0e-20));
        const double inCorr = correlation (in, n), outCorr = correlation (out, n);
        const auto interaural = [&] (const juce::AudioBuffer<float>& b) { return bestLag (b.getReadPointer (0), b.getReadPointer (1), n, 64).first; };
        const int inIld = interaural (in), outIld = interaural (out);

        report (worstLag == 0, what + ": desfase " + juce::String (worstLag) + " muestras");
        report (polarity, what + ": polaridad correcta");
        report (worstNull < nullLimit, what + ": nulo " + juce::String (worstNull, 1) + " dB");
        report (std::abs (inBalance - outBalance) < 0.05 && std::abs (inCorr - outCorr) < 0.01 && inIld == outIld,
                what + ": estereo L/R " + juce::String (inBalance, 2) + " -> " + juce::String (outBalance, 2) + " dB, correlacion "
                    + juce::String (inCorr, 3) + " -> " + juce::String (outCorr, 3) + ", desfase entre canales " + juce::String (inIld) + " -> " + juce::String (outIld));
    }

    juce::AudioBuffer<float> resampled (const juce::AudioBuffer<float>& in, double from, double to)
    {
        const int n = (int) std::llround (in.getNumSamples() * to / from);
        juce::AudioBuffer<float> out (in.getNumChannels(), n);
        for (int ch = 0; ch < in.getNumChannels(); ++ch)
        {
            // Tres vueltas para que el filtro no vea un borde: la de en medio es la buena
            std::vector<float> src ((size_t) in.getNumSamples() * 3);
            for (size_t i = 0; i < src.size(); ++i)
                src[i] = in.getSample (ch, (int) (i % (size_t) in.getNumSamples()));
            std::vector<float> dst ((size_t) n * 3);
            juce::WindowedSincInterpolator interpolator;
            // El interpolador va retrasado su latencia: se le da la entrada adelantada lo mismo
            const auto latency = (int) juce::WindowedSincInterpolator::getBaseLatency();
            interpolator.process (from / to, src.data() + latency, dst.data(), (int) dst.size(), (int) src.size() - latency, 0);
            for (int i = 0; i < n; ++i)
                out.setSample (ch, i, dst[(size_t) (i + n)]);
        }
        return out;
    }

    /** Solo lo que hay por debajo de hz (FIR de fase lineal): por encima, cada remuestreador corta distinto. */
    juce::AudioBuffer<float> bandLimited (const juce::AudioBuffer<float>& in, double sr, double hz)
    {
        constexpr int half = 200;
        std::vector<double> taps (2 * half + 1);
        double sum = 0.0;
        for (int k = -half; k <= half; ++k)
        {
            const double fc = hz / sr, pi = juce::MathConstants<double>::pi;
            const double sinc = k == 0 ? 2.0 * fc : std::sin (2.0 * pi * fc * k) / (pi * k);
            const double window = 0.42 + 0.5 * std::cos (pi * k / half) + 0.08 * std::cos (2.0 * pi * k / half);
            taps[(size_t) (k + half)] = sinc * window;
            sum += sinc * window;
        }
        const int n = in.getNumSamples();
        juce::AudioBuffer<float> out (in.getNumChannels(), n);
        for (int ch = 0; ch < in.getNumChannels(); ++ch)
            for (int i = 0; i < n; ++i)
            {
                double y = 0.0;
                for (int k = -half; k <= half; ++k)
                    y += taps[(size_t) (k + half)] * in.getSample (ch, (i + k + n) % n);
                out.setSample (ch, i, (float) (y / sum));
            }
        return out;
    }

    double aboveShare (const juce::AudioBuffer<float>& b, double sr, double hz)
    {
        // Filtro de primer orden dos veces: basta para comparar agudos entre dos audios
        const double k = std::exp (-juce::MathConstants<double>::twoPi * hz / sr);
        double low1 = 0.0, low2 = 0.0, high = 0.0;
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const double x = b.getSample (0, i);
            low1 = x + k * (low1 - x);
            low2 = (x - low1) + k * (low2 - (x - low1));
            const double y = (x - low1) - low2;
            high += y * y;
        }
        return high;
    }
}

namespace
{
    double workingSetMb()
    {
        PROCESS_MEMORY_COUNTERS counters {};
        GetProcessMemoryInfo (GetCurrentProcess(), &counters, sizeof (counters));
        return (double) counters.WorkingSetSize / (1024.0 * 1024.0);
    }

    /** Coste del audio y de la interfaz, sin aprobado ni suspenso: sirve para comparar antes y despues. */
    void performance()
    {
        std::cout << "\nRendimiento" << std::endl;
        const double sr = 44100.0;
        const int block = 256;
        const auto loop = makeLoop (sr);

        const double before = workingSetMb();
        auto t0 = juce::Time::getMillisecondCounterHiRes();
        auto p = std::make_unique<Player> (sr, block);
        std::cout << "  crear el plugin: " << juce::Time::getMillisecondCounterHiRes() - t0 << " ms, +" << workingSetMb() - before << " MB" << std::endl;

        // input: 0 = silencio, 1 = ruido, 2 = denormales (numeros tan pequeños que frenan al procesador si nadie los evita)
        const auto timeBlocks = [&] (const char* what, int input = 0)
        {
            juce::AudioBuffer<float> source (2, block);
            juce::Random random (3);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < block; ++i)
                    source.setSample (ch, i, input == 0 ? 0.0f : (random.nextFloat() * 2.0f - 1.0f) * (input == 1 ? 1.0f : 1.0e-39f));
            const int count = 20000;
            juce::AudioBuffer<float> buffer (2, block);
            juce::MidiBuffer midi;
            double worst = 0.0, total = 0.0;
            p->head.samplePos = 0;
            for (int i = 0; i < count; ++i)
            {
                buffer.makeCopyOf (source, true);
                const auto a = juce::Time::getHighResolutionTicks();
                p->plugin->processBlock (buffer, midi);
                const auto us = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - a) * 1.0e6;
                total += us;
                worst = juce::jmax (worst, us);
                p->head.samplePos += block;
            }
            const double budget = block / sr * 1.0e6;
            std::cout << "  " << what << ": " << juce::String (total / count, 2) << " us por bloque de " << block << " (" << juce::String (100.0 * total / count / budget, 3)
                      << " % de un nucleo), peor " << juce::String (worst, 1) << " us" << std::endl;
        };

        timeBlocks ("sin patron");
        timeBlocks ("sin patron, entra ruido", 1);
        timeBlocks ("sin patron, entran denormales", 2);
        p->record (loop, bs::SeparationMode::Fast);
        p->plugin->setListenMode (BeatShufflerProcessor::ListenMode::Pattern);
        timeBlocks ("patron original, FAST");

        // Patron denso: muchas voces largas a la vez, el peor caso real
        auto dense = p->plugin->getPattern();
        const auto original = dense.hits;
        for (int copy = 1; copy < 6; ++copy)
            for (auto h : original)
            {
                h.ppq = std::fmod (h.ppq + copy * 0.0625, p->plugin->getSession().recording.lengthInQuarters());
                dense.hits.push_back (h);
            }
        p->plugin->applyPatternEdit (dense, "denso");
        timeBlocks ("patron denso (x6 golpes)");

        const auto hqStart = juce::Time::getMillisecondCounterHiRes();
        auto q = std::make_unique<Player> (sr, block);
        q->record (loop, bs::SeparationMode::HQ);
        std::cout << "  analisis HQ de 4 s: " << juce::String ((juce::Time::getMillisecondCounterHiRes() - hqStart) / 1000.0, 2) << " s, memoria del proceso " << juce::String (workingSetMb(), 0) << " MB" << std::endl;

        // Interfaz abierta sin tocar nada: CPU del hilo principal
        const float savedScale = bs::UserSettings::get().getScale();
        const bool savedTour = bs::UserSettings::get().isTourDisabled();
        bs::UserSettings::get().setTourDisabled (true);     // su contorno late: se mide aparte, al final
        std::unique_ptr<juce::AudioProcessorEditor> editor (p->plugin->createEditor());
        editor->setSize (1150, 816);
        editor->addToDesktop (0);
        editor->setVisible (true);
        const auto mainThreadLoad = [] (int milliseconds)
        {
            FILETIME created, ended, kernel0, user0, kernel1, user1;
            GetThreadTimes (GetCurrentThread(), &created, &ended, &kernel0, &user0);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (milliseconds);
            GetThreadTimes (GetCurrentThread(), &created, &ended, &kernel1, &user1);
            const auto ticks = [] (const FILETIME& f) { return (double) (((juce::uint64) f.dwHighDateTime << 32) | f.dwLowDateTime); };
            return 100.0 * (ticks (kernel1) - ticks (kernel0) + ticks (user1) - ticks (user0)) / 1.0e7 / (milliseconds / 1000.0);
        };

        std::cout << "  interfaz: primer dibujo y arranque, " << juce::String (mainThreadLoad (2000), 2) << " % de un nucleo en 2 s" << std::endl;
        std::cout << "  interfaz abierta y quieta: " << juce::String (mainThreadLoad (5000), 2) << " % de un nucleo" << std::endl;

        // Con el DAW en marcha: un hilo hace de audio, en tiempo real, y la interfaz sigue al cursor
        const auto whilePlaying = [&] (const char* what)
        {
            std::atomic<bool> running { true };
            std::thread audio ([&]
            {
                juce::AudioBuffer<float> buffer (2, block);
                juce::MidiBuffer midi;
                p->head.samplePos = 0;
                const auto t0 = juce::Time::getMillisecondCounterHiRes();
                while (running)
                {
                    buffer.clear();
                    p->plugin->processBlock (buffer, midi);
                    p->head.samplePos += block;
                    const double wait = t0 + (double) p->head.samplePos / sr * 1000.0 - juce::Time::getMillisecondCounterHiRes();
                    if (wait > 0.0)
                        juce::Thread::sleep ((int) std::ceil (wait));
                }
            });
            std::cout << "  interfaz abierta, " << what << ": " << juce::String (mainThreadLoad (5000), 2) << " % de un nucleo" << std::endl;
            running = false;
            audio.join();
        };
        whilePlaying ("patron denso sonando");
        p->plugin->resetToOriginal();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (500);
        whilePlaying ("patron original sonando");
        editor = nullptr;

        {
            Player fresh (sr, block);
            bs::UserSettings::get().setTourDisabled (false);
            std::unique_ptr<juce::AudioProcessorEditor> withTour (fresh.plugin->createEditor());
            withTour->setSize (1150, 816);
            withTour->addToDesktop (0);
            withTour->setVisible (true);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (2000);
            std::cout << "  con el tour de bienvenida abierto: " << juce::String (mainThreadLoad (5000), 2) << " % de un nucleo" << std::endl;
        }

        bs::UserSettings::get().setTourDisabled (savedTour);
        bs::UserSettings::get().setScale (savedScale);
    }
}

int main (int argc, char* argv[])
{
    const OwnUserData ownData;   // nunca los datos de quien la pasa
    juce::ScopedJuceInitialiser_GUI gui;

    if (argc > 1 && juce::String (argv[1]) == "--rendimiento")
    {
        performance();
        return 0;
    }

    // Sin ellas el plugin analiza en FAST y con un solo oido, y las pruebas de HQ no probarian HQ
    report (bs::StemSeparator::isModelAvailable() && bs::HitListener::isAvailable(), "las redes estan junto al programa");

    std::cout << "Latencia que declara el plugin y paso directo" << std::endl;
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const int block : { 32, 511, 1024 })
        {
            Player p (sr, block);
            const auto loop = makeLoop (sr);
            p.plugin->setListenMode (BeatShufflerProcessor::ListenMode::Input);
            const auto out = p.run (loop, 0, loop.getNumSamples());
            report (p.plugin->getLatencySamples() == 0, juce::String (sr, 0) + " Hz, bloque " + juce::String (block) + ": latencia 0");
            double err = 0.0;
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < loop.getNumSamples(); ++i)
                    err = juce::jmax (err, (double) std::abs (loop.getSample (ch, i) - out.getSample (ch, i)));
            report (err == 0.0, juce::String (sr, 0) + " Hz, bloque " + juce::String (block) + ": la entrada pasa exacta");
        }

    std::cout << "\nGrabar, analizar y reproducir el patron original" << std::endl;
    struct Case { double sr; int block; bs::SeparationMode mode; const char* name; double limit; };
    const Case cases[] = { { 44100.0, 512, bs::SeparationMode::Off,  "NO",   -60.0 },
                           { 44100.0, 512, bs::SeparationMode::Fast, "FAST", -60.0 },
                           { 44100.0, 512, bs::SeparationMode::HQ,   "HQ",   -60.0 },
                           { 44100.0, 512, bs::SeparationMode::Stem, "STEM", -60.0 },
                           { 48000.0, 256, bs::SeparationMode::Fast, "FAST", -60.0 },
                           { 48000.0, 256, bs::SeparationMode::HQ,   "HQ",   -60.0 },
                           { 96000.0, 333, bs::SeparationMode::Fast, "FAST", -60.0 } };
    for (const auto& c : cases)
    {
        Player p (c.sr, c.block);
        const auto loop = makeLoop (c.sr);
        const juce::String label = juce::String (c.name) + " " + juce::String (c.sr, 0) + " Hz, bloque " + juce::String (c.block);
        if (! p.record (loop, c.mode) || p.plugin->getSession().slices.empty())
        {
            report (false, label + ": no termino de analizar");
            continue;
        }
        compare (loop, p.playLoop(), c.limit, label);
        compare (loop, bs::Exporter::render (p.plugin->getSession(), p.plugin->getGroove()), c.limit, label + ", exportado");

        // Los stems exportados, juntos, tambien son la grabacion
        juce::AudioBuffer<float> sum (2, loop.getNumSamples());
        sum.clear();
        for (const auto cls : bs::Exporter::classesInPattern (p.plugin->getSession()))
        {
            const auto stem = bs::Exporter::render (p.plugin->getSession(), p.plugin->getGroove(), (int) cls);
            for (int ch = 0; ch < 2; ++ch)
                sum.addFrom (ch, 0, stem, juce::jmin (ch, stem.getNumChannels() - 1), 0, juce::jmin (sum.getNumSamples(), stem.getNumSamples()));
        }
        compare (loop, sum, c.limit, label + ", suma de stems");
    }

    std::cout << "\nEl resultado no depende del tamano de bloque" << std::endl;
    {
        const double sr = 44100.0;
        const auto loop = makeLoop (sr);
        Player reference (sr, 512);
        reference.record (loop, bs::SeparationMode::Fast);
        const auto expected = reference.playLoop();
        juce::MemoryBlock state;
        reference.plugin->getStateInformation (state);
        for (const int block : { 16, 64, 333, 1024, 4096 })
        {
            Player p (sr, block);
            p.plugin->setStateInformation (state.getData(), (int) state.getSize());
            const auto out = p.playLoop();
            double err = 0.0;
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < expected.getNumSamples(); ++i)
                    err = juce::jmax (err, (double) std::abs (expected.getSample (ch, i) - out.getSample (ch, i)));
            report (err < 1.0e-5, "bloque " + juce::String (block) + ": diferencia " + juce::String (20.0 * std::log10 (err + 1.0e-12), 1) + " dB");
        }
    }

    std::cout << "\nProyecto grabado a una frecuencia y abierto a otra" << std::endl;
    for (const auto& pair : { std::pair (44100.0, 48000.0), std::pair (48000.0, 44100.0), std::pair (44100.0, 96000.0) })
    {
        const auto loop = makeLoop (pair.first);
        Player recorded (pair.first, 512);
        recorded.record (loop, bs::SeparationMode::Fast);
        juce::MemoryBlock state;
        recorded.plugin->getStateInformation (state);

        Player p (pair.second, 512);
        p.plugin->setStateInformation (state.getData(), (int) state.getSize());
        const double top = 15000.0;
        const auto out = bandLimited (p.playLoop(), pair.second, top);
        const auto expected = bandLimited (resampled (loop, pair.first, pair.second), pair.second, top);
        const juce::String label = juce::String (pair.first, 0) + " -> " + juce::String (pair.second, 0) + " Hz";
        const auto [lag, peak] = bestLag (expected.getReadPointer (0), out.getReadPointer (0), juce::jmin (expected.getNumSamples(), out.getNumSamples()), 64);
        report (lag == 0 && peak > 0.0, label + ": desfase " + juce::String (lag) + " muestras");
        double err = 0.0;
        const int n = juce::jmin (expected.getNumSamples(), out.getNumSamples());
        for (int i = 0; i < n; ++i)
        {
            const double d = (double) expected.getSample (0, i) - out.getSample (0, i);
            err += d * d;
        }
        const double hz = 9000.0;
        const double loss = db (aboveShare (out, pair.second, hz) / aboveShare (expected, pair.second, hz));
        report (db (err / energy (expected, 0, n)) < -35.0 && std::abs (loss) < 0.5,
                label + ": nulo " + juce::String (db (err / energy (expected, 0, n)), 1) + " dB, agudos " + juce::String (loss, 2) + " dB");
    }

    std::cout << "\nPista mono" << std::endl;
    {
        const double sr = 44100.0;
        const auto loop = makeLoop (sr);
        Player recorded (sr, 512);
        recorded.record (loop, bs::SeparationMode::Fast);
        juce::MemoryBlock state;
        recorded.plugin->getStateInformation (state);

        Player p (sr, 512, 1);
        p.plugin->setStateInformation (state.getData(), (int) state.getSize());
        const auto out = p.playLoop();
        juce::AudioBuffer<float> down (1, loop.getNumSamples());
        for (int i = 0; i < loop.getNumSamples(); ++i)
            down.setSample (0, i, 0.5f * (loop.getSample (0, i) + loop.getSample (1, i)));
        double err = 0.0;
        for (int i = 0; i < down.getNumSamples(); ++i)
        {
            const double d = (double) down.getSample (0, i) - out.getSample (0, i);
            err += d * d;
        }
        report (db (err / energy (down, 0, down.getNumSamples())) < -60.0,
                "un proyecto estereo en una pista mono suena como su mezcla L+R: nulo " + juce::String (db (err / energy (down, 0, down.getNumSamples())), 1) + " dB");
    }

    std::cout << "\nPerilla de salida" << std::endl;
    {
        const double sr = 44100.0;
        const auto loop = makeLoop (sr);
        Player p (sr, 512);
        p.record (loop, bs::SeparationMode::Fast);
        const auto unity = p.playLoop();
        auto& output = p.plugin->getOutputParameter();

        output.setValueNotifyingHost (output.convertTo0to1 (-6.0f));
        p.playLoop();                                   // la primera vuelta deja pasar la rampa
        const auto quieter = p.playLoop();
        const double expected = juce::Decibels::decibelsToGain (-6.0);
        double worst = 0.0;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < unity.getNumSamples(); ++i)
                worst = juce::jmax (worst, std::abs (unity.getSample (ch, i) * expected - quieter.getSample (ch, i)));
        report (worst < 1.0e-5, "a -6 dB suena exactamente 6 dB mas bajo");

        const auto exported = bs::Exporter::render (p.plugin->getSession(), p.plugin->getGroove(), -1, p.plugin->getExportMix());
        const auto reference = bs::Exporter::render (p.plugin->getSession(), p.plugin->getGroove());
        report (std::abs (exported.getMagnitude (0, exported.getNumSamples()) / reference.getMagnitude (0, reference.getNumSamples()) - expected) < 1.0e-4,
                "lo exportado sale con el mismo volumen");

        juce::MemoryBlock state;
        p.plugin->getStateInformation (state);
        Player reopened (sr, 512);
        reopened.plugin->setStateInformation (state.getData(), (int) state.getSize());
        report (std::abs (reopened.plugin->getOutputParameter().convertFrom0to1 (reopened.plugin->getOutputParameter().getValue()) + 6.0f) < 0.11f,
                "el volumen se guarda con el proyecto");

        int wrongTexts = 0;
        for (int i = 0; i <= 1000; ++i)
        {
            const auto text = output.getText ((float) i / 1000.0f, 0);
            wrongTexts += output.getText (output.getValueForText (text), 0) != text ? 1 : 0;
        }
        report (wrongTexts == 0 && output.getValueForText ("Silencio") == 0.0f && output.getValueForText ("-inf") == 0.0f
                    && std::abs (output.convertFrom0to1 (output.getValueForText ("-6,5")) + 6.5f) < 0.06f,
                "cada texto de la perilla se lee como el mismo volumen (Silencio es silencio): " + juce::String (wrongTexts) + " mal");

        output.setValueNotifyingHost (0.0f);
        p.playLoop();
        const auto silent = p.playLoop();
        report (silent.getMagnitude (0, silent.getNumSamples()) == 0.0f, "al minimo no sale nada");
    }

    std::cout << std::endl << (failures == 0 ? "TODO CORRECTO" : juce::String (failures) + " FALLOS") << std::endl;
    return failures == 0 ? 0 : 1;
}
