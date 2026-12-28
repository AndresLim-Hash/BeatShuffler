// Comprueba la carga de archivos de audio (lo que hace el plugin al soltar un clip):
// formatos, frecuencias, canales, archivos malos, y si acierta el tempo y los compases.
//
// Uso: BeatShufflerDropCheck [--bucles <carpeta con wav con el tempo en el nombre>] [--proyecto <bpm>]
//                            [--max N] [--compases N]
// --bucles mide el tempo sin mirar el nombre (como un archivo sin tempo en un proyecto a otro tempo).
// Con --compases N corta cada archivo a N compases, y mide el caso del loop.

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/AudioFileLoader.h"
#include "OwnUserData.h"
#include <algorithm>
#include <iostream>
#include <random>

using namespace bs;
using namespace bs::AudioFileLoader;

namespace
{
    int failures = 0;

    void report (bool ok, const juce::String& what)
    {
        if (! ok)
            ++failures;
        std::cout << "  [" << (ok ? "OK" : "MAL") << "]    " << what << std::endl;
    }

    /** Un ritmo sencillo: bombo en 1 y 3, caja en 2 y 4, hat en corcheas. */
    juce::AudioBuffer<float> makeBeat (double sr, int channels, double bpm, int bars)
    {
        const double beat = sr * 60.0 / bpm;
        const int n = (int) std::llround (beat * 4.0 * bars);
        juce::AudioBuffer<float> b (channels, n);
        b.clear();
        std::mt19937 rng (1);
        std::uniform_real_distribution<float> noise (-1.0f, 1.0f);

        const auto hit = [&] (double at, double hz, float level, double decay, float noisy)
        {
            for (int i = 0; i < (int) (0.3 * sr) && (int) at + i < n; ++i)
            {
                const double t = i / sr;
                const float v = level * (float) std::exp (-t * decay)
                              * ((1.0f - noisy) * (float) std::sin (juce::MathConstants<double>::twoPi * hz * t) + noisy * noise (rng));
                for (int ch = 0; ch < channels; ++ch)
                    b.addSample (ch, (int) at + i, v);
            }
        };

        for (int q = 0; q < bars * 4; ++q)
        {
            hit (q * beat, q % 2 == 0 ? 60.0 : 200.0, 0.7f, q % 2 == 0 ? 18.0 : 25.0, q % 2 == 0 ? 0.0f : 0.7f);
            hit (q * beat, 0.0, 0.15f, 80.0, 1.0f);
            hit ((q + 0.5) * beat, 0.0, 0.15f, 80.0, 1.0f);
        }
        return b;
    }

    juce::File temp;

    juce::File write (const juce::String& name, const juce::AudioBuffer<float>& audio, double sr, int bits = 24)
    {
        const auto file = temp.getChildFile (name);
        file.deleteFile();
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        auto* format = formats.findFormatForFileExtension (file.getFileExtension());
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        const auto options = juce::AudioFormatWriterOptions{}.withSampleRate (sr)
                                                             .withNumChannels (audio.getNumChannels())
                                                             .withBitsPerSample (bits);
        if (auto writer = format->createWriterFor (stream, options))
            writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
        return file;
    }

    Recording loadOk (const juce::File& file, const Context& c, juce::String& source, juce::String& error)
    {
        Recording r;
        error = AudioFileLoader::check (file);
        if (error.isEmpty())
            error = load (file, c, r, source);
        return r;
    }

    void formatsAndRates()
    {
        std::cout << "\nFormatos, frecuencias y canales (120 BPM, 4 compases)\n";
        const Context project { 120.0, 48000.0, 4, 4 };

        for (const auto& [name, bits] : std::vector<std::pair<juce::String, int>> { { "a.wav", 16 }, { "b.wav", 24 }, { "c.wav", 32 },
                                                                                    { "d.aif", 24 }, { "e.aiff", 16 }, { "f.flac", 24 }, { "g.ogg", 16 } })
        {
            juce::String source, error;
            const auto r = loadOk (write (name, makeBeat (48000.0, 2, 120.0, 4), 48000.0, bits), project, source, error);
            report (error.isEmpty() && r.bars == 4 && std::abs (r.bpm - 120.0) < 0.01 && r.audio != nullptr && r.audio->getNumChannels() == 2,
                   name + " " + juce::String (bits) + " bits: " + (error.isNotEmpty() ? error : juce::String (r.bars) + " compases, " + juce::String (r.bpm, 1) + " BPM, " + source));
        }

        for (const double fileRate : { 22050.0, 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            juce::String source, error;
            const auto r = loadOk (write ("rate.wav", makeBeat (fileRate, 2, 120.0, 4), fileRate), project, source, error);
            const int expected = (int) std::llround (8.0 * 48000.0);
            report (error.isEmpty() && r.sampleRate == 48000.0 && r.audio->getNumSamples() == expected,
                   juce::String (fileRate, 0) + " Hz en un proyecto a 48 kHz: " + juce::String (r.audio != nullptr ? r.audio->getNumSamples() : 0) + " muestras");
        }

        for (const int channels : { 1, 2, 6 })
        {
            juce::String source, error;
            const auto r = loadOk (write ("ch.wav", makeBeat (48000.0, channels, 120.0, 4), 48000.0), project, source, error);
            report (error.isEmpty() && r.audio->getNumChannels() == juce::jmin (2, channels) && r.audio->getMagnitude (0, 0, r.audio->getNumSamples()) > 0.1f,
                   juce::String (channels) + " canales: se cargan " + juce::String (r.audio != nullptr ? r.audio->getNumChannels() : 0));
        }
    }

    void badFiles()
    {
        std::cout << "\nArchivos que no valen\n";
        const Context project { 120.0, 44100.0, 4, 4 };

        const auto text = temp.getChildFile ("texto.txt");
        text.replaceWithText ("hola");
        report (AudioFileLoader::check (text).isNotEmpty(), "un .txt: " + AudioFileLoader::check (text));

        const auto fake = temp.getChildFile ("falso.wav");
        fake.replaceWithText ("esto no es un wav");
        report (AudioFileLoader::check (fake).isNotEmpty(), "un .wav que no lo es: " + AudioFileLoader::check (fake));

        const auto empty = temp.getChildFile ("vacio.wav");
        empty.replaceWithData ("", 0);
        report (AudioFileLoader::check (empty).isNotEmpty(), "un .wav vacio: " + AudioFileLoader::check (empty));

        report (AudioFileLoader::check (temp).isNotEmpty(), "una carpeta: " + AudioFileLoader::check (temp));
        report (AudioFileLoader::check (temp.getChildFile ("no_existe.wav")).isNotEmpty(), "un archivo borrado");

        juce::AudioBuffer<float> tiny (2, 100);
        tiny.clear();
        const auto shortFile = write ("corto.wav", tiny, 44100.0);
        report (AudioFileLoader::check (shortFile).isNotEmpty(), "100 muestras: " + AudioFileLoader::check (shortFile));

        juce::AudioBuffer<float> quiet (2, 44100);
        quiet.clear();
        juce::String source, error;
        loadOk (write ("silencio.wav", quiet, 44100.0), project, source, error);
        report (error.isNotEmpty(), "silencio: " + error);

        // WAV cortado a la mitad: la cabecera dice mas de lo que hay
        const auto whole = write ("entero.wav", makeBeat (44100.0, 2, 120.0, 4), 44100.0);
        juce::MemoryBlock data;
        whole.loadFileAsData (data);
        const auto cut = temp.getChildFile ("cortado.wav");
        cut.replaceWithData (data.getData(), data.getSize() / 2);
        loadOk (cut, project, source, error);
        report (error.contains ("incompleto"), "WAV cortado a la mitad: " + error);

        auto bad = makeBeat (44100.0, 2, 120.0, 2);
        bad.setSample (0, 1000, std::numeric_limits<float>::quiet_NaN());
        bad.setSample (1, 2000, std::numeric_limits<float>::infinity());
        const auto rn = loadOk (write ("nan.wav", bad, 44100.0, 32), project, source, error);
        bool finite = rn.isValid();
        if (finite)
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < rn.audio->getNumSamples(); ++i)
                    finite = finite && std::isfinite (rn.audio->getSample (ch, i));
        report (finite, "NaN e infinito dentro del archivo: salen limpios");
    }

    /** El MP3 pone un silencio delante y otro detras. Un pulso en cada negra tiene que caer en su sitio, y el
        compas tiene que durar lo justo. */
    void mp3()
    {
        std::cout << "\nMP3: los golpes entran a tiempo\n";
        const juce::File folder (BEATSHUFFLER_TEST_DATA);
        const Context project { 120.0, 0.0, 4, 4 };

        for (const auto& [name, rate] : std::vector<std::pair<juce::String, int>> { { "pulsos_44k.mp3", 44100 }, { "pulsos_22k.mp3", 22050 } })
        {
            juce::MemoryBlock whole;
            folder.getChildFile (name).loadFileAsData (whole);
            report (whole.getSize() > 1000, name + ": " + juce::String ((int) whole.getSize()) + " bytes");
            if (whole.getSize() <= 1000)
                continue;

            const auto run = [&] (const juce::String& what, const juce::MemoryBlock& data, int beats, int lateBy, const juce::String& fileName = "prueba.mp3")
            {
                const auto file = temp.getChildFile (fileName);
                file.replaceWithData (data.getData(), data.getSize());
                juce::String source, error;
                const auto r = loadOk (file, project, source, error);
                const int beat = rate / 2;
                int worst = 0;
                bool ok = error.isEmpty() && r.sampleRate == rate && r.audio->getNumSamples() == beat * 4 * r.bars && r.bars == 1;

                for (int q = 0; ok && q < beats; ++q)
                {
                    const float* x = r.audio->getReadPointer (0) + q * beat;
                    const int peak = (int) (std::max_element (x, x + beat, [] (float a, float b) { return std::abs (a) < std::abs (b); }) - x);
                    worst = juce::jmax (worst, std::abs (peak - lateBy));
                    ok = std::abs (x[peak]) > 0.4f;
                }
                report (ok && worst <= 3, name + ", " + what + ": " + (error.isNotEmpty() ? error : "se separa " + juce::String (worst) + " muestras de su sitio, " + juce::String (r.bars) + " compas"));
            };

            run ("entero", whole, 4, 0);

            // Con caratula delante (los bytes de dentro parecen una trama) y la etiqueta antigua detras
            juce::MemoryBlock tags;
            const juce::uint8 id3[] = { 'I', 'D', '3', 4, 0, 0, 0, 0, 40, 5 };
            tags.append (id3, sizeof (id3));
            for (int i = 0; i < 40 * 128 + 5; ++i)
                tags.append (i % 2 == 0 ? "\xff" : "\xfb", 1);
            tags.append (whole.getData(), whole.getSize());
            tags.append ("TAG", 3);
            tags.append (juce::MemoryBlock (125, true).getData(), 125);
            run ("con etiquetas", tags, 4, 0);

            // Sin la trama de datos no se sabe lo que anadio LAME (576) ni la duracion justa: solo se quita lo
            // del descodificador, y el tempo lo tiene que decir el nombre
            const auto* d = static_cast<const juce::uint8*> (whole.getData());
            size_t next = 4;
            while (next + 2 < whole.getSize() && ! (d[next] == d[0] && d[next + 1] == d[1] && (d[next + 2] & 12) == (d[2] & 12)))
                ++next;
            run ("sin el dato de LAME", { d + next, whole.getSize() - next }, 3, 576, "prueba 120 BPM.mp3");

            run ("cortado a tres cuartos", { d, whole.getSize() * 3 / 4 }, 2, 0, "prueba 120 BPM.mp3");
        }
    }

    void names()
    {
        std::cout << "\nTempo escrito en el nombre\n";
        struct Case { const char* name; double bpm; bool isExplicit; };
        for (const auto& c : std::vector<Case> { { "Funk 92 BPM", 92, true }, { "Funk_92bpm_loop", 92, true }, { "loop bpm128", 128, true }, { "174_BPM_jungle", 174, true },
                                                 { "TL_Loops_Drums_Disco_44_02_115", 115, false }, { "Loop 120", 120, false }, { "Kick_01", 0, false },
                                                 { "Take 12", 0, false }, { "Drums", 0, false }, { "Beat3000", 0, false } })
        {
            bool isExplicit = false;
            const double bpm = tempoFromName (c.name, isExplicit);
            report (std::abs (bpm - c.bpm) < 0.01 && isExplicit == c.isExplicit, juce::String (c.name) + ": " + juce::String (bpm, 0));
        }
    }

    void timing()
    {
        std::cout << "\nTempo y compases\n";
        juce::String source, error;
        const auto run = [&] (const juce::String& name, double fileBpm, int bars, double hostBpm, double wantBpm, int wantBars, const juce::String& wantSource)
        {
            const Context c { hostBpm, 44100.0, 4, 4 };
            const auto r = loadOk (write (name, makeBeat (44100.0, 2, fileBpm, bars), 44100.0), c, source, error);
            report (error.isEmpty() && std::abs (r.bpm - wantBpm) < 0.5 && r.bars == wantBars && source == wantSource
                       && r.audio->getNumSamples() == (int) std::llround (r.lengthInQuarters() * r.samplesPerQuarter()),
                   name + " en proyecto a " + juce::String (hostBpm, 0) + ": " + juce::String (r.bpm, 1) + " BPM, " + juce::String (r.bars) + " compases, " + source);
        };

        run ("Disco_115.wav", 115.0, 8, 120.0, 115.0, 8, "del nombre");
        run ("Jungle 170 BPM.wav", 170.0, 4, 120.0, 170.0, 4, "del nombre");
        run ("clip.wav", 120.0, 4, 120.0, 120.0, 4, "del proyecto");
        run ("clip.wav", 96.0, 3, 96.0, 96.0, 3, "del proyecto");
        run ("sin_tempo.wav", 90.0, 4, 120.0, 90.0, 4, "estimado");
        run ("sin_tempo.wav", 140.0, 2, 120.0, 140.0, 2, "estimado");
        run ("Take 101.wav", 120.0, 4, 120.0, 120.0, 4, "del proyecto");    // 101 no encaja con la duracion

        // Con cola al final: el tempo del nombre se mantiene y la cola se recorta
        auto tail = makeBeat (44100.0, 2, 100.0, 4);
        tail.setSize (2, tail.getNumSamples() + 22050, true, true);
        const Context c { 120.0, 44100.0, 4, 4 };
        const auto r = loadOk (write ("Cola_100.wav", tail, 44100.0), c, source, error);
        report (error.isEmpty() && r.bars == 4 && std::abs (r.bpm - 100.0) < 0.01, "medio segundo de cola: " + juce::String (r.bars) + " compases");

        // Un golpe suelto cabe en un compas
        juce::AudioBuffer<float> shot (2, 22050);
        shot.clear();
        for (int i = 0; i < 4000; ++i)
            shot.setSample (0, i, 0.5f * (float) std::sin (i * 0.02));
        const auto one = loadOk (write ("golpe.wav", shot, 44100.0), c, source, error);
        report (error.isEmpty() && one.bars == 1 && std::abs (one.bpm - 120.0) < 0.01, "un golpe de medio segundo: " + juce::String (one.bars) + " compas a " + juce::String (one.bpm, 1) + " BPM");

        // Compas de 3/4: 4 compases a 120 son 6 s
        const Context waltz { 120.0, 44100.0, 3, 4 };
        juce::AudioBuffer<float> six (2, 6 * 44100);
        six.clear();
        six.setSample (0, 0, 0.9f);
        const auto w = loadOk (write ("vals.wav", six, 44100.0), waltz, source, error);
        report (error.isEmpty() && w.bars == 4 && w.numerator == 3, "proyecto en 3/4: " + juce::String (w.bars) + " compases");
    }

    /** Mide el tempo sin mirar el nombre. */
    void measure (const juce::File& folder, double hostBpm, int maxFiles, int barsToCut)
    {
        std::cout << "\nTempo sin mirar el nombre (" << folder.getFullPathName() << "), proyecto a " << hostBpm << " BPM\n";
        auto files = folder.findChildFiles (juce::File::findFiles, true, "*.wav");
        files.sort();
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();

        std::mt19937 rng (7);
        std::shuffle (files.begin(), files.end(), rng);

        int total = 0, exact = 0, octave = 0, barsRight = 0;
        for (const auto& f : files)
        {
            if (total >= maxFiles)
                break;
            // "..._115.wav" o "5_funk-groove5_84_beat_4-4.wav"
            auto name = f.getFileNameWithoutExtension();
            if (name.contains ("_beat_"))
                name = name.upToFirstOccurrenceOf ("_beat_", false, false);
            const double truth = name.fromLastOccurrenceOf ("_", false, false).getDoubleValue();
            if (truth < 40.0)
                continue;

            std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
            if (r == nullptr)
                continue;

            int length = (int) juce::jmin<juce::int64> (r->lengthInSamples, (juce::int64) (r->sampleRate * 127.3));
            if (barsToCut > 0)
            {
                const int cut = (int) std::llround (barsToCut * 240.0 / truth * r->sampleRate);
                if (cut > length)
                    continue;
                length = cut;
            }
            juce::AudioBuffer<float> audio ((int) juce::jmin (2u, r->numChannels), length);
            r->read (&audio, 0, length, 0, true, audio.getNumChannels() > 1);

            const Context c { hostBpm, r->sampleRate, 4, 4 };
            const auto t = findTiming (audio, r->sampleRate, 0.0, false, 0.0, c);
            const double ratio = t.bpm / truth;
            const bool ok = std::abs (ratio - 1.0) < 0.02;
            const bool related = ok || std::abs (ratio - 2.0) < 0.04 || std::abs (ratio - 0.5) < 0.01
                              || std::abs (ratio - 1.5) < 0.03 || std::abs (ratio - 2.0 / 3.0) < 0.015;
            ++total;
            exact += ok ? 1 : 0;
            octave += related ? 1 : 0;
            barsRight += barsToCut > 0 && t.bars == barsToCut ? 1 : 0;
            if (total <= 12 || ! related)
                std::cout << "  " << f.getFileName() << ": real " << truth << ", sale " << juce::String (t.bpm, 1) << " (" << t.bars << " compases)" << std::endl;
        }

        std::cout << "  " << total << " archivos: tempo correcto " << juce::String (100.0 * exact / juce::jmax (1, total), 1)
                  << " %, con doble, mitad o 3/2 " << juce::String (100.0 * octave / juce::jmax (1, total), 1) << " %";
        if (barsToCut > 0)
            std::cout << ", compases correctos " << juce::String (100.0 * barsRight / juce::jmax (1, total), 1) << " %";
        std::cout << std::endl;
    }
}

namespace
{
    /** El clip seleccionado en Live: solo su trozo del archivo, muestra a muestra. */
    void liveClips()
    {
        std::cout << "\nEl trozo que usa un clip de Live\n";
        const Context project { 97.0, 0.0, 4, 4 };
        const auto song = makeBeat (44100.0, 2, 120.0, 8);      // 16 segundos, 2 por compas
        const auto file = write ("Loop_140.wav", song, 44100.0);

        const auto get = [&] (const Region& region, Recording& r, juce::String& source, const juce::File& from)
        {
            const auto error = AudioFileLoader::check (from, &region);
            return error.isNotEmpty() ? error : load (from, project, r, source, &region);
        };
        const auto same = [&] (const Recording& r, int at, int in, int n, float tolerance = 1.0e-6f)
        {
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < n; ++i)
                    if (std::abs (r.audio->getSample (ch, at + i) - song.getSample (ch, in + i)) > tolerance)
                        return false;
            return true;
        };

        Recording r;
        juce::String source;
        auto error = get ({ 4.0, 8.0, 120.0 }, r, source, file);
        report (error.isEmpty() && r.bars == 2 && r.bpm == 120.0 && r.audio->getNumSamples() == 4 * 44100 && same (r, 0, 4 * 44100, 4 * 44100) && source == "del clip de Live",
                "dos compases de la mitad, con el tempo del clip y no el del nombre: " + error + juce::String (r.bars) + " compases, " + juce::String (r.bpm, 1) + ", " + source);

        error = get ({ 0.0, 16.0, 120.0 }, r, source, file);
        report (error.isEmpty() && r.bars == 8 && same (r, 0, 0, 16 * 44100), "el archivo entero");

        error = get ({ -1.0, 3.0, 120.0 }, r, source, file);
        report (error.isEmpty() && r.bars == 2 && r.audio->getMagnitude (0, 44100) == 0.0f && same (r, 44100, 0, 3 * 44100), "empieza antes del audio: silencio delante");

        error = get ({ 14.0, 18.0, 120.0 }, r, source, file);
        report (error.isEmpty() && r.bars == 2 && same (r, 0, 14 * 44100, 2 * 44100) && r.audio->getMagnitude (2 * 44100, 2 * 44100) == 0.0f, "acaba despues del audio: silencio detras");

        error = get ({ 0.0, 8.0, 0.0 }, r, source, file);
        report (error.isEmpty() && source != "del clip de Live", "sin warp, el tempo se busca como siempre: " + juce::String (r.bpm, 1) + " " + source);

        report (get ({ 20.0, 24.0, 120.0 }, r, source, file).isNotEmpty(), "fuera del audio: " + get ({ 20.0, 24.0, 120.0 }, r, source, file));
        report (get ({ -8.0, -4.0, 120.0 }, r, source, file).isNotEmpty(), "todo antes del audio: se avisa");
        report (get ({ 4.0, 4.01, 120.0 }, r, source, file).isNotEmpty(), "un trozo de nada: se avisa");

        // Un trozo de una cancion mas larga de lo que se admite entera
        juce::AudioBuffer<float> lengthy (1, 8000 * 660);
        lengthy.clear();
        for (int i = 0; i < 8; ++i)
            lengthy.setSample (0, 8000 * 640 + i * 4000, 0.8f);
        const auto big = write ("larga.wav", lengthy, 8000.0, 16);
        error = get ({ 640.0, 644.0, 120.0 }, r, source, big);
        report (AudioFileLoader::check (big).isNotEmpty() && error.isEmpty() && r.bars == 2 && r.audio->getSample (0, 0) > 0.7f && r.audio->getSample (0, 4000) > 0.7f,
                "un trozo del minuto 10 de un archivo de 11: " + error + juce::String (r.bars) + " compases");

        // MP3: el mismo sitio que en el archivo entero
        const auto mp3File = juce::File (BEATSHUFFLER_TEST_DATA).getChildFile ("pulsos_44k.mp3");
        Recording whole, part;
        error = load (mp3File, project, whole, source) + get ({ 0.5, 1.5, 120.0 }, part, source, mp3File);
        float worst = error.isEmpty() ? 0.0f : 1.0f;
        for (int i = 0; error.isEmpty() && i < 44100; ++i)
            worst = juce::jmax (worst, std::abs (part.audio->getSample (0, i) - whole.audio->getSample (0, 22050 + i)));
        report (worst < 1.0e-6f, "en un MP3 cae en la misma muestra: " + error + juce::String (worst, 8));
    }
}

int main (int argc, char* argv[])
{
    const OwnUserData ownData;   // nunca los datos de quien la pasa
    juce::File loops;
    double hostBpm = 120.0;
    int maxFiles = 200, barsToCut = 0;

    for (int i = 1; i + 1 < argc; i += 2)
    {
        const juce::String k (argv[i]), v (argv[i + 1]);
        if (k == "--bucles") loops = juce::File (v);
        else if (k == "--proyecto") hostBpm = v.getDoubleValue();
        else if (k == "--max") maxFiles = v.getIntValue();
        else if (k == "--compases") barsToCut = v.getIntValue();
    }

    if (loops.isDirectory())
    {
        measure (loops, hostBpm, maxFiles, barsToCut);
        return 0;
    }

    temp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("BeatShufflerDropCheck");
    temp.deleteRecursively();
    temp.createDirectory();

    formatsAndRates();
    badFiles();
    mp3();
    names();
    timing();
    liveClips();

    temp.deleteRecursively();
    std::cout << "\n" << (failures == 0 ? juce::String ("TODO CORRECTO") : juce::String (failures) + " FALLO(S)") << std::endl;
    return failures == 0 ? 0 : 1;
}
