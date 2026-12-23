#include "dsp/HitListener.h"
#include "dsp/NetCore.h"
#include "dsp/PluginResources.h"
#include "dsp/StemSeparator.h"
#include <juce_dsp/juce_dsp.h>

namespace bs
{

namespace
{
    using namespace netcore;

    constexpr double modelRate = 44100.0;
    constexpr int fftOrder = 11, fftSize = 1 << fftOrder, hop = 441, bins = fftSize / 2;
    constexpr int units = 60, numLayers = 3;

    /** Orden de la red (kick, caja, tom, hat, plato) en el de OnsetNet::Family. */
    constexpr std::array<int, HitListener::numFamilies> familyOfOutput { OnsetNet::Kick, OnsetNet::Snare, OnsetNet::Tom, OnsetNet::Hat, OnsetNet::Cymbal };

    struct Net
    {
        NetTensors tensors;
        bool valid = false;

        const std::vector<float>& operator[] (const std::string& name) const   { return tensors.at (name).data; }

        Net()
        {
            juce::String error;
            const auto file = HitListener::findModelFile();
            if (! file.existsAsFile() || ! loadNet (file, "adtof", tensors, error))
                return;

            // Otra red con el mismo nombre no puede leer fuera de sus datos
            auto has = [this] (const std::string& name, size_t size)
            {
                const auto it = tensors.find (name);
                return it != tensors.end() && it->second.size() == size;
            };
            valid = has ("out.w", (size_t) HitListener::numFamilies * 2 * units) && has ("out.b", HitListener::numFamilies);
            const int channels[] = { 1, 32, 32, 64, 64 };
            for (int c = 0; c < 4; ++c)
            {
                const auto name = "conv" + std::to_string (c / 2) + std::to_string (c % 2);
                const auto out = (size_t) channels[c + 1];
                valid = valid && has (name + ".w", out * (size_t) channels[c] * 9) && has (name + ".b", out) && has (name + ".gain", out) && has (name + ".shift", out);
            }
            for (int g = 0; g < numLayers; ++g)
                for (const char* d : { "f", "b" })
                {
                    const auto name = "gru" + std::to_string (g) + d;
                    const size_t in = g == 0 ? 640 : 2 * units;
                    valid = valid && has (name + ".wi", 3 * units * in) && has (name + ".wh", 3 * units * units) && has (name + ".bi", 3 * units) && has (name + ".bh", 3 * units);
                }
        }
    };

    const Net& net()
    {
        static const Net n;
        return n;
    }

    /** Mapa [canal][trama * ancho + banda]. */
    struct Map
    {
        int channels = 0, frames = 0, width = 0;
        std::vector<float> data;
        Map (int c, int t, int w) : channels (c), frames (t), width (w), data ((size_t) c * (size_t) t * (size_t) w, 0.0f) {}
        float* row (int c, int t)               { return data.data() + ((size_t) c * (size_t) frames + (size_t) t) * (size_t) width; }
        const float* row (int c, int t) const   { return data.data() + ((size_t) c * (size_t) frames + (size_t) t) * (size_t) width; }
    };

    /** Convolucion 3x3 con ceros en los bordes, ReLU y normalizacion por canal. */
    Map convolve (const Map& in, const Net& n, const std::string& name, int outChannels)
    {
        const auto& weights = n[name + ".w"];
        const auto& bias = n[name + ".b"];
        const auto& gain = n[name + ".gain"];
        const auto& shift = n[name + ".shift"];
        Map out (outChannels, in.frames, in.width);
        const int K = in.channels * 9, w = in.width;
        constexpr int block = 24;   // tramas de una vez: las columnas caben en la cache

        parallelFor ((in.frames + block - 1) / block, [&] (int task)
        {
            const int t0 = task * block, t1 = juce::jmin (in.frames, t0 + block), columns = (t1 - t0) * w;
            std::vector<float> patches ((size_t) K * (size_t) columns, 0.0f), result ((size_t) outChannels * (size_t) columns, 0.0f);
            for (int c = 0; c < in.channels; ++c)
                for (int dt = 0; dt < 3; ++dt)
                    for (int df = 0; df < 3; ++df)
                    {
                        float* dst = patches.data() + (size_t) (c * 9 + dt * 3 + df) * (size_t) columns;
                        const int first = juce::jmax (0, 1 - df), last = juce::jmin (w, w + 1 - df);
                        for (int t = t0; t < t1; ++t)
                            if (const int from = t + dt - 1; from >= 0 && from < in.frames)
                                std::copy (in.row (c, from) + first + df - 1, in.row (c, from) + last + df - 1, dst + (size_t) (t - t0) * (size_t) w + first);
                    }
            gemm (outChannels, columns, K, weights.data(), patches.data(), columns, result.data(), columns);
            for (int c = 0; c < outChannels; ++c)
            {
                const float* src = result.data() + (size_t) c * (size_t) columns;
                float* dst = out.row (c, t0);
                for (int i = 0; i < columns; ++i)
                    dst[i] = juce::jmax (0.0f, src[i] + bias[(size_t) c]) * gain[(size_t) c] + shift[(size_t) c];
            }
        });
        return out;
    }

    /** Maximo de cada tres bandas; el relleno que falte se reparte a los dos lados. */
    Map poolBands (const Map& in)
    {
        const int width = (in.width + 2) / 3, left = (width * 3 - in.width) / 2;
        Map out (in.channels, in.frames, width);
        for (int c = 0; c < in.channels; ++c)
        {
            Cancellation::check();
            for (int t = 0; t < in.frames; ++t)
            {
                const float* src = in.row (c, t);
                float* dst = out.row (c, t);
                for (int b = 0; b < width; ++b)
                {
                    float v = -std::numeric_limits<float>::infinity();
                    bool padded = false;
                    for (int k = b * 3 - left; k < b * 3 - left + 3; ++k)
                    {
                        if (k >= 0 && k < in.width) v = juce::jmax (v, src[k]);
                        else padded = true;
                    }
                    dst[b] = padded ? juce::jmax (v, 0.0f) : v;   // el relleno son ceros, y cuentan
                }
            }
        }
        return out;
    }

    float sigmoid (float x)   { return 1.0f / (1.0f + std::exp (-x)); }

    /** Una direccion de una capa GRU: x [trama * in] -> y [trama * 2 * units], en su mitad. */
    void runGru (const Net& n, const std::string& name, const std::vector<float>& x, int frames, int in, bool reverse, float* y)
    {
        const auto& wi = n[name + ".wi"];
        const auto& wh = n[name + ".wh"];
        const auto& bi = n[name + ".bi"];
        const auto& bh = n[name + ".bh"];

        // La parte de la entrada, de todas las tramas a la vez: W * x' con las tramas en columnas
        std::vector<float> columns ((size_t) in * (size_t) frames), input ((size_t) (3 * units) * (size_t) frames, 0.0f);
        for (int t = 0; t < frames; ++t)
            for (int i = 0; i < in; ++i)
                columns[(size_t) i * (size_t) frames + (size_t) t] = x[(size_t) t * (size_t) in + (size_t) i];
        gemm (3 * units, frames, in, wi.data(), columns.data(), frames, input.data(), frames);

        std::array<float, units> h {};
        std::array<float, 3 * units> state {};
        for (int step = 0; step < frames; ++step)
        {
            if (step % 64 == 0)
                Cancellation::check();
            const int t = reverse ? frames - 1 - step : step;
            for (int j = 0; j < 3 * units; ++j)
            {
                float sum = bh[(size_t) j];
                const float* w = wh.data() + (size_t) j * units;
                for (int k = 0; k < units; ++k)
                    sum += w[k] * h[(size_t) k];
                state[(size_t) j] = sum;
            }
            auto fromInput = [&] (int j) { return input[(size_t) j * (size_t) frames + (size_t) t] + bi[(size_t) j]; };
            for (int j = 0; j < units; ++j)
            {
                const float r = sigmoid (fromInput (j) + state[(size_t) j]);
                const float z = sigmoid (fromInput (units + j) + state[(size_t) (units + j)]);
                const float candidate = std::tanh (fromInput (2 * units + j) + r * state[(size_t) (2 * units + j)]);
                h[(size_t) j] = (1.0f - z) * candidate + z * h[(size_t) j];
            }
            std::copy (h.begin(), h.end(), y + (size_t) t * 2 * units + (reverse ? units : 0));
        }
    }
}

juce::File HitListener::findModelFile()   { return findPluginResource ("adtof_drums.bsnn"); }
bool HitListener::isAvailable()           { return net().valid; }

float HitListener::Heard::near (double seconds, int family, double reach) const
{
    float best = 0.0f;
    for (int f = (int) std::ceil ((seconds - reach) * framesPerSecond); f <= (int) std::floor ((seconds + reach) * framesPerSecond); ++f)
        best = juce::jmax (best, at (f, family));
    return best;
}

std::vector<float> HitListener::features (const float* mono, int numSamples, double sampleRate, int& frames)
{
    frames = 0;
    if (mono == nullptr || numSamples <= 0 || sampleRate <= 0.0)
        return {};

    std::vector<float> resampled;
    if (std::abs (sampleRate - modelRate) > 1.0e-6)
    {
        resampled = StemSeparator::resampled (mono, numSamples, sampleRate, modelRate);
        mono = resampled.data();
        numSamples = (int) resampled.size();
    }

    // Bandas de 12 por octava, de 20 Hz a 20 kHz, llevadas al bin mas cercano y sin repetir
    static const auto filters = []
    {
        std::vector<int> edges;
        const double factor = std::pow (2.0, 1.0 / 12.0), width = modelRate / fftSize;
        for (double f = 20.0; f <= 20000.0 * (1.0 + 1.0e-12); f *= factor)
        {
            int bin = juce::jlimit (0, bins - 1, (int) std::floor (f / width));
            if (bin + 1 < bins && std::abs ((bin + 1) * width - f) < std::abs (bin * width - f))
                ++bin;
            if (edges.empty() || bin > edges.back())
                edges.push_back (bin);
        }
        std::vector<std::vector<std::pair<int, float>>> bands;
        for (size_t i = 0; i + 2 < edges.size(); ++i)
        {
            const int left = edges[i], centre = edges[i + 1], right = edges[i + 2];
            std::vector<std::pair<int, float>> band;
            for (int b = left; b < centre; ++b)   band.push_back ({ b, (float) (b - left) / (float) (centre - left) });
            band.push_back ({ centre, 1.0f });
            for (int b = centre + 1; b < right; ++b) band.push_back ({ b, (float) (right - b) / (float) (right - centre) });
            float sum = 0.0f;
            for (const auto& [b, w] : band) sum += w;
            for (auto& [b, w] : band) w /= sum;
            bands.push_back (std::move (band));
        }
        return bands;
    }();
    jassert ((int) filters.size() == numBands);

    static const auto window = []
    {
        std::vector<float> w ((size_t) fftSize);
        for (int i = 0; i < fftSize; ++i)
            w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / (fftSize - 1)));
        return w;
    }();

    frames = numSamples / hop + 1;
    std::vector<float> out ((size_t) frames * numBands, 0.0f);
    juce::dsp::FFT fft (fftOrder);
    std::vector<float> buffer ((size_t) fftSize * 2);
    for (int t = 0; t < frames; ++t)
    {
        if (t % 64 == 0)
            Cancellation::check();
        std::fill (buffer.begin(), buffer.end(), 0.0f);
        const int start = t * hop - fftSize / 2;
        for (int i = juce::jmax (0, -start); i < fftSize && start + i < numSamples; ++i)
            if (const float v = mono[start + i]; std::isfinite (v))
                buffer[(size_t) i] = v * window[(size_t) i];
        fft.performFrequencyOnlyForwardTransform (buffer.data(), true);
        for (int b = 0; b < numBands; ++b)
        {
            float sum = 0.0f;
            for (const auto& [k, w] : filters[(size_t) b])
                sum += w * buffer[(size_t) k];
            out[(size_t) t * numBands + (size_t) b] = std::log10 (1.0f + sum);
        }
    }
    return out;
}

HitListener::Heard HitListener::listen (const float* mono, int numSamples, double sampleRate)
{
    // La red distingue niveles absolutos: con un loop a -18 dB dejaba de oir 4 de cada 5 cajas bajo un kick.
    // Todos entran igual, a 12 dB por encima de la escala completa (medido de -24 a +24 dB: ahi es donde
    // mas golpes oye sin inventar mas)
    float peak = 0.0f;
    for (int i = 0; mono != nullptr && i < numSamples; ++i)
        if (std::isfinite (mono[i]))
            peak = juce::jmax (peak, std::abs (mono[i]));
    if (peak < 1.0e-6f)
        return {};

    // Un segundo de vuelta por cada lado: son 100 tramas justas
    const int around = (int) std::lround (sampleRate), total = numSamples + 2 * around;
    std::vector<float> looped ((size_t) total);
    for (int i = 0; i < total; ++i)
        looped[(size_t) i] = mono[(((i - around) % numSamples) + numSamples) % numSamples] * (4.0f / peak);

    auto wide = hear (looped.data(), total, sampleRate);
    constexpr int lead = (int) framesPerSecond;
    Heard heard;
    heard.frames = juce::jlimit (0, juce::jmax (0, wide.frames - lead), (int) std::ceil (numSamples / sampleRate * framesPerSecond));
    if (heard.frames > 0)
    {
        const auto first = wide.value.begin() + (std::ptrdiff_t) lead * numFamilies;
        heard.value.assign (first, first + (std::ptrdiff_t) heard.frames * numFamilies);
    }
    return heard;
}

int HitListener::familyOf (DrumClass c)
{
    switch (c)
    {
        case DrumClass::Kick:      return OnsetNet::Kick;
        case DrumClass::Snare:
        case DrumClass::Clap:
        case DrumClass::Rim:       return OnsetNet::Snare;
        case DrumClass::ClosedHat:
        case DrumClass::OpenHat:
        case DrumClass::Shaker:    return OnsetNet::Hat;
        case DrumClass::Tom:       return OnsetNet::Tom;
        case DrumClass::Ride:
        case DrumClass::Crash:     return OnsetNet::Cymbal;
        default:                   return -1;
    }
}

HitListener::Heard HitListener::hear (const float* mono, int numSamples, double sampleRate)
{
    Heard heard;
    if (! isAvailable())
        return heard;

    int frames = 0;
    auto spectrum = features (mono, numSamples, sampleRate, frames);
    if (frames <= 0)
        return heard;

    Map x (1, frames, numBands);
    x.data = std::move (spectrum);
    x = poolBands (convolve (convolve (x, net(), "conv00", 32), net(), "conv01", 32));
    x = poolBands (convolve (convolve (x, net(), "conv10", 64), net(), "conv11", 64));

    // Una fila por trama: banda a banda, sus canales
    int width = x.width * x.channels;
    std::vector<float> rows ((size_t) frames * (size_t) width);
    for (int c = 0; c < x.channels; ++c)
        for (int t = 0; t < frames; ++t)
            for (int b = 0; b < x.width; ++b)
                rows[(size_t) t * (size_t) width + (size_t) (b * x.channels + c)] = x.row (c, t)[b];

    for (int layer = 0; layer < numLayers; ++layer)
    {
        std::vector<float> next ((size_t) frames * 2 * units);
        const auto name = "gru" + std::to_string (layer);
        parallelFor (2, [&] (int d) { runGru (net(), name + (d == 0 ? "f" : "b"), rows, frames, width, d == 1, next.data()); });
        rows = std::move (next);
        width = 2 * units;
    }

    const auto& w = net()["out.w"];
    const auto& bias = net()["out.b"];
    heard.frames = frames;
    heard.value.resize ((size_t) frames * numFamilies);
    for (int t = 0; t < frames; ++t)
        for (int o = 0; o < numFamilies; ++o)
        {
            float sum = bias[(size_t) o];
            for (int k = 0; k < width; ++k)
                sum += w[(size_t) (o * width + k)] * rows[(size_t) t * (size_t) width + (size_t) k];
            heard.value[(size_t) t * numFamilies + (size_t) familyOfOutput[(size_t) o]] = sigmoid (sum);
        }
    return heard;
}

std::vector<HitListener::Hit> HitListener::pick (const Heard& heard, int family, float threshold)
{
    // Lo que sobresale de la media de los 100 ms de antes, y maximo de su entorno
    constexpr int averageBefore = 10, averageAfter = 1, maxBefore = 2, maxAfter = 1, together = 2;
    const int n = heard.frames;
    if (n == 0)
        return {};
    auto edge = [&] (int f) { return heard.at ((f % n + n) % n, family); };   // el loop da la vuelta
    std::vector<float> above ((size_t) n);
    for (int f = 0; f < n; ++f)
    {
        float sum = 0.0f;
        for (int k = -averageBefore; k <= averageAfter; ++k)
            sum += edge (f + k);
        above[(size_t) f] = juce::jmax (0.0f, heard.at (f, family) - sum / (float) (averageBefore + 1 + averageAfter));
    }

    std::vector<Hit> hits;
    int previous = -1000;
    for (int f = 0; f < n; ++f)
    {
        const float v = above[(size_t) f];
        bool peak = v >= threshold;
        for (int k = -maxBefore; k <= maxAfter && peak; ++k)
            peak = v >= above[(size_t) (((f + k) % n + n) % n)];
        if (! peak)
            continue;
        if (f - previous <= together)   // el mismo golpe: se queda la trama mas fuerte
        {
            if (v > hits.back().strength)
                hits.back() = { f / framesPerSecond, v };
        }
        else
        {
            hits.push_back ({ f / framesPerSecond, v });
        }
        previous = f;
    }
    return hits;
}

} // namespace bs
