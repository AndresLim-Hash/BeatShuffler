#include "dsp/ContinuousSeparator.h"
#include "dsp/Cancellation.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>

namespace bs::ContinuousSeparator
{

std::map<DrumClass, juce::AudioBuffer<float>> separate (const juce::AudioBuffer<float>& audio, double sampleRate,
                                                        const std::vector<Hit>& hits, const Options& options)
{
    std::map<DrumClass, juce::AudioBuffer<float>> out;
    const int channels = audio.getNumChannels();
    const int N = audio.getNumSamples();
    if (N <= 0 || channels <= 0 || hits.empty())
        return out;

    const int order = sampleRate > 60000.0 ? 12 : 11;   // ~46 ms
    const int n = 1 << order, hop = n / 8, bins = n / 2 + 1;
    const int T = (N + hop - 1) / hop;                  // tramas centradas en t * hop, el loop es circular
    if (T < 4)
        return out;                                      // mas corta que una plantilla minima: sin stems
    const int L = juce::jlimit (4, T, (int) std::ceil (options.templateSeconds * sampleRate / hop));
    const int lead = 1;                                 // la plantilla empieza una trama antes del ataque

    std::vector<float> window ((size_t) n);
    for (int i = 0; i < n; ++i)
        window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / n));

    auto wrapSample = [N] (juce::int64 i) { i %= N; return (int) (i < 0 ? i + N : i); };
    auto wrapFrame = [T] (int f) { f %= T; return f < 0 ? f + T : f; };

    // Magnitud de la mezcla en mono
    juce::dsp::FFT fft (order);
    std::vector<float> V ((size_t) T * (size_t) bins, 0.0f);
    {
        std::vector<float> mono ((size_t) n * 2);
        for (int t = 0; t < T; ++t)
        {
            Cancellation::check();
            std::fill (mono.begin(), mono.end(), 0.0f);
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto* x = audio.getReadPointer (ch);
                for (int i = 0; i < n; ++i)
                    mono[(size_t) i] += x[wrapSample ((juce::int64) t * hop - n / 2 + i)] * window[(size_t) i] / (float) channels;
            }
            fft.performFrequencyOnlyForwardTransform (mono.data(), true);
            std::copy (mono.begin(), mono.begin() + bins, V.begin() + (std::ptrdiff_t) ((size_t) t * (size_t) bins));
        }
    }

    std::vector<DrumClass> classes;
    for (const auto& h : hits)
        if (std::find (classes.begin(), classes.end(), h.cls) == classes.end())
            classes.push_back (h.cls);
    const int K = (int) classes.size();

    // El golpe siguiente (de cualquier tipo) de cada golpe; los que suenan a la vez no cuentan
    std::vector<juce::int64> attacks;
    for (const auto& h : hits)
        attacks.push_back (h.attack);
    std::sort (attacks.begin(), attacks.end());
    auto nextAttack = [&] (juce::int64 at)
    {
        const auto it = std::upper_bound (attacks.begin(), attacks.end(), at + hop);
        return it != attacks.end() ? *it : attacks.front() + N;
    };
    auto frameOf = [&] (juce::int64 at) { return (int) std::llround ((double) at / hop) - lead; };

    // Plantillas: media de los golpes limpios (o de todos, si no hay limpios) en las tramas que
    // acaban antes del golpe siguiente; despues, la caida de cada frecuencia continua.
    std::vector<std::vector<float>> P ((size_t) K, std::vector<float> ((size_t) L * (size_t) bins, 0.0f));
    std::vector<int> cutBins ((size_t) K, 0);              // bandas por debajo que ese tipo no tiene
    std::vector<std::vector<float>> cap ((size_t) K);      // y su tope ahi (enforceHigh, enforceSnare)
    for (int k = 0; k < K; ++k)
    {
        const bool anyClean = std::any_of (hits.begin(), hits.end(), [&] (const Hit& h) { return h.cls == classes[(size_t) k] && h.clean; });
        std::vector<double> sum ((size_t) L * (size_t) bins, 0.0);
        std::vector<int> count ((size_t) L, 0);
        for (const auto& h : hits)
        {
            if (h.cls != classes[(size_t) k] || (anyClean && ! h.clean))
                continue;
            const int a = frameOf (h.attack);
            const auto valid = juce::jlimit (1, L, (int) ((nextAttack (h.attack) - n / 2 - (juce::int64) a * hop) / hop) + 1);
            for (int tau = 0; tau < valid; ++tau)
            {
                const float* v = V.data() + (size_t) wrapFrame (a + tau) * (size_t) bins;
                for (int b = 0; b < bins; ++b)
                    sum[(size_t) tau * (size_t) bins + (size_t) b] += v[b];
                ++count[(size_t) tau];
            }
        }
        auto& p = P[(size_t) k];
        int last = -1;
        for (int tau = 0; tau < L && count[(size_t) tau] > 0; ++tau, ++last)
            for (int b = 0; b < bins; ++b)
                p[(size_t) tau * (size_t) bins + (size_t) b] = (float) (sum[(size_t) tau * (size_t) bins + (size_t) b] / count[(size_t) tau]);
        // La caida de cada frecuencia (medida en las ultimas tramas validas), nunca mas lenta que la
        // de su tipo: con una cola demasiado larga (antes, hasta -0,18 dB por trama, un T60 de ~2 s
        // tambien en kicks y cajas) la cola de un kick se quedaba parte de la caja que sonaba despues.
        const auto ck = classes[(size_t) k];
        const bool ringing = ck == DrumClass::OpenHat || ck == DrumClass::Ride || ck == DrumClass::Crash || ck == DrumClass::Triangle;
        const double t60 = ringing ? options.ringingT60 : options.tailT60;
        const float slowest = (float) std::pow (10.0, -60.0 / 20.0 / (t60 * sampleRate / hop));
        const int span = juce::jmin (last, 4);
        for (int b = 0; b < bins && last >= 0; ++b)
        {
            float r = juce::jmin (0.9f, slowest);
            if (span >= 1)
                r = juce::jlimit (0.5f, slowest, (float) std::pow ((p[(size_t) last * (size_t) bins + (size_t) b] + 1.0e-9f)
                                                                   / (p[(size_t) (last - span) * (size_t) bins + (size_t) b] + 1.0e-9f), 1.0 / span));
            for (int tau = last + 1; tau < L; ++tau)
                p[(size_t) tau * (size_t) bins + (size_t) b] = p[(size_t) (tau - 1) * (size_t) bins + (size_t) b] * r;
        }

        // Lo que ese instrumento no tiene: el grave de un hat o un plato, o el grave profundo de una
        // caja, es la cola de lo que sonaba debajo (en muchos loops todos los hats caen sobre la cola
        // de un kick, y todas las cajas llevan kick). Se quita al empezar (y con enforceHigh/Snare no
        // vuelve a crecer al ajustarla): ese grave lo explica el kick.
        const auto cls = classes[(size_t) k];
        const bool high = cls == DrumClass::ClosedHat || cls == DrumClass::OpenHat || cls == DrumClass::Shaker
                       || cls == DrumClass::Ride || cls == DrumClass::Crash;
        const bool snare = cls == DrumClass::Snare || cls == DrumClass::Clap || cls == DrumClass::Rim;
        const double below = high ? options.highCut : snare ? options.snareCut : 0.0;
        for (int b = 0; b < bins && below > 0.0; ++b)
        {
            const double hz = (double) b * sampleRate / n;
            if (hz >= below)
                break;
            const float g = (float) std::pow (hz / below, 4.0) * 1.0e-3f + 1.0e-6f;
            for (int tau = 0; tau < L; ++tau)
                p[(size_t) tau * (size_t) bins + (size_t) b] *= g;
            cutBins[(size_t) k] = b + 1;
        }
        if ((high && options.enforceHigh) || (snare && options.enforceSnare))
            cap[(size_t) k].assign (p.begin(), p.end());
    }

    // Volumen de cada tipo: solo en sus golpes (una trama antes y despues de su sitio)
    std::vector<std::vector<std::pair<int, float>>> act ((size_t) K);
    for (const auto& h : hits)
    {
        const int k = (int) (std::find (classes.begin(), classes.end(), h.cls) - classes.begin());
        const int a = frameOf (h.attack);
        for (int d = -h.spread; d <= h.spread; ++d)
        {
            const int f = wrapFrame (a + d);
            auto& list = act[(size_t) k];
            const auto it = std::find_if (list.begin(), list.end(), [f] (const auto& e) { return e.first == f; });
            const float v = d == 0 ? 1.0f : 0.1f;
            if (it == list.end()) list.push_back ({ f, v });
            else it->second = juce::jmax (it->second, v);
        }
    }

    // NMF convolutiva (divergencia de Kullback-Leibler, reglas multiplicativas)
    std::vector<float> lambda ((size_t) T * (size_t) bins), ratio ((size_t) T * (size_t) bins);
    auto model = [&]
    {
        std::fill (lambda.begin(), lambda.end(), 1.0e-9f);
        for (int k = 0; k < K; ++k)
            for (const auto& [f, h] : act[(size_t) k])
                for (int tau = 0; tau < L && h > 0.0f; ++tau)
                {
                    float* dst = lambda.data() + (size_t) wrapFrame (f + tau) * (size_t) bins;
                    const float* p = P[(size_t) k].data() + (size_t) tau * (size_t) bins;
                    for (int b = 0; b < bins; ++b)
                        dst[b] += h * p[b];
                }
        for (size_t i = 0; i < lambda.size(); ++i)
            ratio[i] = V[i] / lambda[i];
    };

    for (int it = 0; it < options.iterations; ++it)
    {
        model();
        for (int k = 0; k < K; ++k)
        {
            double den = 0.0;
            for (float v : P[(size_t) k]) den += v;
            for (auto& [f, h] : act[(size_t) k])
            {
                Cancellation::check();
                double num = 0.0;
                for (int tau = 0; tau < L; ++tau)
                {
                    const float* r = ratio.data() + (size_t) wrapFrame (f + tau) * (size_t) bins;
                    const float* p = P[(size_t) k].data() + (size_t) tau * (size_t) bins;
                    for (int b = 0; b < bins; ++b)
                        num += (double) p[b] * r[b];
                }
                h = (float) (h * num / (den + 1.0e-12));
            }
        }
        if (! options.adaptTemplates)
            continue;
        model();
        for (int k = 0; k < K; ++k)
        {
            double hs = 0.0;
            for (const auto& [f, h] : act[(size_t) k]) hs += h;
            if (hs <= 1.0e-12)
                continue;
            std::vector<float> num ((size_t) L * (size_t) bins, 0.0f);
            for (const auto& [f, h] : act[(size_t) k])
            {
                Cancellation::check();
                for (int tau = 0; tau < L; ++tau)
                {
                    const float* r = ratio.data() + (size_t) wrapFrame (f + tau) * (size_t) bins;
                    float* dst = num.data() + (size_t) tau * (size_t) bins;
                    for (int b = 0; b < bins; ++b)
                        dst[b] += h * r[b];
                }
            }
            auto& p = P[(size_t) k];
            for (size_t i = 0; i < p.size(); ++i)
                p[i] = (float) (p[i] * num[i] / hs);
            // Esa banda no vuelve a crecer: si no, todas las cajas con kick debajo (o todos los hats
            // sobre la cola de un kick) le devolvian el grave a la plantilla al ajustarla.
            if (! cap[(size_t) k].empty())
                for (int tau = 0; tau < L; ++tau)
                    for (int b = 0; b < cutBins[(size_t) k]; ++b)
                    {
                        const auto i = (size_t) tau * (size_t) bins + (size_t) b;
                        p[i] = juce::jmin (p[i], cap[(size_t) k][i]);
                    }
        }
    }

    // Lo que explica cada tipo (con un suelo de su espectro medio: lo que nadie explica, como
    // una cola mas larga que la plantilla, va al tipo al que mas se parece), trama a trama
    std::vector<std::vector<float>> floorSpec ((size_t) K, std::vector<float> ((size_t) bins, 0.0f));
    for (int k = 0; k < K; ++k)
    {
        double hs = 0.0;
        for (const auto& [f, h] : act[(size_t) k]) hs += h;
        const float level = (float) (hs / (double) juce::jmax ((size_t) 1, act[(size_t) k].size()));
        for (int tau = 0; tau < L; ++tau)
            for (int b = 0; b < bins; ++b)
                floorSpec[(size_t) k][(size_t) b] += 1.0e-3f * level * P[(size_t) k][(size_t) tau * (size_t) bins + (size_t) b] / (float) L;
    }

    // Mascaras de Wiener y reconstruccion (circular)
    for (auto c : classes)
        out[c] = juce::AudioBuffer<float> (channels, N);
    for (auto& [c, b] : out)
        b.clear();
    std::vector<float> norm ((size_t) N, 0.0f);
    for (int t = 0; t < T; ++t)
        for (int i = 0; i < n; ++i)
            norm[(size_t) wrapSample ((juce::int64) t * hop - n / 2 + i)] += window[(size_t) i] * window[(size_t) i];

    std::vector<float> part ((size_t) K * (size_t) bins), mask ((size_t) K * (size_t) bins), spec ((size_t) n * 2), buf ((size_t) n * 2);
    for (int t = 0; t < T; ++t)
    {
        Cancellation::check();
        for (int k = 0; k < K; ++k)
        {
            float* d = part.data() + (size_t) k * (size_t) bins;
            std::copy (floorSpec[(size_t) k].begin(), floorSpec[(size_t) k].end(), d);
            for (const auto& [f, h] : act[(size_t) k])
            {
                const int tau = wrapFrame (t - f);
                if (tau >= L)
                    continue;
                const float* p = P[(size_t) k].data() + (size_t) tau * (size_t) bins;
                for (int b = 0; b < bins; ++b)
                    d[b] += h * p[b];
            }
        }
        for (int b = 0; b < bins; ++b)
        {
            double sum = 0.0;
            for (int k = 0; k < K; ++k)
            {
                const double v = std::pow ((double) part[(size_t) k * (size_t) bins + (size_t) b], (double) options.maskPower);
                mask[(size_t) k * (size_t) bins + (size_t) b] = (float) v;
                sum += v;
            }
            for (int k = 0; k < K; ++k)
                mask[(size_t) k * (size_t) bins + (size_t) b] = sum > 0.0 ? (float) (mask[(size_t) k * (size_t) bins + (size_t) b] / sum) : 1.0f / (float) K;
        }
        for (int ch = 0; ch < channels; ++ch)
        {
            std::fill (spec.begin(), spec.end(), 0.0f);
            const auto* x = audio.getReadPointer (ch);
            for (int i = 0; i < n; ++i)
                spec[(size_t) i] = x[wrapSample ((juce::int64) t * hop - n / 2 + i)] * window[(size_t) i];
            fft.performRealOnlyForwardTransform (spec.data(), true);
            for (int k = 0; k < K; ++k)
            {
                std::fill (buf.begin(), buf.end(), 0.0f);
                for (int b = 0; b < bins; ++b)
                {
                    const float m = mask[(size_t) k * (size_t) bins + (size_t) b];
                    buf[(size_t) (2 * b)] = spec[(size_t) (2 * b)] * m;
                    buf[(size_t) (2 * b + 1)] = spec[(size_t) (2 * b + 1)] * m;
                }
                for (int b = 1; b < n / 2; ++b)
                {
                    buf[(size_t) (2 * (n - b))] = buf[(size_t) (2 * b)];
                    buf[(size_t) (2 * (n - b) + 1)] = -buf[(size_t) (2 * b + 1)];
                }
                fft.performRealOnlyInverseTransform (buf.data());
                auto* dst = out[classes[(size_t) k]].getWritePointer (ch);
                for (int i = 0; i < n; ++i)
                    dst[wrapSample ((juce::int64) t * hop - n / 2 + i)] += buf[(size_t) i] * window[(size_t) i];
            }
        }
    }
    for (auto& [c, b] : out)
        for (int ch = 0; ch < channels; ++ch)
        {
            auto* d = b.getWritePointer (ch);
            for (int i = 0; i < N; ++i)
                d[i] = norm[(size_t) i] > 1.0e-6f ? d[i] / norm[(size_t) i] : 0.0f;
        }
    return out;
}

} // namespace bs::ContinuousSeparator
