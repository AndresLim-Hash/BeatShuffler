#include "dsp/OnsetNet.h"
#include "dsp/Cancellation.h"
#include <juce_dsp/juce_dsp.h>

namespace bs
{

namespace
{
    // Pesos generados por tools/TrainDetector.cpp
    #include "dsp/OnsetNetModel.inc"

    constexpr float floorLog = -5.0f;   // log10 del suelo (-100 dB)
}

OnsetNet::Features OnsetNet::analyse (const float* mono, int numSamples, double sampleRate)
{
    Features f;
    f.sampleRate = sampleRate;
    f.hop = juce::jmax (1, (int) std::lround (sampleRate / framesPerSecond));
    if (mono == nullptr || numSamples <= 0)
        return f;

    // Nivel: la grabacion se normaliza a su pico (solo cuentan los niveles relativos)
    float peak = 0.0f;
    for (int i = 0; i < numSamples; ++i) peak = juce::jmax (peak, std::abs (mono[i]));
    if (peak < 1.0e-6f)
        return f;
    const float gain = 1.0f / peak;

    // Dos resoluciones: ventana de ~46 ms para las bandas graves (por debajo de 1 kHz) y de
    // ~12 ms para las agudas. Con la ventana larga en todas, el clic de un kick (1-3 ms) se
    // emborronaba en varias tramas y parecia un hat; el hat dura de 30 a 80 ms.
    int longOrder = 9;
    while ((1 << longOrder) < (int) std::lround (0.04 * sampleRate) && longOrder < 14) ++longOrder;
    const int orders[2] = { longOrder, longOrder - 2 };
    constexpr double splitHz = 1000.0;

    std::vector<double> edges ((size_t) numBands + 2);   // bandas triangulares logaritmicas, 30 Hz a 16 kHz
    const double lo = 30.0, hi = juce::jmin (16000.0, 0.47 * sampleRate);
    for (int b = 0; b < numBands + 2; ++b)
        edges[(size_t) b] = lo * std::pow (hi / lo, (double) b / (numBands + 1));

    struct Resolution
    {
        int n = 0, bins = 0;
        std::unique_ptr<juce::dsp::FFT> fft;
        std::vector<float> window;
    };
    Resolution res[2];
    for (int r = 0; r < 2; ++r)
    {
        res[r].n = 1 << orders[r];
        res[r].bins = res[r].n / 2 + 1;
        res[r].fft = std::make_unique<juce::dsp::FFT> (orders[r]);
        res[r].window.resize ((size_t) res[r].n);
        for (int i = 0; i < res[r].n; ++i)
            res[r].window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / res[r].n));
    }

    std::vector<int> bandRes ((size_t) numBands);
    std::vector<std::vector<std::pair<int, float>>> filters ((size_t) numBands);
    for (int b = 0; b < numBands; ++b)
    {
        const double l = edges[(size_t) b], c = edges[(size_t) b + 1], r = edges[(size_t) b + 2];
        const int ri = c < splitHz ? 0 : 1;
        bandRes[(size_t) b] = ri;
        const int n = res[ri].n, bins = res[ri].bins;
        double sum = 0.0;
        for (int k = 1; k < bins; ++k)
        {
            const double hz = k * sampleRate / n;
            const double w = hz <= l || hz >= r ? 0.0 : hz <= c ? (hz - l) / (c - l) : (r - hz) / (r - c);
            if (w > 0.0) { filters[(size_t) b].push_back ({ k, (float) w }); sum += w; }
        }
        if (filters[(size_t) b].empty())   // banda mas estrecha que un bin: el bin mas cercano
        {
            filters[(size_t) b].push_back ({ juce::jlimit (1, bins - 1, (int) std::lround (c * n / sampleRate)), 1.0f });
            sum = 1.0;
        }
        for (auto& [k, w] : filters[(size_t) b]) w = (float) (w / sum);
    }

    f.frames = numSamples / f.hop + 1;
    f.bands.assign ((size_t) f.frames * numBands, floorLog);
    std::vector<float> buf[2] = { std::vector<float> ((size_t) res[0].n * 2), std::vector<float> ((size_t) res[1].n * 2) };
    for (int t = 0; t < f.frames; ++t)
    {
        Cancellation::check();
        for (int r = 0; r < 2; ++r)
        {
            const int n = res[r].n;
            std::fill (buf[r].begin(), buf[r].end(), 0.0f);
            const int start = t * f.hop - n / 2;
            for (int i = 0; i < n; ++i)
            {
                const int idx = start + i;
                if (idx >= 0 && idx < numSamples)
                    buf[r][(size_t) i] = mono[idx] * gain * res[r].window[(size_t) i];
            }
            res[r].fft->performFrequencyOnlyForwardTransform (buf[r].data(), true);
        }
        float* out = f.bands.data() + (size_t) t * numBands;
        for (int b = 0; b < numBands; ++b)
        {
            const int r = bandRes[(size_t) b];
            const double norm = 2.0 / res[r].n;   // amplitud de un seno a escala completa ~ 1
            double e = 0.0;
            for (const auto& [k, w] : filters[(size_t) b])
            {
                const double m = buf[r][(size_t) k] * norm;
                e += w * m * m;
            }
            out[b] = (float) std::log10 (1.0e-5 + std::sqrt (e));
        }
    }
    return f;
}

void OnsetNet::makeInput (const Features& f, int frame, float* out)
{
    auto band = [&] (int t, int b) { return t < 0 || t >= f.frames ? floorLog : f.bands[(size_t) t * numBands + (size_t) b]; };
    int i = 0;
    for (int k = -before; k <= after; ++k)
        for (int b = 0; b < numBands; ++b)
            out[i++] = band (frame + k, b);
    for (int k = -diffBefore; k <= diffAfter; ++k)
        for (int b = 0; b < numBands; ++b)
            out[i++] = juce::jmax (0.0f, band (frame + k, b) - band (frame + k - 1, b));
    jassert (i == numInputs);
}

const OnsetNet::Model& OnsetNet::builtIn()
{
    static const Model model = []
    {
        Model m;
        if (onsetLayers <= 0)
            return m;
        m.sizes.assign (onsetSizes, onsetSizes + onsetLayers + 1);
        m.mean.assign (onsetMean, onsetMean + onsetSizes[0]);
        m.scale.assign (onsetScale, onsetScale + onsetSizes[0]);
        for (int c = 0; c < numFamilies; ++c)
            m.thresholds[(size_t) c] = onsetThresholds[c];
        const float* w = onsetWeights;
        const float* b = onsetBiases;
        for (int l = 0; l < onsetLayers; ++l)
        {
            const int in = onsetSizes[l], out = onsetSizes[l + 1];
            m.weights.emplace_back (w, w + in * out);
            m.biases.emplace_back (b, b + out);
            w += in * out;
            b += out;
        }
        return m;
    }();
    return model;
}

std::vector<float> OnsetNet::activations (const Model& model, const Features& f)
{
    std::vector<float> result ((size_t) f.frames * numFamilies, 0.0f);
    if (! model.isValid() || f.frames == 0)
        return result;

    const int layers = (int) model.sizes.size() - 1;
    std::vector<float> input ((size_t) numInputs), a, next;
    for (int t = 0; t < f.frames; ++t)
    {
        Cancellation::check();
        makeInput (f, t, input.data());
        a.resize ((size_t) numInputs);
        for (int i = 0; i < numInputs; ++i)
            a[(size_t) i] = juce::jlimit (-8.0f, 8.0f, (input[(size_t) i] - model.mean[(size_t) i]) * model.scale[(size_t) i]);
        for (int l = 0; l < layers; ++l)
        {
            const int in = model.sizes[(size_t) l], out = model.sizes[(size_t) l + 1];
            next.assign ((size_t) out, 0.0f);
            const auto& W = model.weights[(size_t) l];
            for (int o = 0; o < out; ++o)
            {
                float s = model.biases[(size_t) l][(size_t) o];
                const float* row = W.data() + (size_t) o * (size_t) in;
                for (int i = 0; i < in; ++i)
                    s += row[i] * a[(size_t) i];
                next[(size_t) o] = l < layers - 1 ? (s > 0.0f ? s : 0.01f * s) : 1.0f / (1.0f + std::exp (-s));
            }
            std::swap (a, next);
        }
        for (int c = 0; c < numFamilies; ++c)
            result[(size_t) t * numFamilies + (size_t) c] = a[(size_t) c];
    }
    return result;
}

std::vector<OnsetNet::Onset> OnsetNet::pick (const std::vector<float>& act, const Features& f,
                                             const std::array<float, numFamilies>& thresholds)
{
    std::vector<Onset> onsets;
    constexpr int reach = 3;   // +-30 ms
    for (int c = 0; c < numFamilies; ++c)
        for (int t = 0; t < f.frames; ++t)
        {
            const float p = act[(size_t) t * numFamilies + (size_t) c];
            if (p < thresholds[(size_t) c])
                continue;
            bool peak = true;
            for (int k = -reach; k <= reach && peak; ++k)
            {
                const int u = t + k;
                if (k == 0 || u < 0 || u >= f.frames) continue;
                const float q = act[(size_t) u * numFamilies + (size_t) c];
                peak = k < 0 ? p > q : p >= q;   // en un empate gana la primera trama
            }
            if (peak)
                onsets.push_back ({ f.sampleOfFrame (t), c, p });
        }
    std::sort (onsets.begin(), onsets.end(), [] (const Onset& a, const Onset& b) { return a.sample < b.sample; });
    return onsets;
}

std::vector<OnsetNet::Onset> OnsetNet::detect (const float* mono, int numSamples, double sampleRate)
{
    const auto& model = builtIn();
    if (! model.isValid())
        return {};
    const auto f = analyse (mono, numSamples, sampleRate);
    return pick (activations (model, f), f, model.thresholds);
}

} // namespace bs
