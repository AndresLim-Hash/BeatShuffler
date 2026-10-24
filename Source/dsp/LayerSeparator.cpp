#include "dsp/LayerSeparator.h"
#include <juce_dsp/juce_dsp.h>

namespace bs
{

LayerSeparator::LayerSeparator (const juce::AudioBuffer<float>& a, double sr)
    : audio (a), sampleRate (sr)
{
    fftOrder = sampleRate > 60000.0 ? 11 : 10;
    n = 1 << fftOrder;
    hop = n / 4;
    bins = n / 2 + 1;
    templateFrames = juce::jmax (4, (int) std::ceil (0.35 * sampleRate / hop));

    window.resize ((size_t) n);
    for (int i = 0; i < n; ++i)
        window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / n));
}

/** Magnitud (mono) en tramas centradas: la trama t esta centrada en start + t * hop. */
std::vector<float> LayerSeparator::magnitudes (const juce::AudioBuffer<float>& src, juce::int64 start, int frames) const
{
    std::vector<float> mag ((size_t) frames * (size_t) bins, 0.0f);
    juce::dsp::FFT fft (fftOrder);
    std::vector<float> buf ((size_t) n * 2);
    const int channels = src.getNumChannels();
    const auto total = (juce::int64) src.getNumSamples();

    for (int t = 0; t < frames; ++t)
    {
        std::fill (buf.begin(), buf.end(), 0.0f);
        const juce::int64 offset = start - n / 2 + (juce::int64) t * hop;
        for (int i = 0; i < n; ++i)
        {
            const auto idx = offset + i;
            if (idx < 0 || idx >= total)
                continue;
            float s = 0.0f;
            for (int ch = 0; ch < channels; ++ch)
                s += src.getSample (ch, (int) idx);
            buf[(size_t) i] = s / (float) channels * window[(size_t) i];
        }

        fft.performFrequencyOnlyForwardTransform (buf.data(), true);
        std::copy (buf.begin(), buf.begin() + bins, mag.begin() + (std::ptrdiff_t) ((size_t) t * bins));
    }

    return mag;
}

void LayerSeparator::addTemplate (DrumClass cls, juce::int64 start, juce::int64 length)
{
    auto& t = templates[(int) cls];
    if (t.count >= 8 || length < hop)
        return;

    // Solo las tramas que caben antes del golpe siguiente; el resto se extrapola con caida.
    const int valid = juce::jlimit (1, templateFrames, (int) ((length - n / 2) / hop) + 1);
    auto mag = magnitudes (audio, start, valid);

    double energy = 0.0;
    for (auto v : mag) energy += (double) v * v;
    if (energy <= 1.0e-12)
        return;
    const float norm = (float) (1.0 / std::sqrt (energy / valid));

    if (t.frames == 0)
    {
        t.frames = templateFrames;
        t.mag.assign ((size_t) templateFrames * (size_t) bins, 0.0f);
    }

    for (int f = 0; f < templateFrames; ++f)
    {
        const int srcFrame = juce::jmin (f, valid - 1);
        const float decay = f < valid ? 1.0f : std::pow (0.8f, (float) (f - valid + 1));
        for (int k = 0; k < bins; ++k)
            t.mag[(size_t) f * bins + (size_t) k] += mag[(size_t) srcFrame * bins + (size_t) k] * norm * decay;
    }

    ++t.count;
}

bool LayerSeparator::hasTemplate (DrumClass cls) const
{
    const auto it = templates.find ((int) cls);
    return it != templates.end() && it->second.count > 0;
}

std::vector<LayerSeparator::Layer> LayerSeparator::separate (juce::int64 start, juce::int64 length, const std::vector<DrumClass>& classes,
                                                             const juce::AudioBuffer<float>* source) const
{
    const auto& src = source != nullptr ? *source : audio;
    std::vector<Layer> layers;
    const int K = (int) classes.size();
    if (K < 2 || length <= 0)
        return layers;

    for (auto c : classes)
        if (! hasTemplate (c))
            return layers;

    const int frames = (int) ((length + n / 2) / hop) + 2;
    const auto V = magnitudes (src, start, frames);

    // Plantilla de cada capa trama a trama (mas alla de su duracion, con caida)
    std::vector<std::vector<float>> W ((size_t) K);
    for (int k = 0; k < K; ++k)
    {
        const auto& t = templates.at ((int) classes[(size_t) k]);
        auto& w = W[(size_t) k];
        w.resize ((size_t) frames * (size_t) bins);
        for (int f = 0; f < frames; ++f)
        {
            const int tf = juce::jmin (f, t.frames - 1);
            const float decay = f < t.frames ? 1.0f : std::pow (0.8f, (float) (f - t.frames + 1));
            for (int b = 0; b < bins; ++b)
                w[(size_t) f * bins + (size_t) b] = t.mag[(size_t) tf * bins + (size_t) b] / (float) t.count * decay + 1.0e-9f;
        }
    }

    // Volumen de cada capa en cada trama (NMF con plantillas fijas, regla multiplicativa)
    std::vector<float> gain ((size_t) K * (size_t) frames, 1.0f);
    for (int f = 0; f < frames; ++f)
    {
        const float* v = V.data() + (size_t) f * bins;
        double vSum = 0.0;
        for (int b = 0; b < bins; ++b) vSum += v[b];

        for (int k = 0; k < K; ++k)
        {
            double wSum = 0.0;
            const float* w = W[(size_t) k].data() + (size_t) f * bins;
            for (int b = 0; b < bins; ++b) wSum += w[b];
            gain[(size_t) k * frames + (size_t) f] = (float) (vSum / juce::jmax (1.0e-12, wSum * K));
        }

        std::vector<float> model ((size_t) bins);
        for (int it = 0; it < 40; ++it)
        {
            std::fill (model.begin(), model.end(), 1.0e-12f);
            for (int k = 0; k < K; ++k)
            {
                const float g = gain[(size_t) k * frames + (size_t) f];
                const float* w = W[(size_t) k].data() + (size_t) f * bins;
                for (int b = 0; b < bins; ++b) model[(size_t) b] += g * w[b];
            }

            for (int k = 0; k < K; ++k)
            {
                const float* w = W[(size_t) k].data() + (size_t) f * bins;
                double num = 0.0, den = 1.0e-12;
                for (int b = 0; b < bins; ++b)
                {
                    num += (double) w[b] * v[b];
                    den += (double) w[b] * model[(size_t) b];
                }
                gain[(size_t) k * frames + (size_t) f] *= (float) (num / den);
            }
        }
    }

    // Mascaras de Wiener y reconstruccion de cada capa (las capas suman el original)
    const int channels = src.getNumChannels();
    const auto total = (juce::int64) src.getNumSamples();
    for (int k = 0; k < K; ++k)
        layers.push_back ({ classes[(size_t) k], juce::AudioBuffer<float> (channels, (int) length) });

    juce::dsp::FFT fft (fftOrder);
    std::vector<float> spec ((size_t) n * 2), buf ((size_t) n * 2);
    std::vector<float> norm ((size_t) length, 0.0f);
    for (int f = 0; f < frames; ++f)
    {
        const juce::int64 offset = - n / 2 + (juce::int64) f * hop;
        for (int i = 0; i < n; ++i)
        {
            const auto idx = offset + i;
            if (idx >= 0 && idx < length)
                norm[(size_t) idx] += window[(size_t) i] * window[(size_t) i];
        }
    }

    std::vector<float> mask ((size_t) K * bins);
    for (auto& l : layers)
        l.audio.clear();

    for (int ch = 0; ch < channels; ++ch)
    {
        for (int f = 0; f < frames; ++f)
        {
            const juce::int64 offset = start - n / 2 + (juce::int64) f * hop;
            std::fill (spec.begin(), spec.end(), 0.0f);
            for (int i = 0; i < n; ++i)
            {
                const auto idx = offset + i;
                if (idx >= 0 && idx < total)
                    spec[(size_t) i] = src.getSample (ch, (int) idx) * window[(size_t) i];
            }
            fft.performRealOnlyForwardTransform (spec.data(), true);

            for (int b = 0; b < bins; ++b)
            {
                double sum = 0.0;
                for (int k = 0; k < K; ++k)
                {
                    const double s = (double) gain[(size_t) k * frames + (size_t) f] * W[(size_t) k][(size_t) f * bins + (size_t) b];
                    mask[(size_t) k * bins + (size_t) b] = (float) (s * s);
                    sum += s * s;
                }
                for (int k = 0; k < K; ++k)
                    mask[(size_t) k * bins + (size_t) b] = sum > 1.0e-20 ? (float) (mask[(size_t) k * bins + (size_t) b] / sum) : 1.0f / (float) K;
            }

            for (int k = 0; k < K; ++k)
            {
                std::fill (buf.begin(), buf.end(), 0.0f);
                for (int b = 0; b < bins; ++b)
                {
                    const float m = mask[(size_t) k * bins + (size_t) b];
                    buf[(size_t) (2 * b)] = spec[(size_t) (2 * b)] * m;
                    buf[(size_t) (2 * b + 1)] = spec[(size_t) (2 * b + 1)] * m;
                }
                for (int b = 1; b < n / 2; ++b)
                {
                    buf[(size_t) (2 * (n - b))] = buf[(size_t) (2 * b)];
                    buf[(size_t) (2 * (n - b) + 1)] = -buf[(size_t) (2 * b + 1)];
                }
                fft.performRealOnlyInverseTransform (buf.data());

                auto* dst = layers[(size_t) k].audio.getWritePointer (ch);
                for (int i = 0; i < n; ++i)
                {
                    const auto idx = offset - start + i;
                    if (idx >= 0 && idx < length)
                        dst[idx] += buf[(size_t) i] * window[(size_t) i];
                }
            }
        }

        for (auto& l : layers)
        {
            auto* dst = l.audio.getWritePointer (ch);
            for (juce::int64 i = 0; i < length; ++i)
                dst[i] = norm[(size_t) i] > 1.0e-6f ? dst[i] / norm[(size_t) i] : 0.0f;
        }
    }

    return layers;
}

} // namespace bs
