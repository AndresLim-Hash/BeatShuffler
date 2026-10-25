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

    t.level += std::sqrt (energy / valid);
    ++t.count;
}

int LayerSeparator::templateCount (DrumClass cls) const
{
    const auto it = templates.find ((int) cls);
    return it != templates.end() ? it->second.count : 0;
}

LayerSeparator::HighPresence LayerSeparator::highPresence (juce::int64 start, DrumClass cls) const
{
    // Tramas 2 y 3 (de ~5 a ~26 ms): el clic del kick ya ha pasado.
    return bandPresence (start, cls, 5000.0, 16000.0, 2, 3);
}

LayerSeparator::HighPresence LayerSeparator::bandPresence (juce::int64 start, DrumClass cls, double loHz, double hiHz,
                                                           int firstFrame, int lastFrame) const
{
    HighPresence result;
    if (! hasTemplate (cls))
        return result;

    const auto& t = templates.at ((int) cls);
    const int b0 = juce::jmax (1, (int) std::ceil (loHz * n / sampleRate)), b1 = juce::jmin (bins - 1, (int) (hiHz * n / sampleRate));
    if (b1 <= b0)
        return result;

    const auto V = magnitudes (audio, start, lastFrame + 1);
    double gain = 0.0, dot = 0.0, vv = 0.0, ww = 0.0;
    for (int f = firstFrame; f <= lastFrame; ++f)
    {
        const int tf = juce::jmin (f, t.frames - 1);
        double num = 0.0, den = 1.0e-12;
        for (int b = b0; b <= b1; ++b)
        {
            const double w = t.mag[(size_t) tf * bins + (size_t) b] / t.count;
            const double v = V[(size_t) f * bins + (size_t) b];
            num += w * v;
            den += w * w;
            dot += w * v;
            vv += v * v;
            ww += w * w;
        }
        gain += num / den;   // proyeccion de los agudos del golpe sobre la plantilla
    }

    const double typical = t.level / juce::jmax (1, t.count);
    result.level = (float) (gain / (lastFrame - firstFrame + 1) / juce::jmax (1.0e-12, typical));
    result.match = (float) (dot / juce::jmax (1.0e-12, std::sqrt (vv * ww)));
    return result;
}

std::vector<float> LayerSeparator::presence (juce::int64 start, juce::int64 length, const std::vector<DrumClass>& classes) const
{
    const int K = (int) classes.size();
    std::vector<float> result ((size_t) K, 0.0f);
    if (K == 0 || length <= 0)
        return result;
    for (auto c : classes)
        if (! hasTemplate (c))
            return result;

    // Tramas 1 a 3: centradas a 1, 2 y 3 saltos del inicio (no miran antes del golpe).
    constexpr int firstFrame = 1, lastFrame = 3;
    const auto V = magnitudes (audio, start, lastFrame + 1);
    std::vector<double> sum ((size_t) K, 0.0);

    for (int f = firstFrame; f <= lastFrame; ++f)
    {
        const float* v = V.data() + (size_t) f * bins;
        std::vector<std::vector<float>> W ((size_t) K, std::vector<float> ((size_t) bins));
        for (int k = 0; k < K; ++k)
        {
            const auto& t = templates.at ((int) classes[(size_t) k]);
            const int tf = juce::jmin (f, t.frames - 1);
            for (int b = 0; b < bins; ++b)
                W[(size_t) k][(size_t) b] = t.mag[(size_t) tf * bins + (size_t) b] / (float) t.count + 1.0e-9f;
        }

        double vSum = 0.0;
        for (int b = 0; b < bins; ++b) vSum += v[b];
        std::vector<double> g ((size_t) K);
        for (int k = 0; k < K; ++k)
        {
            double wSum = 0.0;
            for (int b = 0; b < bins; ++b) wSum += W[(size_t) k][(size_t) b];
            g[(size_t) k] = vSum / juce::jmax (1.0e-12, wSum * K);
        }

        // Divergencia KL: pesa el error relativo de cada banda, asi los agudos de un hat
        // cuentan aunque los graves del kick tengan mucha mas energia.
        std::vector<double> model ((size_t) bins);
        for (int it = 0; it < 80; ++it)
        {
            std::fill (model.begin(), model.end(), 1.0e-12);
            for (int k = 0; k < K; ++k)
                for (int b = 0; b < bins; ++b)
                    model[(size_t) b] += g[(size_t) k] * W[(size_t) k][(size_t) b];
            for (int k = 0; k < K; ++k)
            {
                double num = 0.0, den = 1.0e-12;
                for (int b = 0; b < bins; ++b)
                {
                    num += (double) W[(size_t) k][(size_t) b] * v[b] / model[(size_t) b];
                    den += (double) W[(size_t) k][(size_t) b];
                }
                g[(size_t) k] *= num / den;
            }
        }

        for (int k = 0; k < K; ++k)
            sum[(size_t) k] += g[(size_t) k];
    }

    for (int k = 0; k < K; ++k)
    {
        const auto& t = templates.at ((int) classes[(size_t) k]);
        const double typical = t.level / juce::jmax (1, t.count);
        result[(size_t) k] = (float) (sum[(size_t) k] / (lastFrame - firstFrame + 1) / juce::jmax (1.0e-12, typical));
    }
    return result;
}

bool LayerSeparator::hasTemplate (DrumClass cls) const
{
    const auto it = templates.find ((int) cls);
    return it != templates.end() && it->second.count > 0;
}

std::vector<LayerSeparator::Layer> LayerSeparator::separate (juce::int64 start, juce::int64 length, const std::vector<DrumClass>& classes,
                                                             const juce::AudioBuffer<float>* source, int alignOffset) const
{
    const auto& src = source != nullptr ? *source : audio;
    std::vector<Layer> layers;
    const int K = (int) classes.size();
    if (K < 2 || length <= 0)
        return layers;

    // Un grave sin plantilla (todos los kicks de la grabacion llevan un hat encima, o la
    // caja los tapa) con sonidos que si la tienen: esos se ajustan solo en su banda (los
    // agudos en 5-16 kHz; una caja o unas palmas por encima de 250 Hz) y el grave es lo
    // que sobra.
    auto isLow = [] (DrumClass c) { return c == DrumClass::Kick || c == DrumClass::Tom; };
    auto isHigh = [] (DrumClass c) { return c == DrumClass::ClosedHat || c == DrumClass::OpenHat || c == DrumClass::Shaker
                                         || c == DrumClass::Ride || c == DrumClass::Crash; };
    int residual = -1;
    bool allHigh = true;
    for (int k = 0; k < K; ++k)
    {
        const auto c = classes[(size_t) k];
        if (hasTemplate (c))
        {
            allHigh = allHigh && isHigh (c);
            continue;
        }
        if (residual >= 0 || ! isLow (c))
            return layers;   // mas de un sonido sin plantilla, o uno que no es grave
        residual = k;
    }
    const bool residualMain = residual >= 0;

    const int frames = (int) ((length + n / 2) / hop) + 2;
    const auto V = magnitudes (src, start, frames);

    // Plantilla de cada capa trama a trama (mas alla de su duracion, con caida)
    std::vector<std::vector<float>> W ((size_t) K);
    for (int k = 0; k < K; ++k)
    {
        if (k == residual)
        {
            W[(size_t) k].assign ((size_t) frames * (size_t) bins, 0.0f);   // se rellena con lo que sobra
            continue;
        }
        const auto& t = templates.at ((int) classes[(size_t) k]);
        auto& w = W[(size_t) k];
        w.resize ((size_t) frames * (size_t) bins);
        const int shift = (int) std::lround ((double) alignOffset / hop);
        for (int f = 0; f < frames; ++f)
        {
            const int rel = f - shift;
            const int tf = juce::jlimit (0, t.frames - 1, rel);
            const float decay = rel < t.frames ? 1.0f : std::pow (0.8f, (float) (rel - t.frames + 1));
            for (int b = 0; b < bins; ++b)
                w[(size_t) f * bins + (size_t) b] = t.mag[(size_t) tf * bins + (size_t) b] / (float) t.count * decay + 1.0e-9f;
        }
    }

    // Volumen de cada capa en cada trama (NMF con plantillas fijas, regla multiplicativa)
    std::vector<float> gain ((size_t) K * (size_t) frames, 1.0f);
    const int hf0 = (int) std::ceil ((allHigh ? 5000.0 : 250.0) * n / sampleRate), hf1 = juce::jmin (bins - 1, (int) (16000.0 * n / sampleRate));
    for (int f = 0; residualMain && f < frames; ++f)
    {
        const float* v = V.data() + (size_t) f * bins;
        for (int k = 0; k < K; ++k)
        {
            if (k == residual)
                continue;
            const float* w = W[(size_t) k].data() + (size_t) f * bins;
            double num = 0.0, den = 1.0e-12;
            for (int b = hf0; b <= hf1; ++b) { num += (double) w[b] * v[b]; den += (double) w[b] * w[b]; }
            gain[(size_t) k * frames + (size_t) f] = (float) (num / den / (K - 1));
        }
        auto* wr = W[(size_t) residual].data() + (size_t) f * bins;
        for (int b = 0; b < bins; ++b)
        {
            double known = 0.0;
            for (int k = 0; k < K; ++k)
                if (k != residual)
                    known += gain[(size_t) k * frames + (size_t) f] * W[(size_t) k][(size_t) f * bins + (size_t) b];
            wr[b] = (float) juce::jmax (1.0e-9, (double) v[b] - known);
        }
        gain[(size_t) residual * frames + (size_t) f] = 1.0f;
    }

    for (int f = 0; ! residualMain && f < frames; ++f)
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
