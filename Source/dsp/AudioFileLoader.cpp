#include "dsp/AudioFileLoader.h"
#include "dsp/StemSeparator.h"
#include <cmath>
#include <cstring>

namespace bs
{
namespace AudioFileLoader
{

namespace
{
    constexpr double slowestBpm = 60.0, fastestBpm = 200.0;

    double barSeconds (double bpm, const Context& c)
    {
        return 60.0 / bpm * c.numerator * 4.0 / c.denominator;
    }

    /** Fuerza de los ataques cada 5 ms y su autocorrelacion. */
    class Periodicity
    {
    public:
        Periodicity (const juce::AudioBuffer<float>& audio, double sampleRate)
        {
            const int hop = juce::jmax (1, (int) std::lround (sampleRate / 200.0));
            frameRate = sampleRate / hop;
            const int frames = audio.getNumSamples() / hop;
            std::vector<float> flux ((size_t) juce::jmax (0, frames));
            double previous = 0.0;

            for (int f = 0; f < frames; ++f)
            {
                double energy = 0.0;
                for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                {
                    const float* x = audio.getReadPointer (ch) + f * hop;
                    for (int i = 0; i < hop; ++i)
                        energy += (double) x[i] * x[i];
                }
                const double level = std::log1p (1000.0 * std::sqrt (energy / hop));
                flux[(size_t) f] = (float) juce::jmax (0.0, level - previous);
                previous = level;
            }

            double mean = 0.0;
            for (auto v : flux) mean += v;
            mean /= juce::jmax<size_t> (1, flux.size());
            for (auto& v : flux) v -= (float) mean;

            // Hasta cuatro pulsos del tempo mas lento, sin pasar de lo que da de si la grabacion
            const int maxLag = juce::jmin ((int) flux.size() - 1, (int) std::ceil (frameRate * 60.0 / slowestBpm * 4.0) + 2);
            acf.assign ((size_t) juce::jmax (0, maxLag + 1), 0.0f);

            for (int lag = 0; lag <= maxLag; ++lag)
            {
                double sum = 0.0;
                const int n = (int) flux.size() - lag;
                for (int i = 0; i < n; ++i)
                    sum += (double) flux[(size_t) i] * flux[(size_t) (i + lag)];
                acf[(size_t) lag] = (float) (sum / juce::jmax (1, n));
            }

            if (! acf.empty() && acf[0] > 0.0f)
            {
                const float zero = acf[0];
                for (auto& v : acf) v /= zero;
            }
        }

        double at (double lag) const
        {
            const int i = (int) lag;
            if (i < 0 || i + 1 >= (int) acf.size())
                return 0.0;
            const double frac = lag - i;
            return acf[(size_t) i] * (1.0 - frac) + acf[(size_t) i + 1] * frac;
        }

        /** Lo bien que encajan los ataques con este tempo, antes de la preferencia de tempo. */
        double fit (double bpm) const
        {
            const double beat = frameRate * 60.0 / bpm;
            double sum = at (beat) + at (beat * 2.0) + at (beat * 4.0);
            sum += 0.5 * at (beat * 0.5);       // las corcheas ayudan; las negras mandan
            return sum;
        }

        double score (double bpm, double nearBpm) const
        {
            const double octaves = std::log2 (bpm / nearBpm);
            return juce::jmax (0.0, fit (bpm)) * std::exp (-0.5 * octaves * octaves / (0.8 * 0.8));
        }

        bool isUsable() const noexcept { return acf.size() > 8 && acf[0] > 0.0f; }

    private:
        double frameRate = 200.0;
        std::vector<float> acf;
    };

    double bestTempo (const Periodicity& p, double nearBpm, double* bestScore = nullptr)
    {
        double best = 0.0, top = -1.0;

        for (double bpm = slowestBpm; bpm <= fastestBpm; bpm += 0.25)
            if (const double s = p.score (bpm, nearBpm); s > top)
            {
                top = s;
                best = bpm;
            }

        if (bestScore != nullptr)
            *bestScore = top;
        return best;
    }

    /** Compases enteros de ese tempo en esa duracion, o 0. Margen y cola admitida al final, en compases. */
    int wholeBars (double seconds, double bpm, const Context& c, double margin, double tail)
    {
        const double bars = seconds / barSeconds (bpm, c);
        const int whole = juce::jmax (1, (int) std::floor (bars + margin));
        return bars >= whole - margin && bars <= whole + juce::jmax (margin, tail) ? whole : 0;
    }

    const juce::StringArray& readableExtensions()
    {
        static const juce::StringArray list = []
        {
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            return juce::StringArray::fromTokens (formats.getWildcardForAllFormats().replace ("*", {}), ";", {});
        }();
        return list;
    }

    struct Mp3Header
    {
        bool isValid = false, isMpeg1 = false, isMono = false;
        int bytes = 0, samples = 0, rate = 0;
    };

    Mp3Header readMp3Header (const juce::uint8* d)
    {
        const auto h = juce::ByteOrder::bigEndianInt (d);
        const int version = (h >> 19) & 3, layer = (h >> 17) & 3, bitrate = (h >> 12) & 15, rate = (h >> 10) & 3;
        if ((h & 0xffe00000) != 0xffe00000 || version == 1 || layer != 1 || bitrate == 0 || bitrate == 15 || rate == 3)
            return {};

        static constexpr int kbps[2][15] = { { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 },
                                             { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 } };
        static constexpr int rates[3] = { 44100, 48000, 32000 };

        Mp3Header m;
        m.isValid = true;
        m.isMpeg1 = version == 3;
        m.isMono = ((h >> 6) & 3) == 3;
        m.rate = rates[rate] / (version == 3 ? 1 : version == 2 ? 2 : 4);
        m.samples = m.isMpeg1 ? 1152 : 576;
        m.bytes = m.samples / 8 * kbps[m.isMpeg1 ? 1 : 0][bitrate] * 1000 / m.rate + (int) ((h >> 9) & 1);
        return m;
    }

    /** El trozo de lo que se descodifica que es audio de verdad. */
    struct Span { juce::int64 start = 0, length = 0; };

    /** Recorre las tramas de un MP3. El formato pone un silencio delante y otro detras (unos 25 ms), que nadie
        quita: con el, los golpes de un loop entran tarde. LAME y ffmpeg apuntan cuanto anaden; sin ese dato
        solo se puede quitar lo que anade el descodificador. length = 0: no es un MP3 que se sepa recorrer. */
    Span findMp3Audio (const juce::File& file)
    {
        constexpr int decoderDelay = 529;

        const juce::MemoryMappedFile map (file, juce::MemoryMappedFile::readOnly);
        const auto* d = static_cast<const juce::uint8*> (map.getData());
        const auto size = (juce::int64) map.getSize();
        if (d == nullptr || size < 16)
            return {};

        juce::int64 at = 0;
        if (std::memcmp (d, "ID3", 3) == 0)
            at = 10 + ((d[6] & 127) << 21 | (d[7] & 127) << 14 | (d[8] & 127) << 7 | (d[9] & 127));

        const auto giveUp = at + 65536;     // sin una trama buena tan cerca del principio, no es un MP3
        Mp3Header first;
        juce::int64 samples = 0, tagged = 0;
        int delay = 0;

        // Mas alla de la duracion maxima no hace falta seguir: el archivo no se admite
        while (at + 4 <= size && samples <= (juce::int64) (maxSeconds + 1.0) * first.rate)
        {
            if (! first.isValid && at > giveUp)
                return {};

            const auto m = readMp3Header (d + at);
            const bool belongs = m.isValid && (! first.isValid || (m.rate == first.rate && m.isMpeg1 == first.isMpeg1));

            if (! belongs || at + m.bytes > size)
            {
                ++at;
                continue;
            }

            if (! first.isValid)
            {
                // La primera tiene que ir seguida de otra: dos bytes iguales a una cabecera salen en cualquier dato
                if (at + m.bytes + 4 > size || ! readMp3Header (d + at + m.bytes).isValid)
                {
                    ++at;
                    continue;
                }

                first = m;
                const auto* tag = d + at + 4 + (m.isMpeg1 ? (m.isMono ? 17 : 32) : (m.isMono ? 9 : 17));
                const auto* end = d + at + m.bytes;

                if (tag + 8 <= end && (std::memcmp (tag, "Xing", 4) == 0 || std::memcmp (tag, "Info", 4) == 0))
                {
                    // Trama con los datos del archivo: el lector de JUCE se la salta
                    const auto flags = juce::ByteOrder::bigEndianInt (tag + 4);
                    const auto* lame = tag + 8 + (flags & 1 ? 4 : 0) + (flags & 2 ? 4 : 0) + (flags & 4 ? 100 : 0) + (flags & 8 ? 4 : 0);

                    if ((flags & 1) != 0 && lame + 24 <= end
                        && (std::memcmp (lame, "LAME", 4) == 0 || std::memcmp (lame, "Lavf", 4) == 0 || std::memcmp (lame, "Lavc", 4) == 0))
                    {
                        const int padding = (lame[22] & 15) << 8 | lame[23];
                        delay = lame[21] << 4 | lame[22] >> 4;
                        tagged = (juce::int64) juce::ByteOrder::bigEndianInt (tag + 8) * m.samples - delay - padding;
                    }
                    at += m.bytes;
                    continue;
                }
            }

            samples += m.samples;
            at += m.bytes;
        }

        // Cortado, o sin el dato: hasta donde llegan las tramas
        const juce::int64 start = delay + decoderDelay, rest = samples - start;
        return { start, tagged > 0 && tagged <= rest + decoderDelay ? tagged : juce::jmax<juce::int64> (0, rest) };
    }

    struct OpenFile
    {
        std::unique_ptr<juce::AudioFormatReader> reader;    // nullptr si no se puede leer
        Span audio;
        bool isMp3 = false;
    };

    OpenFile open (const juce::File& file)
    {
        OpenFile f;

        // El mismo descodificador en Windows y en Mac. Su duracion no vale: por debajo de 32 kHz dice el doble.
        if (file.hasFileExtension ("mp3"))
            if (const auto audio = findMp3Audio (file); audio.length > 0)
                if (auto stream = file.createInputStream())
                {
                    f.reader.reset (juce::MP3AudioFormat().createReaderFor (stream.release(), true));
                    if (f.reader != nullptr)
                    {
                        f.audio = audio;
                        f.isMp3 = true;
                        return f;
                    }
                }

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        f.reader.reset (formats.createReaderFor (file));
        if (f.reader != nullptr)
            f.audio.length = f.reader->lengthInSamples;
        return f;
    }
}

bool canRead (const juce::File& file)
{
    return file.existsAsFile() && readableExtensions().contains (file.getFileExtension(), true);
}

juce::String check (const juce::File& file, const Region* region)
{
    if (file.isDirectory())
        return "Suelta un archivo de audio, no una carpeta";

    if (! file.existsAsFile())
        return "No encuentro el archivo: " + file.getFileName();

    if (! canRead (file))
        return "Ese tipo de archivo no se puede cargar: usa WAV, AIFF, FLAC, MP3 u OGG";

    const auto [reader, audio, isMp3] = open (file);

    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->numChannels < 1)
        return "No se puede leer el audio de " + file.getFileName();

    // JUCE no lee un WAV o un AIFF que promete mas audio del que lleva dentro
    if (audio.length <= 0)
        return file.getFileName() + juce::String::fromUTF8 (" está incompleto o vacío");

    const double fileSeconds = (double) audio.length / reader->sampleRate;
    const double seconds = region != nullptr ? region->end - region->start : fileSeconds;

    if (region != nullptr && (region->start >= fileSeconds || region->end <= 0.0))
        return juce::String::fromUTF8 ("El clip está vacío: no toca ninguna parte de su audio");

    // De un MP3 mas largo solo se recorre el principio: el resto no se puede situar
    if (region != nullptr && isMp3 && fileSeconds > maxSeconds)
        return file.getFileName() + juce::String::fromUTF8 (" dura más de 10 minutos");

    if (seconds < minSeconds)
        return file.getFileName() + " es demasiado corto";

    if (seconds > maxSeconds)
        return file.getFileName() + juce::String::fromUTF8 (" dura más de 10 minutos");

    return {};
}

double tempoFromName (const juce::String& name, bool& isExplicit)
{
    isExplicit = false;
    const auto lower = name.toLowerCase();

    // "92bpm", "92 bpm", "92_bpm", "bpm92"
    for (int at = lower.indexOf ("bpm"); at >= 0; at = lower.indexOf (at + 3, "bpm"))
    {
        int end = at;
        while (end > 0 && (lower[end - 1] == ' ' || lower[end - 1] == '_' || lower[end - 1] == '-'))
            --end;
        int start = end;
        while (start > 0 && juce::CharacterFunctions::isDigit (lower[start - 1]))
            --start;

        double value = lower.substring (start, end).getDoubleValue();

        if (value <= 0.0)
            value = lower.substring (at + 3).trimCharactersAtStart (" _-").getDoubleValue();

        if (value >= 30.0 && value <= 400.0)
        {
            isExplicit = true;
            return value;
        }
    }

    // "..._115", "... 115": el numero tiene que ser lo ultimo del nombre
    int start = lower.length();
    while (start > 0 && juce::CharacterFunctions::isDigit (lower[start - 1]))
        --start;

    if (start > 0 && start < lower.length() && juce::String (" _-").containsChar (lower[start - 1]))
    {
        const double value = lower.substring (start).getDoubleValue();
        if (value >= slowestBpm && value <= fastestBpm)
            return value;
    }

    return 0.0;
}

double estimateTempo (const juce::AudioBuffer<float>& audio, double sampleRate, double nearBpm)
{
    const Periodicity p (audio, sampleRate);
    return p.isUsable() ? bestTempo (p, nearBpm) : 0.0;
}

Timing findTiming (const juce::AudioBuffer<float>& audio, double sampleRate, double namedBpm, bool namedExplicit,
                   double metadataBpm, const Context& c)
{
    const double seconds = audio.getNumSamples() / sampleRate;
    const auto paddedBars = [&] (double bpm)
    {
        return juce::jmax (1, (int) std::ceil (seconds / barSeconds (bpm, c) - 0.03));
    };

    // Lo que dice el archivo. Un "92 BPM" escrito se cree; el resto tiene que encajar con la duracion.
    if (namedBpm > 0.0 && namedExplicit)
        return { namedBpm, paddedBars (namedBpm), "del nombre" };

    if (metadataBpm > 0.0)
        if (const int bars = wholeBars (seconds, metadataBpm, c, 0.03, 0.25))
            return { metadataBpm, bars, "del archivo" };

    if (namedBpm > 0.0)
        if (const int bars = wholeBars (seconds, namedBpm, c, 0.03, 0.25))
            return { namedBpm, bars, "del nombre" };

    const double host = juce::jlimit (20.0, 400.0, c.hostBpm);

    // Un clip del propio proyecto. Con un numero impar de compases puede ser casualidad (4 a 96 BPM
    // duran lo mismo que 5 a 120): lo decide el audio, abajo.
    if (const int bars = wholeBars (seconds, host, c, 0.01, 0.0); bars == 1 || (bars > 0 && bars % 2 == 0))
        return { host, bars, "del proyecto" };

    // Menos de un compas hasta en el tempo mas rapido: un golpe suelto, sin tempo que encontrar
    if (seconds < barSeconds (fastestBpm, c))
        return { host, paddedBars (host), "del proyecto" };

    const Periodicity p (audio, sampleRate);

    if (! p.isUsable())
        return { host, paddedBars (host), "del proyecto" };

    double free = 0.0;
    const double estimated = bestTempo (p, host, &free);

    // Un loop: su duracion es un numero entero de compases, y el tempo sale exacto de esa cuenta.
    double bestBpm = 0.0, top = 0.0;
    int bestBars = 0;

    for (int bars = 1; bars <= 512; ++bars)
    {
        const double bpm = 60.0 * c.numerator * 4.0 / c.denominator * bars / seconds;
        if (bpm < slowestBpm || bpm > fastestBpm)
            continue;

        double s = p.score (bpm, host);
        if ((bars & (bars - 1)) == 0)
            s *= 1.15;                      // 1, 2, 4, 8...: lo normal en un loop
        else if (std::abs (bpm / host - 1.0) < 0.002)
            s *= 1.15;                      // cuadra con el proyecto
        else if (bars % 2 != 0)
            s *= 0.85;

        if (s > top)
        {
            top = s;
            bestBpm = bpm;
            bestBars = bars;
        }
    }

    if (bestBars > 0 && top >= 0.75 * free)
        return { bestBpm, bestBars, std::abs (bestBpm / host - 1.0) < 0.002 ? "del proyecto" : "estimado" };

    return { estimated, paddedBars (estimated), "estimado" };
}

juce::String load (const juce::File& file, const Context& c, Recording& out, juce::String& tempoSource, const Region* region)
{
    const auto [reader, span, isMp3] = open (file);

    if (reader == nullptr)
        return "No se puede leer el audio de " + file.getFileName();

    const int numChannels = juce::jlimit (1, 2, (int) reader->numChannels);
    double rate = reader->sampleRate;

    // Del archivo se lee [from, from + wanted); con un clip de Live puede sobrar por los dos lados
    const auto from = region != nullptr ? (juce::int64) std::llround (region->start * rate) : 0;
    const int length = (int) (region != nullptr ? std::llround (region->end * rate) - from : span.length);
    // Un MP3 se lee siempre desde el principio: saltar a la mitad no cae en la muestra exacta
    const auto firstRead = isMp3 ? (juce::int64) 0 : juce::jlimit<juce::int64> (0, span.length, from);
    const int start = isMp3 ? (int) span.start : 0;
    const int wanted = (int) (juce::jlimit<juce::int64> (firstRead, span.length, from + length) - firstRead);

    auto audio = std::make_shared<juce::AudioBuffer<float>> (numChannels, start + wanted);

    // Un MP3 cortado o con tramas rotas se lee hasta donde se puede: el resto queda en silencio
    if (! reader->read (audio.get(), 0, start + wanted, firstRead, true, numChannels > 1) && ! isMp3)
        return juce::String::fromUTF8 ("El archivo está dañado: ") + file.getFileName();

    if (start > 0)
    {
        for (int ch = 0; ch < numChannels; ++ch)
            std::memmove (audio->getWritePointer (ch), audio->getReadPointer (ch, start), (size_t) wanted * sizeof (float));
        audio->setSize (numChannels, wanted, true);
    }

    if (region != nullptr)
    {
        auto clip = std::make_shared<juce::AudioBuffer<float>> (numChannels, length);
        clip->clear();
        const int skip = (int) juce::jmax<juce::int64> (0, from - firstRead), silence = (int) juce::jmax<juce::int64> (0, -from);
        if (const int n = juce::jmin (wanted - skip, length - silence); n > 0)
            for (int ch = 0; ch < numChannels; ++ch)
                clip->copyFrom (ch, silence, *audio, ch, skip, n);
        audio = std::move (clip);
    }

    // Un valor no valido llegaria tal cual a la salida del plugin
    for (int ch = 0; ch < numChannels; ++ch)
    {
        float* x = audio->getWritePointer (ch);
        for (int i = 0; i < length; ++i)
            if (! std::isfinite (x[i]))
                x[i] = 0.0f;
    }

    if (audio->getMagnitude (0, length) <= 0.0f)
        return file.getFileName() + juce::String::fromUTF8 (" está en silencio");

    // A la frecuencia del proyecto, como una grabacion: el reproductor no tiene que convertir nada
    if (c.hostSampleRate > 0.0 && std::abs (rate - c.hostSampleRate) > 0.5)
    {
        std::vector<std::vector<float>> converted;
        for (int ch = 0; ch < numChannels; ++ch)
            converted.push_back (StemSeparator::resampled (audio->getReadPointer (ch), length, rate, c.hostSampleRate));

        const int newLength = (int) converted.front().size();
        audio = std::make_shared<juce::AudioBuffer<float>> (numChannels, newLength);
        for (int ch = 0; ch < numChannels; ++ch)
            audio->copyFrom (ch, 0, converted[(size_t) ch].data(), newLength);
        rate = c.hostSampleRate;
    }

    bool isExplicit = false;
    const double named = tempoFromName (file.getFileNameWithoutExtension(), isExplicit);
    const double metadata = reader->metadataValues[juce::WavAudioFormat::acidTempo].getDoubleValue();
    auto timing = region != nullptr && region->bpm > 0.0 ? findTiming (*audio, rate, region->bpm, true, 0.0, c)
                                                         : findTiming (*audio, rate, named, isExplicit, metadata, c);
    if (region != nullptr && region->bpm > 0.0)
        timing.source = "del clip de Live";

    // Compases exactos: lo que falta es silencio y lo que sobra es una cola de menos de un cuarto de compas
    const double seconds = timing.bars * barSeconds (timing.bpm, c);
    audio->setSize (numChannels, (int) std::llround (seconds * rate), true, true);

    out = {};
    out.audio = std::move (audio);
    out.sampleRate = rate;
    out.bpm = timing.bpm;
    out.numerator = c.numerator;
    out.denominator = c.denominator;
    out.bars = timing.bars;
    out.startPpq = 0.0;
    tempoSource = timing.source;
    return {};
}

} // namespace AudioFileLoader
} // namespace bs
