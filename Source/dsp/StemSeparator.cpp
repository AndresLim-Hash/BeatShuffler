#include "dsp/StemSeparator.h"
#include "dsp/NetCore.h"
#include "dsp/DemucsNet.h"

namespace bs
{

namespace
{
    constexpr double modelRate = 44100.0;
    constexpr int shortestInput = 4096;   // muestras a 44,1 kHz: menos no da ni para un golpe

    using namespace netcore;

    /** Cambio de frecuencia de muestreo con una sinc enventanada (Kaiser): simetrica, asi que no
        retrasa nada, y con el corte por debajo de la mitad de la frecuencia mas baja de las dos, para
        que al bajar lo que no cabe se quite en vez de plegarse sobre los agudos. */
    std::vector<float> resample (const float* in, int numIn, double ratio)   // ratio = entrada / salida
    {
        const int numOut = (int) std::ceil ((double) numIn / ratio);
        std::vector<float> out ((size_t) juce::jmax (0, numOut), 0.0f);
        if (numOut <= 0)
            return out;

        constexpr int zeros = 64, steps = 512;   // ceros de la sinc a cada lado, y puntos de la tabla entre dos ceros
        constexpr double beta = 9.0;             // Kaiser: unos 90 dB de rechazo
        const double cutoff = 0.97 * juce::jmin (1.0, 1.0 / ratio);   // respecto a la mitad de la frecuencia de entrada

        auto bessel = [] (double x)
        {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 40; ++k)
            {
                term *= (x / (2.0 * k)) * (x / (2.0 * k));
                sum += term;
            }
            return sum;
        };

        std::vector<float> table ((size_t) zeros * steps + 2, 0.0f);
        for (int i = 0; i <= zeros * steps; ++i)
        {
            const double x = (double) i / steps;
            const double sinc = i == 0 ? 1.0 : std::sin (juce::MathConstants<double>::pi * x) / (juce::MathConstants<double>::pi * x);
            const double w = x / zeros;
            table[(size_t) i] = (float) (cutoff * sinc * bessel (beta * std::sqrt (juce::jmax (0.0, 1.0 - w * w))) / bessel (beta));
        }

        const double reach = zeros / cutoff;
        constexpr int block = 8192;
        parallelFor ((numOut + block - 1) / block, [&] (int task)
        {
            const int end = juce::jmin (numOut, (task + 1) * block);
            for (int n = task * block; n < end; ++n)
            {
                const double t = n * ratio;
                const int k0 = juce::jmax (0, (int) std::ceil (t - reach));
                const int k1 = juce::jmin (numIn - 1, (int) std::floor (t + reach));
                float sum = 0.0f;
                for (int k = k0; k <= k1; ++k)
                {
                    const double pos = std::abs (t - k) * cutoff * steps;
                    const int i = (int) pos;
                    const float frac = (float) (pos - i);
                    sum += in[k] * (table[(size_t) i] + frac * (table[(size_t) i + 1] - table[(size_t) i]));
                }
                out[(size_t) n] = sum;
            }
        });
        return out;
    }

    /** Lo que se pierde al pasar por los 44,1 kHz de las redes (lo que hay por encima de sus 22 kHz)
        se reparte entre las pistas, como el residuo de la red: suman la grabacion a cualquier frecuencia. */
    void spreadResidual (const juce::AudioBuffer<float>& input, StemSeparator::Stems& stems)
    {
        for (int ch = 0; ch < input.getNumChannels(); ++ch)
        {
            const float* x = input.getReadPointer (ch);
            std::array<float*, StemSeparator::NumStems> dst;
            for (size_t s = 0; s < dst.size(); ++s)
                dst[s] = stems[s]->getWritePointer (ch);

            for (int i = 0; i < input.getNumSamples(); ++i)
            {
                if (! std::isfinite (x[i]))
                    continue;
                float sum = 0.0f;
                for (auto* d : dst)
                    sum += d[i];
                const float share = (x[i] - sum) / (float) dst.size();
                for (auto* d : dst)
                    d[i] += share;
            }
        }
    }
}

std::vector<float> StemSeparator::resampled (const float* in, int numIn, double fromRate, double toRate)
{
    return resample (in, numIn, fromRate / toRate);
}

const char* StemSeparator::getStemName (Stem s)
{
    switch (s)
    {
        case Kick:    return "Kick";
        case Snare:   return "Caja";
        case Toms:    return "Toms";
        case HiHat:   return "Hi-hat";
        case Cymbals: return "Platos";
        case NumStems: break;
    }
    return "";
}

namespace
{
    /** HQ con nuestra red HTDemucs (x ya en estereo a 44,1 kHz). */
    bool separateDemucs (const juce::File& modelFile, const juce::AudioBuffer<float>& input, const std::array<std::vector<float>, 2>& x,
                         double ratio, bool needResample, StemSeparator::Stems& out,
                         const std::function<bool (float)>& progress, juce::String* error)
    {
        const int numChannels = input.getNumChannels(), length = input.getNumSamples();
        DemucsNet net;
        juce::String err;
        if (! net.load (modelFile, err))
        {
            if (error != nullptr) *error = err;
            return false;
        }

        DemucsNet::Output y;
        if (! net.separate (x, y, progress))
            return false;

        // Orden de la red: kick, caja, hi-hat, toms, platos
        const int stemOfSource[DemucsNet::numSources] = { StemSeparator::Kick, StemSeparator::Snare, StemSeparator::HiHat,
                                                          StemSeparator::Toms, StemSeparator::Cymbals };
        for (int src = 0; src < DemucsNet::numSources; ++src)
        {
            auto buf = std::make_shared<juce::AudioBuffer<float>> (numChannels, length);
            for (int outCh = 0; outCh < numChannels; ++outCh)
            {
                // Mono: media de los dos canales que da la red (la entrada era el mismo canal dos veces)
                std::vector<float> ch;
                if (numChannels == 1)
                {
                    ch.resize (y[(size_t) src][0].size());
                    for (size_t i = 0; i < ch.size(); ++i)
                        ch[i] = 0.5f * (y[(size_t) src][0][i] + y[(size_t) src][1][i]);
                }
                else
                {
                    ch = y[(size_t) src][(size_t) juce::jmin (outCh, 1)];
                }
                if (needResample)
                    ch = resample (ch.data(), (int) ch.size(), 1.0 / ratio);
                auto* dst = buf->getWritePointer (outCh);
                for (int i = 0; i < length; ++i)
                    dst[i] = i < (int) ch.size() ? ch[(size_t) i] : 0.0f;
            }
            out[(size_t) stemOfSource[src]] = std::move (buf);
        }
        if (needResample)
            spreadResidual (input, out);
        return true;
    }
}

juce::File StemSeparator::findModelFile()
{
    return DemucsNet::findModelFile();
}

bool StemSeparator::separate (const juce::AudioBuffer<float>& input, double sampleRate, Stems& out,
                              const std::function<bool (float)>& progress, juce::String* error)
{
    const auto modelFile = findModelFile();
    if (! modelFile.existsAsFile())
    {
        if (error != nullptr) *error = "no se encuentra el modelo de separacion (htdemucs_drums.bsnn)";
        return false;
    }

    const int numChannels = input.getNumChannels();
    const int length = input.getNumSamples();
    if (numChannels <= 0 || length < shortestInput)
    {
        if (error != nullptr) *error = "audio demasiado corto";
        return false;
    }

    // Estereo a 44,1 kHz
    const double ratio = sampleRate / modelRate;
    const bool needResample = std::abs (ratio - 1.0) > 1.0e-6;
    std::array<std::vector<float>, 2> x;
    for (int ch = 0; ch < 2; ++ch)
    {
        const float* src = input.getReadPointer (juce::jmin (ch, numChannels - 1));
        // Un solo NaN o infinito del DAW se extenderia a todo el segmento por la normalizacion de la red.
        std::vector<float> clean (src, src + length);
        for (auto& v : clean)
            if (! std::isfinite (v))
                v = 0.0f;
        x[(size_t) ch] = needResample ? resample (clean.data(), length, ratio) : std::move (clean);
    }

    if ((int) x[0].size() < shortestInput)
        return false;

    return separateDemucs (modelFile, input, x, ratio, needResample, out, progress, error);
}

} // namespace bs
