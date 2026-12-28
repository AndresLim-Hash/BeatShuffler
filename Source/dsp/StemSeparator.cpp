#include "dsp/StemSeparator.h"
#include "dsp/NetCore.h"
#include "dsp/DemucsNet.h"
#include "dsp/NetOps.h"
#include "dsp/RoformerNet.h"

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
            std::vector<float*> dst;
            for (const auto& s : stems)
                if (s != nullptr)
                    dst.push_back (s->getWritePointer (ch));

            constexpr int piece = 65536;
            const int length = input.getNumSamples();
            parallelFor ((length + piece - 1) / piece, [&] (int task)
            {
                for (int i = task * piece; i < juce::jmin (length, (task + 1) * piece); ++i)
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
            });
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
        case Percussion: return "Percusi\xc3\xb3n";
        case NumStems: break;
    }
    return "";
}

void StemSeparator::combine (const std::array<std::vector<float>, 2>& mix, const std::array<std::array<std::vector<float>, 2>, 5>& small,
                             std::array<std::array<std::vector<float>, 2>, 6>& big)
{
    constexpr int hop = 512, width = Spectra::bins * 2, hat = 2, percussion = 5;
    constexpr int others[] = { 0, 1, 3, 4, 5 };
    const int length = (int) mix[0].size();

    // Lo que le falta a la red grande para sumar la mezcla, a partes iguales
    constexpr int piece = 65536;
    parallelFor (2 * ((length + piece - 1) / piece), [&] (int task)
    {
        const auto ch = (size_t) (task % 2);
        const int from = task / 2 * piece;
        for (size_t i = (size_t) from; i < (size_t) juce::jmin (length, from + piece); ++i)
        {
            float sum = 0.0f;
            for (const auto& s : big) sum += s[ch][i];
            const float share = (mix[ch][i] - sum) / (float) big.size();
            for (auto& s : big) s[ch][i] += share;
        }
    });

    // Solo cambia la diferencia de hi-hat (el nuevo menos el de la grande): se suma al hi-hat y se
    // resta de las demas. La decision es la misma en los dos canales, para no mover la imagen estereo.
    const auto env = Spectra::envelope (length, hop);
    constexpr int blockFrames = 32, margin = Spectra::size / 2;
    const int frames = Spectra::frames (length, hop), blocks = (frames + blockFrames - 1) / blockFrames;
    using Change = std::array<std::array<std::vector<float>, 2>, 6>;
    std::vector<Change> changes ((size_t) blocks);
    const auto startOf = [] (int block) { return block * blockFrames * hop - margin; };
    constexpr int blockLength = (blockFrames - 1) * hop + Spectra::size;

    parallelFor (blocks, [&] (int block)
    {
        juce::dsp::FFT fft (11);
        std::vector<float> work ((size_t) Spectra::size * 2), delta ((size_t) width * 2), part ((size_t) width);
        std::array<std::vector<float>, 2> smallHat;
        std::array<std::array<std::vector<float>, 2>, 6> bigSpec;
        for (auto& v : smallHat) v.resize ((size_t) width);
        for (auto& s : bigSpec) for (auto& v : s) v.resize ((size_t) width);
        auto& change = changes[(size_t) block];
        for (auto& s : change) for (auto& v : s) v.assign ((size_t) blockLength, 0.0f);

        for (int f = block * blockFrames; f < juce::jmin (frames, (block + 1) * blockFrames); ++f)
        {
            for (size_t ch = 0; ch < 2; ++ch)
            {
                Spectra::forward (fft, small[hat][ch].data(), length, hop, f, smallHat[ch].data(), work.data());
                for (size_t s = 0; s < 6; ++s)
                    Spectra::forward (fft, big[s][ch].data(), length, hop, f, bigSpec[s][ch].data(), work.data());
            }
            const auto energy = [] (const std::array<std::vector<float>, 2>& v, size_t k)
            {
                return v[0][k] * v[0][k] + v[0][k + 1] * v[0][k + 1] + v[1][k] * v[1][k] + v[1][k + 1] * v[1][k + 1];
            };

            std::array<std::vector<float>, 6> weight;
            for (auto& w : weight) w.assign ((size_t) Spectra::bins, 0.0f);
            for (size_t k = 0; k < (size_t) width; k += 2)
            {
                const float mine = energy (smallHat, k);
                const bool take = mine > energy (bigSpec[hat], k) && energy (bigSpec[percussion], k) < mine;
                for (size_t ch = 0; ch < 2; ++ch)
                    for (size_t j = 0; j < 2; ++j)
                        delta[ch * (size_t) width + k + j] = take ? smallHat[ch][k + j] - bigSpec[hat][ch][k + j] : 0.0f;
                if (! take)
                    continue;
                float total = 0.0f;
                for (const int s : others)
                    total += weight[(size_t) s][k / 2] = energy (bigSpec[(size_t) s], k) + 1.0e-10f;
                for (const int s : others)
                    weight[(size_t) s][k / 2] /= -total;
                weight[hat][k / 2] = 1.0f;
            }
            for (size_t s = 0; s < 6; ++s)
                for (size_t ch = 0; ch < 2; ++ch)
                {
                    for (size_t k = 0; k < (size_t) width; ++k)
                        part[k] = delta[ch * (size_t) width + k] * weight[s][k / 2];
                    Spectra::inverse (fft, part.data(), hop, f, change[s][ch].data(), startOf (block), blockLength, work.data());
                }
        }
    });

    parallelFor (12, [&] (int task)
    {
        const auto s = (size_t) (task / 2), ch = (size_t) (task % 2);
        for (int block = 0; block < blocks; ++block)
        {
            Cancellation::check();
            for (int i = juce::jmax (0, -startOf (block)); i < blockLength && startOf (block) + i < length; ++i)
            {
                const auto at = (size_t) (startOf (block) + i);
                big[s][ch][at] += changes[(size_t) block][s][ch][(size_t) i] / env[at];
            }
        }
    });
}

namespace
{
    /** Pasa una pista de las redes (estereo a 44,1 kHz) a los canales y la frecuencia de la grabacion. */
    std::shared_ptr<juce::AudioBuffer<float>> toRecording (const std::array<std::vector<float>, 2>& y, const juce::AudioBuffer<float>& input, double ratio, bool needResample)
    {
        const int numChannels = input.getNumChannels(), length = input.getNumSamples();
        auto buf = std::make_shared<juce::AudioBuffer<float>> (numChannels, length);
        for (int outCh = 0; outCh < numChannels; ++outCh)
        {
            Cancellation::check();
            // Mono: media de los dos canales que da la red (la entrada era el mismo canal dos veces)
            std::vector<float> ch;
            if (numChannels == 1)
            {
                ch.resize (y[0].size());
                for (size_t i = 0; i < ch.size(); ++i)
                    ch[i] = 0.5f * (y[0][i] + y[1][i]);
            }
            else
            {
                ch = y[(size_t) juce::jmin (outCh, 1)];
            }
            if (needResample)
                ch = resample (ch.data(), (int) ch.size(), 1.0 / ratio);
            auto* dst = buf->getWritePointer (outCh);
            for (int i = 0; i < length; ++i)
                dst[i] = i < (int) ch.size() ? ch[(size_t) i] : 0.0f;
        }
        return buf;
    }

    /** Las dos redes sobre x (estereo a 44,1 kHz). */
    bool separateWithNets (const juce::File& modelFile, const juce::AudioBuffer<float>& input, const std::array<std::vector<float>, 2>& x,
                           double ratio, bool needResample, StemSeparator::Stems& out,
                           const std::function<bool (float)>& progress, juce::String* error)
    {
        juce::String err;
        const auto bigFile = RoformerNet::findModelFile();
        auto big = std::make_unique<RoformerNet>();
        const bool haveBig = bigFile.existsAsFile() && big->load (bigFile, err);
        if (! haveBig && error != nullptr)
            *error = "falta la red grande de HQ" + (err.isEmpty() ? juce::String() : " (" + err + ")") + ": menos calidad";
        const float smallShare = haveBig ? 0.25f : 1.0f;    // lo que tarda la pequena del total

        DemucsNet::Output y;
        {
            DemucsNet net;
            if (! net.load (modelFile, err))
            {
                if (error != nullptr) *error = err;
                return false;
            }
            if (! net.separate (x, y, [&] (float p) { return ! progress || progress (smallShare * p); }))
                return false;
        }

        // Orden de las redes: kick, caja, hi-hat, toms, platos (y percusion, la grande)
        const int stemOfSource[] = { StemSeparator::Kick, StemSeparator::Snare, StemSeparator::HiHat,
                                     StemSeparator::Toms, StemSeparator::Cymbals, StemSeparator::Percussion };
        out = {};
        if (haveBig)
        {
            RoformerNet::Output z;
            if (! big->separate (x, z, [&] (float p) { return ! progress || progress (smallShare + (1.0f - smallShare) * p); }))
                return false;
            Cancellation::check();
            big.reset();    // sus pesos son unos 450 MB: fuera antes de pedir la memoria de combinar
            Cancellation::check();
            StemSeparator::combine (x, y, z);
            for (size_t s = 0; s < z.size(); ++s)
            {
                Cancellation::check();
                out[(size_t) stemOfSource[s]] = toRecording (z[s], input, ratio, needResample);
                z[s] = {};
            }
        }
        else
        {
            for (size_t s = 0; s < y.size(); ++s)
                out[(size_t) stemOfSource[s]] = toRecording (y[s], input, ratio, needResample);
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

    return separateWithNets (modelFile, input, x, ratio, needResample, out, progress, error);
}

} // namespace bs
