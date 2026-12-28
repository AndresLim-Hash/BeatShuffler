// Comprueba el modo HQ con nuestra red como lo usa el plugin en un DAW, fuera de las condiciones
// en las que se mide la calidad: frecuencias de muestreo de 44,1 a 96 kHz, mono y estereo, audio
// muy corto, silencio, recorte, valores no validos, longitudes justo en el borde de un segmento,
// cancelacion y memoria.
//
// Uso: BeatShufflerHqCheck [--bucles <carpeta con wav>] [--rapido 1] [--cpu 1]

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/DrumAnalyzer.h"
#include "OwnUserData.h"
#include "dsp/DemucsNet.h"
#include "dsp/StemSeparator.h"
#include "export/Exporter.h"
#include "model/Pattern.h"
#include <atomic>
#include <chrono>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <thread>

#if JUCE_WINDOWS
 #include <windows.h>
 #include <psapi.h>
 #pragma comment (lib, "psapi.lib")
#endif

using namespace bs;

namespace
{
    int failures = 0;

    void check (bool ok, const juce::String& what)
    {
        std::cout << (ok ? "  [OK]    " : "  [FALLO] ") << what << std::endl;
        failures += ok ? 0 : 1;
    }

    double db (double a, double b) { return 10.0 * std::log10 ((a + 1.0e-20) / (b + 1.0e-20)); }

    double peakMemoryMb()
    {
       #if JUCE_WINDOWS
        PROCESS_MEMORY_COUNTERS c {};
        if (GetProcessMemoryInfo (GetCurrentProcess(), &c, sizeof (c)))
            return (double) c.PeakWorkingSetSize / (1024.0 * 1024.0);
       #endif
        return 0.0;
    }

    /** Loop sintetico de kick, caja y hat. El ruido llega hasta la mitad de la frecuencia de muestreo
        (a 96 kHz hay sonido por encima de lo que ve la red). */
    std::shared_ptr<juce::AudioBuffer<float>> makeLoop (double sr, int channels, int samples, double bpm)
    {
        auto b = std::make_shared<juce::AudioBuffer<float>> (channels, samples);
        b->clear();
        juce::Random rng (11);
        const double eighth = sr * 30.0 / bpm;
        const int count = (int) ((double) samples / eighth) + 1;

        for (int k = 0; k < count; ++k)
        {
            const int start = (int) std::llround (k * eighth);
            float last = 0.0f;
            for (int i = 0; i < (int) (0.5 * sr) && start + i < samples; ++i)
            {
                const double t = (double) i / sr;
                const float noise = rng.nextFloat() * 2.0f - 1.0f;
                const float bright = noise - last;   // primera diferencia: agudos
                last = noise;

                double v = 0.2 * bright * std::exp (-t * 60.0);
                if (k % 4 == 0)
                    v += 0.7 * std::sin (juce::MathConstants<double>::twoPi * (50.0 * t + 12.0 * (1.0 - std::exp (-t * 30.0)))) * std::exp (-t * 12.0);
                if (k % 4 == 2)
                    v += (0.35 * std::sin (juce::MathConstants<double>::twoPi * 190.0 * t) + 0.3 * noise) * std::exp (-t * 22.0);

                for (int ch = 0; ch < channels; ++ch)
                    b->getWritePointer (ch)[start + i] += (float) (ch == 0 ? v : v * 0.8);
            }
        }
        return b;
    }

    bool allFinite (const juce::AudioBuffer<float>& b)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                if (! std::isfinite (b.getSample (ch, i)))
                    return false;
        return true;
    }

    /** Error de la suma de las pistas frente a la entrada, en dB relativos a la entrada. */
    double stemsSumDb (const juce::AudioBuffer<float>& in, const StemSeparator::Stems& stems)
    {
        double e = 0.0, d = 0.0;
        for (int ch = 0; ch < in.getNumChannels(); ++ch)
            for (int i = 0; i < in.getNumSamples(); ++i)
            {
                double s = -in.getSample (ch, i);
                for (const auto& st : stems)
                    if (st != nullptr) s += st->getSample (ch, i);
                d += s * s;
                e += (double) in.getSample (ch, i) * in.getSample (ch, i);
            }
        return db (d, e);
    }

    struct PluginResult
    {
        int slices = 0;
        bool finite = true, continuous = false;
        double sumDb = 0.0, seconds = 0.0;
        juce::String note;
        std::set<int> classes;
    };

    /** El analisis completo del plugin y la suma de los stems tal como se exportan. */
    PluginResult runPlugin (const std::shared_ptr<juce::AudioBuffer<float>>& audio, double sr, double bpm, int bars)
    {
        Recording rec;
        rec.audio = audio;
        rec.sampleRate = sr;
        rec.bpm = bpm;
        rec.bars = bars;

        AnalysisOptions o;
        o.separation = SeparationMode::HQ;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const auto res = DrumAnalyzer::analyze (rec, o);

        PluginResult p;
        p.seconds = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        p.slices = (int) res.slices.size();
        p.note = res.note;
        p.continuous = res.continuousStems;

        Session s;
        s.recording = rec;
        s.recording.layers = res.layers;
        s.slices = res.slices;
        s.pattern = PatternOps::makeOriginal (s.recording, s.slices);
        for (const auto& sl : res.slices)
            p.classes.insert ((int) sl.cls);

        const int n = audio->getNumSamples();
        juce::AudioBuffer<float> sum (audio->getNumChannels(), n);
        sum.clear();
        for (int c : p.classes)
        {
            const auto m = Exporter::render (s, Groove {}, c);
            p.finite = p.finite && allFinite (m);
            for (int ch = 0; ch < sum.getNumChannels(); ++ch)
                sum.addFrom (ch, 0, m, juce::jmin (ch, m.getNumChannels() - 1), 0, juce::jmin (n, m.getNumSamples()));
        }

        double e = 0.0, d = 0.0;
        for (int ch = 0; ch < sum.getNumChannels(); ++ch)
            for (int i = 0; i < n; ++i)
            {
                const double x = audio->getSample (ch, i), y = (double) sum.getSample (ch, i) - x;
                e += x * x;
                d += y * y;
            }
        p.sumDb = db (d, e);
        return p;
    }

    /** Amplitud de una frecuencia en un buffer (Goertzel). */
    double toneLevel (const juce::AudioBuffer<float>& b, double hz, double sr)
    {
        const double w = juce::MathConstants<double>::twoPi * hz / sr, c = 2.0 * std::cos (w);
        double s1 = 0.0, s2 = 0.0;
        const int n = b.getNumSamples();
        for (int i = 0; i < n; ++i)
        {
            const double s = b.getSample (0, i) + c * s1 - s2;
            s2 = s1;
            s1 = s;
        }
        return 2.0 * std::sqrt (juce::jmax (0.0, s1 * s1 + s2 * s2 - c * s1 * s2)) / n;
    }

    void sampleRates (bool quick)
    {
        std::cout << "\nFrecuencias de muestreo y canales (8 compases cortos, analisis completo)\n";
        const double rates[] = { 44100.0, 48000.0, 88200.0, 96000.0 };
        for (double sr : rates)
            for (int channels = 2; channels >= 1; --channels)
            {
                if (quick && (channels == 1 || sr == 88200.0))
                    continue;
                const double bpm = 120.0;
                const int bars = 4;
                const auto audio = makeLoop (sr, channels, (int) std::llround (bars * 4 * sr * 60.0 / bpm), bpm);

                StemSeparator::Stems stems;
                juce::String error;
                const bool ok = StemSeparator::separate (*audio, sr, stems, {}, &error);
                const double direct = ok ? stemsSumDb (*audio, stems) : 0.0;
                const auto p = runPlugin (audio, sr, bpm, bars);

                check (ok && direct < -60.0 && p.sumDb < -60.0 && p.finite && p.note.isEmpty(),
                       juce::String (sr / 1000.0, 1) + " kHz, " + juce::String (channels) + " canal(es): pistas suman "
                           + juce::String (direct, 1) + " dB, stems exportados " + juce::String (p.sumDb, 1) + " dB, "
                           + juce::String (p.slices) + " golpes, " + juce::String (p.seconds, 1) + " s " + p.note);
            }
    }

    void aliasing()
    {
        std::cout << "\nSonido por encima de lo que ve la red\n";
        // 30 kHz a 96 kHz: si llega a la red sin filtrar, reaparece en 14,1 kHz (44,1 - 30).
        const double sr = 96000.0;
        const int n = (int) (6.0 * sr);
        auto tone = std::make_shared<juce::AudioBuffer<float>> (2, n);
        for (int i = 0; i < n; ++i)
            for (int ch = 0; ch < 2; ++ch)
                tone->getWritePointer (ch)[i] = 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 30000.0 * i / sr);

        StemSeparator::Stems stems;
        if (! StemSeparator::separate (*tone, sr, stems))
        {
            check (false, "separar un tono de 30 kHz");
            return;
        }
        double worst = 0.0;
        for (const auto& s : stems)
            if (s != nullptr) worst = juce::jmax (worst, toneLevel (*s, 14100.0, sr));
        const double level = 20.0 * std::log10 (worst / 0.5 + 1.0e-12);
        check (level < -60.0, "tono de 30 kHz: pliegue en 14,1 kHz a " + juce::String (level, 1) + " dB");
    }

    void edgeCases()
    {
        std::cout << "\nCasos limite (separacion y analisis completo)\n";
        const double sr = 44100.0, bpm = 120.0;
        const int seg = DemucsNet::segmentLength;
        const std::pair<const char*, int> lengths[] = {
            { "100 muestras", 100 }, { "una ventana menos una (4095)", 4095 }, { "una ventana (4096)", 4096 }, { "medio segundo", 22050 },
            { "un segmento menos una", seg - 1 }, { "un segmento exacto", seg }, { "un segmento mas una", seg + 1 },
            { "paso de segmento exacto", seg * 3 / 4 * 2 + seg / 4 }, { "dos segmentos mas una", seg * 2 + 1 } };

        for (const auto& [name, n] : lengths)
        {
            const auto audio = makeLoop (sr, 2, n, bpm);
            const int bars = juce::jmax (1, (int) std::llround ((double) n / (sr * 240.0 / bpm)));
            const auto p = runPlugin (audio, sr, (double) n > sr * 240.0 / bpm ? 240.0 * bars * sr / n : 240.0 * sr / n, bars);
            check (p.finite, juce::String (name) + ": " + juce::String (p.slices) + " golpes, suma " + juce::String (p.sumDb, 1)
                                + " dB " + p.note);
        }

        const int n = (int) (4.0 * sr);
        {
            auto silence = std::make_shared<juce::AudioBuffer<float>> (2, n);
            silence->clear();
            StemSeparator::Stems stems;
            const bool ok = StemSeparator::separate (*silence, sr, stems);
            bool clean = ok;
            if (ok)
                for (const auto& s : stems)
                    clean = clean && s != nullptr && allFinite (*s) && s->getMagnitude (0, n) < 1.0e-6f;
            check (clean, "silencio digital: pistas en silencio");
            check (runPlugin (silence, sr, bpm, 2).finite, "silencio digital: analisis completo");
        }
        {
            auto loud = makeLoop (sr, 2, n, bpm);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < n; ++i)
                    loud->getWritePointer (ch)[i] = juce::jlimit (-1.0f, 1.0f, loud->getSample (ch, i) * 40.0f);
            const auto p = runPlugin (loud, sr, bpm, 2);
            check (p.finite && p.sumDb < -60.0, "recortado a 0 dBFS: suma " + juce::String (p.sumDb, 1) + " dB, " + juce::String (p.slices) + " golpes");
        }
        {
            auto quiet = makeLoop (sr, 2, n, bpm);
            quiet->applyGain (0.0001f);
            const auto p = runPlugin (quiet, sr, bpm, 2);
            check (p.finite && p.sumDb < -60.0, "a -80 dB: suma " + juce::String (p.sumDb, 1) + " dB, " + juce::String (p.slices) + " golpes");
        }
        {
            auto bad = makeLoop (sr, 2, n, bpm);
            bad->getWritePointer (0)[n / 2] = std::numeric_limits<float>::quiet_NaN();
            bad->getWritePointer (1)[n / 3] = std::numeric_limits<float>::infinity();
            StemSeparator::Stems stems;
            const bool ok = StemSeparator::separate (*bad, sr, stems);
            bool finite = ok;
            if (ok)
                for (const auto& s : stems)
                    finite = finite && s != nullptr && allFinite (*s);
            check (finite, "un NaN y un infinito en la entrada: las pistas siguen siendo validas");
        }
    }

    void cancelling()
    {
        std::cout << "\nCancelacion\n";
        const double sr = 44100.0;
        const auto audio = makeLoop (sr, 2, (int) (40.0 * sr), 120.0);
        std::atomic<bool> stop { false };
        std::atomic<double> stoppedAt { 0.0 };
        StemSeparator::Stems stems;
        std::thread t ([&]
        {
            StemSeparator::separate (*audio, sr, stems, [&] (float) { return ! stop.load(); });
            stoppedAt = juce::Time::getMillisecondCounterHiRes();
        });
        juce::Thread::sleep (2000);
        stop = true;
        const auto asked = juce::Time::getMillisecondCounterHiRes();
        t.join();
        const double wait = (stoppedAt.load() - asked) / 1000.0;
        check (wait < 8.0, "se para " + juce::String (wait, 2) + " s despues de pedirlo");
    }

    void memoryAndTime()
    {
        std::cout << "\nMemoria y tiempo (16 compases a 60 BPM, 48 kHz, estereo: 64 s)\n";
        const double sr = 48000.0, bpm = 60.0;
        const int bars = 16;
        const auto audio = makeLoop (sr, 2, (int) std::llround (bars * 4 * sr * 60.0 / bpm), bpm);
        const auto p = runPlugin (audio, sr, bpm, bars);
        check (p.finite && p.sumDb < -60.0, juce::String (p.seconds, 1) + " s, " + juce::String (p.slices) + " golpes, suma "
                                               + juce::String (p.sumDb, 1) + " dB, pico de memoria " + juce::String (peakMemoryMb(), 0) + " MB");
    }

    /** Reparto de la CPU con el DAW: unos hilos ocupados y un hilo normal que cada 5,8 ms (256 muestras)
        tiene que hacer 2 ms de trabajo, como un motor de audio sin prioridad especial: el peor caso. */
    struct Sharing { double missedPercent = 0.0, worstMs = 0.0, hqSeconds = 0.0; };

    Sharing dawDuring (int busyThreads, bool withHq)
    {
        using Clock = std::chrono::steady_clock;
        const auto ms = [] (Clock::time_point a, Clock::time_point b)
        {
            return std::chrono::duration<double, std::milli> (b - a).count();
        };
        const auto spin = [] (long long n)
        {
            volatile double x = 1.0;
            for (long long k = 0; k < n; ++k)
                x = x * 1.0000001 + 1.0e-9;
        };

        // Cuantas vueltas son 2 ms en esta maquina, sin nadie mas
        const auto c0 = Clock::now();
        spin (2000000);
        const auto workLoops = (long long) (2000000.0 * 2.0 / juce::jmax (0.001, ms (c0, Clock::now())));

        std::atomic<bool> stop { false };
        std::vector<std::thread> pool;
        for (int i = 0; i < busyThreads; ++i)
            pool.emplace_back ([&]
            {
                volatile double x = 1.0;
                while (! stop.load (std::memory_order_relaxed))
                    x = x * 1.0000001 + 1.0e-9;
            });

        Sharing r;
        long long blocks = 0, missed = 0;
        std::thread audio ([&]
        {
            const auto period = std::chrono::microseconds (5805);
            auto next = Clock::now();
            while (! stop.load())
            {
                next += period;
                spin (workLoops);
                const auto end = Clock::now();
                ++blocks;
                if (end > next)
                {
                    ++missed;
                    r.worstMs = juce::jmax (r.worstMs, ms (next, end));
                    next = end;
                }
                else
                {
                    while (Clock::now() < next)
                        std::this_thread::yield();
                }
            }
        });

        const auto t0 = Clock::now();
        if (withHq)
        {
            const double sr = 44100.0;
            const auto loop = makeLoop (sr, 2, (int) (16.0 * sr), 120.0);
            StemSeparator::Stems stems;
            StemSeparator::separate (*loop, sr, stems, [&] (float)
            {
                return ms (t0, Clock::now()) < 120000.0;
            });
            r.hqSeconds = ms (t0, Clock::now()) / 1000.0;
        }
        else
        {
            juce::Thread::sleep (5000);
        }
        stop = true;
        audio.join();
        for (auto& t : pool)
            t.join();
        r.missedPercent = 100.0 * (double) missed / (double) juce::jmax (1LL, blocks);
        return r;
    }

    void sharingCpu()
    {
        std::cout << "\nReparto de la CPU con un DAW (16 s de audio; bloques de audio que llegan tarde)\n";
        const int cores = (int) std::thread::hardware_concurrency();
        for (const int busy : { 0, cores / 2 })
        {
            const auto quiet = dawDuring (busy, false);
            const auto hq = dawDuring (busy, true);
            std::cout << "  " << busy << " hilos ocupados: sin HQ " << juce::String (quiet.missedPercent, 2) << " % (peor "
                      << juce::String (quiet.worstMs, 1) << " ms), con HQ " << juce::String (hq.missedPercent, 2) << " % (peor "
                      << juce::String (hq.worstMs, 1) << " ms), HQ tarda " << juce::String (hq.hqSeconds, 1) << " s" << std::endl;
        }
    }

    void savingTheProject()
    {
        std::cout << "\nGuardar el proyecto (HQ, 16 compases a 120 BPM, 44,1 kHz, estereo: 32 s)\n";
        const double sr = 44100.0, bpm = 120.0;
        const int bars = 16;
        Session s;
        s.recording.audio = makeLoop (sr, 2, (int) std::llround (bars * 4 * sr * 60.0 / bpm), bpm);
        s.recording.sampleRate = sr;
        s.recording.bpm = bpm;
        s.recording.bars = bars;
        AnalysisOptions o;
        o.separation = SeparationMode::HQ;
        const auto res = DrumAnalyzer::analyze (s.recording, o);
        s.recording.layers = res.layers;
        s.slices = res.slices;
        s.pattern = PatternOps::makeOriginal (s.recording, s.slices);

        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        juce::MemoryOutputStream stream;
        SessionIO::toValueTree (s).writeToStream (stream);
        const auto seconds = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        const double mb = (double) stream.getDataSize() / (1024.0 * 1024.0);
        check (seconds < 3.0, "guardar: " + juce::String (seconds, 2) + " s, " + juce::String (mb, 1) + " MB");
    }

    void realLoops (const juce::File& folder)
    {
        std::cout << "\nBucles reales (" << folder.getFullPathName() << ")\n";
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        auto files = folder.findChildFiles (juce::File::findFiles, false, "*.wav");
        files.sort();
        for (const auto& f : files)
        {
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
            if (r == nullptr)
                continue;
            auto audio = std::make_shared<juce::AudioBuffer<float>> ((int) r->numChannels, (int) r->lengthInSamples);
            r->read (audio.get(), 0, (int) r->lengthInSamples, 0, true, true);

            // "..._115.wav": el tempo va al final del nombre
            const double bpm = f.getFileNameWithoutExtension().fromLastOccurrenceOf ("_", false, false).getDoubleValue();
            const double barLength = r->sampleRate * 240.0 / (bpm > 0.0 ? bpm : 120.0);
            const int bars = juce::jmax (1, (int) std::llround ((double) audio->getNumSamples() / barLength));
            const auto p = runPlugin (audio, r->sampleRate, 240.0 * bars * r->sampleRate / audio->getNumSamples(), bars);

            juce::String classes;
            for (int c : p.classes)
                classes << getClassName ((DrumClass) c) << " ";
            std::cout << "  " << f.getFileName() << ": " << r->sampleRate << " Hz, " << p.slices << " golpes, suma "
                      << juce::String (p.sumDb, 1) << " dB, " << juce::String (p.seconds, 1) << " s, " << classes << std::endl;
        }
    }
}

int main (int argc, char* argv[])
{
    const OwnUserData ownData;   // nunca los datos de quien la pasa
    juce::File loops;
    bool quick = false, onlyCpu = false;
    for (int i = 1; i + 1 < argc; i += 2)
    {
        const juce::String k (argv[i]), v (argv[i + 1]);
        if (k == "--bucles") loops = juce::File (v);
        else if (k == "--rapido") quick = v.getIntValue() != 0;
        else if (k == "--cpu") onlyCpu = v.getIntValue() != 0;
    }

    if (! StemSeparator::isModelAvailable())
    {
        std::cout << "No encuentro htdemucs_drums.bsnn\n";
        return 1;
    }
    std::cout << "Modelo: " << StemSeparator::findModelFile().getFullPathName() << std::endl;

    if (onlyCpu)
    {
        sharingCpu();
        return 0;
    }

    sampleRates (quick);
    aliasing();
    edgeCases();
    cancelling();
    sharingCpu();
    savingTheProject();
    if (! quick)
        memoryAndTime();
    if (loops.isDirectory())
        realLoops (loops);

    std::cout << "\n" << (failures == 0 ? juce::String ("TODO CORRECTO") : juce::String (failures) + " FALLO(S)") << std::endl;
    return failures == 0 ? 0 : 1;
}
