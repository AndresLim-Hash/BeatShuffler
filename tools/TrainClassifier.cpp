// Entrena la IA de reconocimiento de percusion de BeatShuffler y genera todo lo
// que el plugin necesita para funcionar sin conexion:
//   - Source/dsp/ClassifierModel.inc   pesos de la red (familia, "no es golpe",
//                                     variante y origen)
//   - models/references.bsref          biblioteca de referencias (huella de cada
//                                     sample etiquetado, para "se parece a...")
//   - docs/DATASHEET.md                ficha de cada familia y variante, con datos
//                                     acusticos y la validacion
//   - docs/catalogo.csv                todas las muestras con su etiqueta
//
// Datos:
//   - 29kSamplesDrumsDataset (Zenodo 4958592, CC BY 4.0): bateria acustica real.
//   - La coleccion de cajas de ritmos y sintetizadores catalogada por nombre con
//     tools/catalog_samples.py. Las muestras sin nombre util se etiquetan con la
//     propia red (autoentrenamiento) y solo se usan si mejoran la validacion.
//   - Golpes sinteticos (tests/DrumSynth.h).
// Cada golpe se usa suelto y dentro de loops que pasan por el mismo detector y
// el mismo extractor de rasgos que el plugin. Los golpes que el detector
// encuentra donde no hay nada (ecos, colas) ensenan a la red a descartarlos.
// Los platos tambien se tocan como en una bateria (ride a corcheas o negras sobre
// su propia cola, crash con el kick): sueltos al azar, la red no reconocia un ride
// tocado (lo llamaba hat) ni un plato encima del kick (ver docs/DIAGNOSTICO_PLATOS.md).
// El resultado no depende del numero de hilos (cada trozo lleva su propia semilla).
//
// Uso: BeatShufflerTrain --zenodo <carpeta> --catalog <catalog.csv> --out <ClassifierModel.inc>
//                        [--refs <references.bsref>] [--docs <carpeta docs>] [--root <coleccion>]
//                        [--epochs 60] [--zenodo-per-folder 700] [--hidden 160,80] [--limit N]
//                        [--no-pseudo] [--threads N] [--seed 1] [--platos-tocados 1] [--desde-integrada]
// --desde-integrada: ajuste fino de la red que lleva el plugin (sus pesos y su normalizacion)
// en vez de empezar de cero; si no mejora la validacion, se queda como estaba.

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/OnsetDetector.h"
#include "dsp/HitClassifier.h"
#include "dsp/NeuralClassifier.h"
#include "../tests/DrumSynth.h"
#include <atomic>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <tuple>

using namespace bs;

namespace
{
    constexpr int numIn = NeuralClassifier::numInputs;
    constexpr int numOut = NeuralClassifier::numOutputs;
    constexpr int notHit = NeuralClassifier::notHitIndex;
    using Labels = juce::uint32;   // bit c = familia c; bit notHit = no es un golpe

    Labels bit (DrumClass c)   { return 1u << (int) c; }
    constexpr Labels notHitBit = 1u << notHit;

    enum Source : juce::uint8 { Acoustic, Machines, Synthetic, NumSources };
    enum Split : juce::uint8 { Train, Val, Test };

    const char* sourceName (int s)  { return s == Acoustic ? "Bateria acustica real" : s == Machines ? "Cajas de ritmos y sintes" : "Sinteticos"; }

    /** Descriptores acusticos de un sample (para la ficha tecnica). */
    struct Desc
    {
        float duration = 0, centroid = 0, decay = 0, attack = 0, lowPeak = 0, flatness = 0, wire = 0, hiTon = 0;
    };

    struct SampleRef
    {
        juce::File file;
        Labels labels = 0;
        int variant = -1;          // -1 sin dato, 0 ninguna, >0 DrumVariant
        int origin = -1;           // -1 sin dato, 0 acustico, 1 electronico
        Source source = Machines;
        Split split = Train;
        juce::String machine, labelSource, catalogVariant, catalogOrigin, hint;
        bool trainable = true;     // etiqueta fiable (nombre, carpeta, dataset)
        bool unlabeled = false;    // sin pistas: candidato a autoetiquetado

        // Lo que se sabe del audio (rellenado al procesarlo)
        bool loaded = false;
        Desc desc;
        int example = -1;          // ejemplo suelto original (sin aumentos)
    };

    struct Example
    {
        std::array<float, numIn> x;
        NeuralClassifier::Scores rules;
        Labels labels;
        juce::int8 variant;        // -1 sin dato
        juce::int8 origin;         // -1 sin dato
        Source source;
        Split split;
        bool inLoop;
        bool pseudo;
        bool trainable;
        int sound;                 // sample de origen (-1 si son varios)
        int ref;                   // SampleRef del ejemplo suelto original (-1 en los demas)
        float weight;
    };

    struct Args
    {
        juce::File zenodo, catalog, out, refsOut, docs, root;
        int hidden1 = 160, hidden2 = 80, limit = 0;
        int epochs = 60, zenodoPerFolder = 700, threads = juce::jmax (1, (int) std::thread::hardware_concurrency()), seed = 1;
        bool pseudo = true;
        bool playedCymbals = true;   // loops con platos tocados (--platos-tocados 0: como antes)
        bool fineTune = false;       // --desde-integrada
    };

    Split splitFor (const juce::String& key, int salt)
    {
        const auto h = (juce::uint32) (key + juce::String (salt)).hashCode64();
        const int r = (int) (h % 100u);
        return r < 80 ? Train : r < 90 ? Val : Test;
    }

    DrumClass familyFromKey (const juce::String& s)
    {
        static const char* keys[numDrumClasses] = { "Kick", "Snare", "Clap", "Rim", "Tom", "ClosedHat", "OpenHat", "Ride", "Crash",
                                                    "Cowbell", "Conga", "Bongo", "Shaker", "Perc", "Tambourine", "Wood", "Timbale",
                                                    "Agogo", "Triangle", "Snap", "Scraper", "WorldDrum", "Fx" };
        for (int c = 0; c < numDrumClasses; ++c)
            if (s == keys[c])
                return (DrumClass) c;
        return DrumClass::Count;
    }

    int variantFromKey (const juce::String& s)
    {
        for (int v = 1; v < (int) DrumVariant::Count; ++v)
            if (s == getVariantInfo ((DrumVariant) v).key)
                return v;
        return 0;
    }

    bool familyHasVariants (int family)
    {
        for (int v = 1; v < (int) DrumVariant::Count; ++v)
            if ((int) getVariantInfo ((DrumVariant) v).family == family)
                return true;
        return false;
    }

    int singleFamily (Labels l)
    {
        if ((l & notHitBit) != 0 || l == 0 || (l & (l - 1)) != 0)
            return -1;
        return juce::findHighestSetBit (l);
    }

    //==============================================================================
    // Audio

    using Mono = std::vector<float>;

    Mono loadMono (juce::AudioFormatManager& fm, const juce::File& f, double targetRate, double maxSeconds, float* durationOut = nullptr)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0)
            return {};

        if (durationOut != nullptr)
            *durationOut = (float) ((double) reader->lengthInSamples / reader->sampleRate);

        const int n = (int) juce::jmin (reader->lengthInSamples, (juce::int64) (maxSeconds * reader->sampleRate) + 16);
        juce::AudioBuffer<float> buf ((int) reader->numChannels, n);
        reader->read (&buf, 0, n, 0, true, true);

        Mono mono ((size_t) n, 0.0f);
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            for (int i = 0; i < n; ++i)
                mono[(size_t) i] += buf.getSample (ch, i) / (float) buf.getNumChannels();

        if (std::abs (reader->sampleRate - targetRate) > 1.0)
        {
            const double ratio = reader->sampleRate / targetRate;
            Mono out ((size_t) ((double) n / ratio));
            juce::LagrangeInterpolator interp;
            interp.process (ratio, mono.data(), out.data(), (int) out.size());
            mono = std::move (out);
        }

        // Quitar el silencio del principio (el golpe empieza 1 ms despues)
        float peak = 0.0f;
        for (auto v : mono) peak = juce::jmax (peak, std::abs (v));
        if (peak < 1.0e-4f)
            return {};

        size_t first = 0;
        while (first < mono.size() && std::abs (mono[first]) < 0.03f * peak)
            ++first;
        const size_t pre = (size_t) (0.001 * targetRate);
        mono.erase (mono.begin(), mono.begin() + (std::ptrdiff_t) (first > pre ? first - pre : 0));

        for (auto& v : mono) v *= 0.8f / peak;
        return mono;
    }

    /** Caida hasta -25 dB (para separar hats abiertos de cerrados en el dataset acustico). */
    double decayTime (const Mono& m, double rate)
    {
        const int block = (int) (0.005 * rate);
        float peak = 0.0f;
        int peakBlock = 0, last = 0;
        std::vector<float> env;
        for (size_t i = 0; i + (size_t) block <= m.size(); i += (size_t) block)
        {
            double s = 0;
            for (int k = 0; k < block; ++k) s += m[i + (size_t) k] * m[i + (size_t) k];
            env.push_back ((float) std::sqrt (s / block));
        }
        for (int b = 0; b < (int) env.size(); ++b)
            if (env[(size_t) b] > peak) { peak = env[(size_t) b]; peakBlock = b; }
        for (int b = peakBlock; b < (int) env.size(); ++b)
            if (env[(size_t) b] > peak * 0.056f) last = b;
        return (last - peakBlock) * 0.005;
    }

    //==============================================================================
    // Aumentos: ganancia, EQ, afinacion y saturacion al azar

    Mono augment (const Mono& in, drumsynth::Rng& r, double rate)
    {
        Mono s = in;

        if (r.coin (0.3))
        {
            const double ratio = std::pow (2.0, r.uni (-2.5, 2.5) / 12.0);
            Mono out ((size_t) ((double) s.size() / ratio));
            juce::LagrangeInterpolator interp;
            interp.process (ratio, s.data(), out.data(), (int) out.size());
            s = std::move (out);
        }

        if (r.coin (0.6))
        {
            juce::IIRFilter lo, hi;
            lo.setCoefficients (juce::IIRCoefficients::makeLowShelf (rate, r.uni (80, 300), 0.7, (float) juce::Decibels::decibelsToGain (r.uni (-7, 7))));
            hi.setCoefficients (juce::IIRCoefficients::makeHighShelf (rate, r.uni (3000, 9000), 0.7, (float) juce::Decibels::decibelsToGain (r.uni (-8, 6))));
            lo.processSamples (s.data(), (int) s.size());
            hi.processSamples (s.data(), (int) s.size());
        }

        if (r.coin (0.2))
        {
            const float drive = (float) r.uni (1.5, 4.0);
            for (auto& v : s) v = std::tanh (drive * v) / std::tanh (drive);
        }

        const float gain = (float) juce::Decibels::decibelsToGain (r.uni (-14, 0));
        for (auto& v : s) v *= gain;
        return s;
    }

    //==============================================================================
    // Ejemplos

    struct Builder
    {
        double rate;
        HitClassifier classifier;
        std::vector<Example> out;

        explicit Builder (double r) : rate (r), classifier (r) {}

        Example& add (const HitFeatures& f, Labels labels, int variant, int origin, Source src, Split split, bool inLoop, int sound, bool trainable)
        {
            Example e;
            NeuralClassifier::makeInput (f, e.x.data());
            e.rules = classifier.classify (f).scores;
            e.labels = labels;
            e.variant = (juce::int8) variant;
            e.origin = (juce::int8) origin;
            e.source = src;
            e.split = split;
            e.inLoop = inLoop;
            e.pseudo = false;
            e.trainable = trainable;
            e.sound = sound;
            e.ref = -1;
            e.weight = 1.0f;
            out.push_back (e);
            return out.back();
        }

        HitFeatures isolatedFeatures (const Mono& s, drumsynth::Rng& r)
        {
            const auto pre = (size_t) (0.05 * rate);
            Mono buf (pre, 0.0f);
            for (auto& v : buf) v = 3.0e-4f * r.noise();
            buf.insert (buf.end(), s.begin(), s.begin() + (std::ptrdiff_t) juce::jmin (s.size(), (size_t) (1.2 * rate)));
            const auto start = (juce::int64) (pre - (size_t) (0.001 * rate));
            return classifier.extract (buf, start, (juce::int64) buf.size() - start, start);
        }

        void isolated (const Mono& s, Labels labels, int variant, int origin, Source src, Split split, drumsynth::Rng& r, int sound, bool trainable)
        {
            add (isolatedFeatures (s, r), labels, variant, origin, src, split, false, sound, trainable);
        }

        struct Hit { double at; int sound; float gain; };

        struct KitSound
        {
            const Mono* audio;
            Labels labels;
            int variant, origin, id;
        };

        /** Un loop de 2 compases con los sonidos dados, analizado como en el plugin.
            playedCymbals: el primer sonido del kit es un plato y se toca como en una bateria
            (ride a corcheas o negras, crash al empezar el compas); con un ride, el hat solo
            suena a veces en 2 y 4 (el pedal), como cuando se lleva el ritmo en el ride. */
        void loop (const std::vector<KitSound>& kit, Source src, Split split, drumsynth::Rng& r, bool playedCymbals = false)
        {
            const bool rideKit = playedCymbals && ! kit.empty() && (kit.front().labels & bit (DrumClass::Ride));
            const bool rideEighths = r.coin (0.7);
            const double bpm = r.uni (75, 175);
            const double spq = rate * 60.0 / bpm;
            const int bars = 2;
            const auto len = (size_t) (bars * 4 * spq);
            Mono mix (len, 0.0f);
            std::vector<Hit> hits;

            for (int k = 0; k < (int) kit.size(); ++k)
            {
                const auto labels = kit[(size_t) k].labels;
                // Patron segun el papel del sonido (kick a tiempo, caja en 2 y 4, hats a corcheas...)
                std::vector<double> steps;
                const bool isKick = labels & bit (DrumClass::Kick);
                const bool isBack = labels & (bit (DrumClass::Snare) | bit (DrumClass::Clap) | bit (DrumClass::Rim) | bit (DrumClass::Snap));
                const bool isHat = labels & (bit (DrumClass::ClosedHat) | bit (DrumClass::Shaker) | bit (DrumClass::Tambourine) | bit (DrumClass::Scraper));
                const bool isRide = labels & bit (DrumClass::Ride), isCrash = labels & bit (DrumClass::Crash);

                for (int bar = 0; bar < bars; ++bar)
                    for (int st = 0; st < 16; ++st)
                    {
                        double p = 0.08;
                        if (playedCymbals && k == 0 && isRide) p = (rideEighths ? st % 2 == 0 : st % 4 == 0) ? 0.9 : 0.04;
                        else if (playedCymbals && k == 0 && isCrash) p = st == 0 ? 0.85 : st == 8 ? 0.1 : 0.0;
                        else if (isKick) p = st % 4 == 0 ? 0.8 : st % 2 == 0 ? 0.2 : 0.08;
                        else if (isBack) p = (st == 4 || st == 12) ? 0.9 : st % 2 == 1 ? 0.08 : 0.05;
                        else if (isHat && rideKit) p = (st == 4 || st == 12) ? 0.5 : 0.0;
                        else if (isHat) p = st % 2 == 0 ? 0.8 : 0.35;
                        if (r.coin (p))
                            steps.push_back (bar * 4.0 + st * 0.25);
                    }

                for (double q : steps)
                    hits.push_back ({ q * spq + r.uni (-0.003, 0.003) * rate, k, (float) r.uni (0.45, 1.0) });
            }

            if (hits.empty())
                return;

            for (const auto& h : hits)
            {
                const auto& s = *kit[(size_t) h.sound].audio;
                const auto start = (size_t) juce::jmax (0.0, h.at);
                for (size_t i = 0; i < s.size() && start + i < len; ++i)
                    mix[start + i] += h.gain * s[i];
            }

            float peak = 0.0f;
            for (auto v : mix) peak = juce::jmax (peak, std::abs (v));
            if (peak <= 0.0f)
                return;
            for (auto& v : mix) v = v * 0.9f / peak + 2.0e-4f * r.noise();

            const auto onsets = OnsetDetector::detect (mix, rate, (float) r.uni (0.4, 0.7));

            for (size_t i = 0; i < onsets.size(); ++i)
            {
                const auto start = onsets[i];
                const auto end = i + 1 < onsets.size() ? onsets[i + 1] : (juce::int64) len;
                if (end - start < 32)
                    continue;

                Labels labels = 0;
                std::set<int> members;
                for (const auto& h : hits)
                    if (std::abs (h.at - (double) start) < 0.012 * rate)
                    {
                        labels |= kit[(size_t) h.sound].labels;
                        members.insert (h.sound);
                    }

                // Detectado donde no empieza ningun golpe: eco, cola o doble disparo.
                // Lejos de todo golpe (mas de 25 ms) es seguro que es falso.
                if (labels == 0)
                {
                    bool nearAny = false;
                    for (const auto& h : hits)
                        nearAny = nearAny || std::abs (h.at - (double) start) < 0.025 * rate;
                    if (nearAny)
                        continue;
                    labels = notHitBit;
                }

                int variant = -1, origin = -1, sound = -1;
                if (members.size() == 1)
                {
                    const auto& k = kit[(size_t) *members.begin()];
                    variant = k.variant;
                    origin = k.origin;
                    sound = k.id;
                }

                const auto since = start - (i > 0 ? onsets[i - 1] : (juce::int64) 0);
                add (classifier.extract (mix, start, end - start, since), labels, variant, origin, src, split, true, sound, true);
            }
        }
    };

    //==============================================================================
    // Red

    struct Net
    {
        std::vector<int> sizes;
        std::vector<std::vector<float>> W, B;

        void init (std::vector<int> s, juce::Random& rng)
        {
            sizes = std::move (s);
            W.clear(); B.clear();
            for (size_t l = 0; l + 1 < sizes.size(); ++l)
            {
                const int in = sizes[l], out = sizes[l + 1];
                const float scale = std::sqrt (2.0f / (float) in);
                W.emplace_back ((size_t) in * (size_t) out);
                for (auto& w : W.back()) w = (rng.nextFloat() * 2.0f - 1.0f) * scale * 1.7f;
                B.emplace_back ((size_t) out, 0.0f);
            }
        }

        int layers() const { return (int) W.size(); }
    };

    struct Grad
    {
        std::vector<std::vector<float>> W, B;
        double loss = 0.0;

        explicit Grad (const Net& n)
        {
            for (int l = 0; l < n.layers(); ++l)
            {
                W.emplace_back (n.W[(size_t) l].size(), 0.0f);
                B.emplace_back (n.B[(size_t) l].size(), 0.0f);
            }
        }

        void clear()
        {
            for (auto& w : W) std::fill (w.begin(), w.end(), 0.0f);
            for (auto& b : B) std::fill (b.begin(), b.end(), 0.0f);
            loss = 0.0;
        }
    };

    void forward (const Net& n, const float* x, std::vector<std::vector<float>>& acts, float dropout, juce::Random* rng,
                  std::vector<std::vector<float>>* masks)
    {
        acts.resize ((size_t) n.layers() + 1);
        acts[0].assign (x, x + n.sizes[0]);
        if (masks != nullptr) masks->resize ((size_t) n.layers());

        for (int l = 0; l < n.layers(); ++l)
        {
            const int in = n.sizes[(size_t) l], out = n.sizes[(size_t) l + 1];
            auto& a = acts[(size_t) l + 1];
            a.assign ((size_t) out, 0.0f);
            const bool last = l == n.layers() - 1;

            for (int o = 0; o < out; ++o)
            {
                float s = n.B[(size_t) l][(size_t) o];
                const float* row = n.W[(size_t) l].data() + (size_t) o * (size_t) in;
                const float* prev = acts[(size_t) l].data();
                for (int i = 0; i < in; ++i)
                    s += row[i] * prev[i];
                a[(size_t) o] = last ? 1.0f / (1.0f + std::exp (-s)) : (s > 0.0f ? s : 0.01f * s);
            }

            if (! last && dropout > 0.0f && rng != nullptr && masks != nullptr)
            {
                auto& m = (*masks)[(size_t) l];
                m.assign ((size_t) out, 1.0f);
                for (int o = 0; o < out; ++o)
                    if (rng->nextFloat() < dropout) { m[(size_t) o] = 0.0f; a[(size_t) o] = 0.0f; }
                    else { m[(size_t) o] = 1.0f / (1.0f - dropout); a[(size_t) o] *= m[(size_t) o]; }
            }
        }
    }

    /** Retropropagacion con mascara: las salidas sin dato (mask = 0) no aportan. */
    void backward (const Net& n, const std::vector<std::vector<float>>& acts, const std::vector<std::vector<float>>* masks,
                   const float* target, const float* mask, const float* posWeight, float weight, Grad& g)
    {
        const int L = n.layers();
        std::vector<float> delta (acts[(size_t) L].size(), 0.0f);

        for (size_t c = 0; c < delta.size(); ++c)
        {
            if (mask[c] <= 0.0f)
                continue;
            const float p = juce::jlimit (1.0e-6f, 1.0f - 1.0e-6f, acts[(size_t) L][c]);
            const float t = target[c];
            const float w = weight * (t > 0.5f ? posWeight[c] : 1.0f);
            g.loss += -w * (t * std::log (p) + (1.0f - t) * std::log (1.0f - p));
            delta[c] = w * (p - t);
        }

        for (int l = L - 1; l >= 0; --l)
        {
            const int in = n.sizes[(size_t) l], out = n.sizes[(size_t) l + 1];
            const auto& prev = acts[(size_t) l];
            auto& gw = g.W[(size_t) l];
            auto& gb = g.B[(size_t) l];

            for (int o = 0; o < out; ++o)
            {
                const float d = delta[(size_t) o];
                if (d == 0.0f) continue;
                gb[(size_t) o] += d;
                float* row = gw.data() + (size_t) o * (size_t) in;
                for (int i = 0; i < in; ++i)
                    row[i] += d * prev[(size_t) i];
            }

            if (l == 0)
                break;

            std::vector<float> next ((size_t) in, 0.0f);
            for (int o = 0; o < out; ++o)
            {
                const float d = delta[(size_t) o];
                if (d == 0.0f) continue;
                const float* row = n.W[(size_t) l].data() + (size_t) o * (size_t) in;
                for (int i = 0; i < in; ++i)
                    next[(size_t) i] += d * row[i];
            }

            for (int i = 0; i < in; ++i)
            {
                const float a = prev[(size_t) i];
                float dv = next[(size_t) i] * (a > 0.0f ? 1.0f : a < 0.0f ? 0.01f : 0.0f);
                if (masks != nullptr && ! (*masks)[(size_t) l - 1].empty())
                    dv *= (*masks)[(size_t) l - 1][(size_t) i] > 0.0f ? 1.0f : 0.0f;
                next[(size_t) i] = dv;
            }
            delta = std::move (next);
        }
    }

    /** Objetivos y mascara de las salidas para un ejemplo. */
    void makeTargets (const Example& e, float* target, float* mask)
    {
        for (int o = 0; o < numOut; ++o) { target[o] = 0.0f; mask[o] = 0.0f; }

        for (int c = 0; c <= notHit; ++c)
        {
            mask[c] = 1.0f;
            target[c] = (float) ((e.labels >> c) & 1u);
        }

        const int fam = singleFamily (e.labels);
        if (fam >= 0 && e.variant >= 0)
            for (int v = 1; v < (int) DrumVariant::Count; ++v)
                if ((int) getVariantInfo ((DrumVariant) v).family == fam)
                {
                    mask[NeuralClassifier::variantBase + v - 1] = 1.0f;
                    target[NeuralClassifier::variantBase + v - 1] = e.variant == v ? 1.0f : 0.0f;
                }

        if ((e.labels & notHitBit) == 0 && e.origin >= 0)
        {
            mask[NeuralClassifier::originIndex] = 1.0f;
            target[NeuralClassifier::originIndex] = (float) e.origin;
        }
    }

    NeuralClassifier::Model toModel (const Net& n, const std::vector<float>& mean, const std::vector<float>& scale, float ruleWeight)
    {
        NeuralClassifier::Model m;
        m.sizes = n.sizes;
        m.weights = n.W;
        m.biases = n.B;
        m.mean = mean;
        m.scale = scale;
        m.ruleWeight = ruleWeight;
        return m;
    }

    //==============================================================================
    // Evaluacion: acierto si la familia elegida esta entre las que suenan

    int argmax (const NeuralClassifier::Scores& s)
    {
        return (int) std::distance (s.begin(), std::max_element (s.begin(), s.end()));
    }

    /** Familia de referencia de un golpe: la mas especifica (para ver cada una por separado). */
    int refFamily (Labels labels)
    {
        int ref = -1;
        for (int c = 0; c < numDrumClasses; ++c)
            if (labels & (1u << c)) { ref = c; if (c != (int) DrumClass::Kick && c != (int) DrumClass::ClosedHat) break; }
        return ref;
    }

    struct Eval
    {
        std::array<int, numDrumClasses> total {}, correct {};
        int all = 0, ok = 0;

        void add (Labels labels, int chosen)
        {
            const int ref = refFamily (labels);
            if (ref < 0) return;
            const bool hit = (labels >> chosen) & 1u;
            ++total[(size_t) ref];
            correct[(size_t) ref] += hit ? 1 : 0;
            ++all;
            ok += hit ? 1 : 0;
        }

        float accuracy() const { return all > 0 ? (float) ok / (float) all : 0.0f; }
        float of (int c) const  { return total[(size_t) c] > 0 ? (float) correct[(size_t) c] / (float) total[(size_t) c] : -1.0f; }

        float balanced() const
        {
            float s = 0.0f; int n = 0;
            for (int c = 0; c < numDrumClasses; ++c)
                if (total[(size_t) c] >= 10) { s += of (c); ++n; }
            return n > 0 ? s / (float) n : 0.0f;
        }
    };

    enum class Method { Rules, Net, Fused };

    /** Una red y como se usa (mezcla con reglas y con las referencias). */
    struct Predictor
    {
        NeuralClassifier::Model model;
        float knnWeight = 0.0f;
        const std::vector<std::vector<float>>* refEmb = nullptr;   // huellas normalizadas
        const std::vector<Labels>* refLabels = nullptr;

        NeuralClassifier::Scores knnVote (const std::vector<float>& emb) const
        {
            NeuralClassifier::Scores vote {};
            if (refEmb == nullptr || refEmb->empty() || emb.empty())
                return vote;

            std::vector<float> q = emb;
            float n = 0.0f;
            for (auto v : q) n += v * v;
            n = std::sqrt (juce::jmax (1.0e-12f, n));
            for (auto& v : q) v /= n;

            std::array<std::pair<float, int>, 5> best;
            best.fill ({ -2.0f, -1 });
            for (size_t r = 0; r < refEmb->size(); ++r)
            {
                const auto& e = (*refEmb)[r];
                float s = 0.0f;
                for (size_t k = 0; k < q.size(); ++k) s += q[k] * e[k];
                if (s > best.back().first)
                {
                    best.back() = { s, (int) r };
                    std::sort (best.begin(), best.end(), [] (auto& a, auto& b) { return a.first > b.first; });
                }
            }

            float total = 0.0f;
            for (const auto& [s, r] : best)
            {
                if (r < 0) continue;
                const float w = std::exp (8.0f * (s - 1.0f));
                for (int c = 0; c < numDrumClasses; ++c)
                    if (((*refLabels)[(size_t) r] >> c) & 1u)
                        vote[(size_t) c] += w;
                total += w;
            }
            if (total > 0.0f)
                for (auto& v : vote) v /= total;
            return vote;
        }

        NeuralClassifier::Scores classes (const Example& e, Method m) const
        {
            if (m == Method::Rules)
                return e.rules;
            const auto out = NeuralClassifier::runFull (model, e.x.data());
            if (m == Method::Net)
                return out.classes;
            auto s = NeuralClassifier::fuse (out.classes, e.rules, model.ruleWeight);
            if (knnWeight > 0.0f)
            {
                const auto v = knnVote (out.embedding);
                for (size_t c = 0; c < s.size(); ++c)
                    s[c] = (1.0f - knnWeight) * s[c] + knnWeight * v[c];
            }
            return s;
        }

        int choose (const Example& e, Method m) const   { return argmax (classes (e, m)); }
    };

    template <typename Filter>
    Eval evaluate (const std::vector<Example>& data, Split split, Method m, const Predictor& p, Filter&& filter, int maxCount = 0)
    {
        Eval ev;
        int n = 0;
        for (const auto& e : data)
        {
            if (e.split != split || ! e.trainable || (e.labels & notHitBit) != 0 || ! filter (e))
                continue;
            ev.add (e.labels, p.choose (e, m));
            if (maxCount > 0 && ++n >= maxCount)
                break;
        }
        return ev;
    }

    Eval evaluate (const std::vector<Example>& data, Split split, Method m, const Predictor& p)
    {
        return evaluate (data, split, m, p, [] (const Example&) { return true; });
    }

    //==============================================================================
    void writeModel (const juce::File& file, const NeuralClassifier::Model& m, float knnWeight, const juce::String& summary)
    {
        juce::String s;
        s << "// Generado por tools/TrainClassifier.cpp. No editar a mano.\n";
        for (auto& line : juce::StringArray::fromLines (summary))
            s << "// " << line << "\n";

        auto writeArray = [&s] (const char* name, const std::vector<float>& v)
        {
            s << "constexpr float " << name << "[] = {";
            for (size_t i = 0; i < v.size(); ++i)
                s << (i % 8 == 0 ? "\n    " : " ") << juce::String (v[i], 8) << "f,";
            s << "\n};\n";
        };

        s << "constexpr int modelLayers = " << (int) m.sizes.size() - 1 << ";\n";
        s << "constexpr int modelSizes[] = {";
        for (size_t i = 0; i < m.sizes.size(); ++i) s << (i ? ", " : " ") << m.sizes[i];
        s << " };\n";
        writeArray ("modelMean", m.mean);
        writeArray ("modelScale", m.scale);
        std::vector<float> w, b;
        for (auto& l : m.weights) w.insert (w.end(), l.begin(), l.end());
        for (auto& l : m.biases) b.insert (b.end(), l.begin(), l.end());
        writeArray ("modelWeights", w);
        writeArray ("modelBiases", b);
        s << "constexpr float modelRuleWeight = " << juce::String (m.ruleWeight, 3) << "f;\n";
        s << "constexpr float modelKnnWeight = " << juce::String (knnWeight, 3) << "f;\n";

        file.getParentDirectory().createDirectory();
        file.replaceWithText (s);
    }

    /** Biblioteca de referencias para el plugin (formato BSRF). */
    void writeReferences (const juce::File& file, const std::vector<SampleRef>& refs, const std::vector<int>& chosen,
                          const std::vector<std::vector<float>>& emb, const std::vector<int>& variants, const std::vector<float>& electronic)
    {
        juce::StringArray machines;
        for (int i : chosen)
            machines.addIfNotAlreadyThere (refs[(size_t) i].machine);

        file.getParentDirectory().createDirectory();
        file.deleteFile();
        juce::FileOutputStream out (file);
        const int dims = emb.empty() ? 0 : (int) emb.front().size();
        out.write ("BSRF", 4);
        out.writeInt (1);
        out.writeInt (dims);
        out.writeInt (machines.size());
        for (auto& m : machines)
            out.writeString (m);
        out.writeInt ((int) chosen.size());
        for (size_t k = 0; k < chosen.size(); ++k)
        {
            const auto& r = refs[(size_t) chosen[k]];
            out.writeByte ((char) singleFamily (r.labels));
            out.writeByte ((char) juce::jmax (0, variants[k]));
            out.writeByte ((char) juce::jlimit (0, 255, (int) std::lround (electronic[k] * 255.0f)));
            out.writeShort ((short) machines.indexOf (r.machine));
            out.writeString (r.file.getFileNameWithoutExtension());
            for (int d = 0; d < dims; ++d)
                out.writeByte ((char) juce::jlimit (-127, 127, (int) std::lround (emb[k][(size_t) d] * 127.0f)));
        }
    }

    //==============================================================================
    // Textos de la ficha tecnica

    const char* familyDescription (DrumClass c)
    {
        switch (c)
        {
            case DrumClass::Kick:       return "Bombo. Energia concentrada por debajo de 150 Hz, ataque con click de 1-5 kHz y caida del tono (pitch drop) en los primeros 40 ms. Los 808 tienen cola larga y casi sinusoidal.";
            case DrumClass::Snare:      return "Caja. Cuerpo de 150-300 Hz mas ruido del bordon de 2-10 kHz que sigue sonando cuando el cuerpo ya cayo. Las electronicas suelen ser tono + ruido filtrado.";
            case DrumClass::Clap:       return "Palmas. Varias rafagas de ruido de 1-4 kHz separadas 8-15 ms y una cola de reverberacion; sin cuerpo grave.";
            case DrumClass::Rim:        return "Rimshot / side stick. Golpe muy corto y seco, con parciales de 400-1000 Hz y click agudo.";
            case DrumClass::Tom:        return "Tom. Tono definido de 70-250 Hz con caida lenta y poco ruido; los electronicos (Simmons, 808) tienen barrido de tono marcado.";
            case DrumClass::ClosedHat:  return "Hi-hat cerrado (o de pedal). Ruido metalico por encima de 5 kHz, muy corto (menos de 120 ms).";
            case DrumClass::OpenHat:    return "Hi-hat abierto. Como el cerrado pero con cola de 200-800 ms; se corta con el cerrado.";
            case DrumClass::Ride:       return "Ride. Parciales metalicos tonales de 2-6 kHz (pico claro sobre el ruido) y cola larga; la campana suena mas tonal.";
            case DrumClass::Crash:      return "Crash, china, splash y gong. Ruido ancho y brillante con cola muy larga; el china es mas sucio y el gong mas grave.";
            case DrumClass::Cowbell:    return "Cencerro. Dos parciales fuertes (por ejemplo 540 y 800 Hz) y caida corta; muy tonal.";
            case DrumClass::Conga:      return "Conga / tumbadora. Tono de 180-380 Hz con algo de slap; mas grave y largo que el bongo.";
            case DrumClass::Bongo:      return "Bongo. Tono agudo de 380-700 Hz, caida rapida.";
            case DrumClass::Shaker:     return "Shaker, maracas, cabasa. Ruido agudo con ataque suave (no instantaneo) y duracion corta.";
            case DrumClass::Perc:       return "Otras percusiones: silbato, cuica, vibraslap, campanas y sonidos de percusion sin familia clara.";
            case DrumClass::Tambourine: return "Pandereta, pandeiro, riq, cascabeles. Sonajas metalicas agudas que tintinean varias veces; a veces con parche.";
            case DrumClass::Wood:       return "Claves, bloque de madera, castanuelas, baquetas. Click de madera muy corto y tonal (1-3 kHz) sin cola.";
            case DrumClass::Timbale:    return "Timbal (paila). Parche metalico agudo y brillante con mucho armonico; mas agudo que un tom.";
            case DrumClass::Agogo:      return "Agogo. Campana doble afinada (alta / baja), tonal y con algo de cola.";
            case DrumClass::Triangle:   return "Triangulo. Tono muy agudo y puro con cola larga (abierto) o corta (apagado).";
            case DrumClass::Snap:       return "Chasquido de dedos. Click corto de 1-3 kHz, un solo golpe (las palmas tienen varias rafagas).";
            case DrumClass::Scraper:    return "Guiro / guira. Serie rapida de pequenos golpes de ruido (raspado), larga o corta.";
            case DrumClass::WorldDrum:  return "Tambores del mundo: tabla (baya con glissando), djembe, surdo, taiko, timpani, udu, darbuka, cajon...";
            case DrumClass::Fx:         return "Efectos percusivos: zap / laser (barrido de tono rapido), ruido, click de metronomo, scratch y golpes procesados.";
            case DrumClass::Count:      break;
        }
        return "";
    }

    juce::String fmt (float v, int decimals = 0)   { return juce::String (v, decimals); }

    struct Quantiles { float p25 = 0, p50 = 0, p75 = 0; };

    Quantiles quantiles (std::vector<float> v)
    {
        if (v.empty()) return {};
        std::sort (v.begin(), v.end());
        auto at = [&v] (float p) { return v[(size_t) juce::jlimit (0, (int) v.size() - 1, (int) (p * (float) (v.size() - 1)))]; };
        return { at (0.25f), at (0.5f), at (0.75f) };
    }

    juce::String range (const Quantiles& q, int decimals = 0)
    {
        return fmt (q.p50, decimals) + " (" + fmt (q.p25, decimals) + "-" + fmt (q.p75, decimals) + ")";
    }
}

//==============================================================================
int main (int argc, char** argv)
{
    Args args;
    for (int i = 1; i < argc; ++i)
    {
        const juce::String k (argv[i]), v (i + 1 < argc ? argv[i + 1] : "");
        if (k == "--zenodo") { args.zenodo = juce::File (v); ++i; }
        else if (k == "--catalog") { args.catalog = juce::File (v); ++i; }
        else if (k == "--out") { args.out = juce::File (v); ++i; }
        else if (k == "--refs") { args.refsOut = juce::File (v); ++i; }
        else if (k == "--docs") { args.docs = juce::File (v); ++i; }
        else if (k == "--root") { args.root = juce::File (v); ++i; }
        else if (k == "--epochs") { args.epochs = v.getIntValue(); ++i; }
        else if (k == "--zenodo-per-folder") { args.zenodoPerFolder = v.getIntValue(); ++i; }
        else if (k == "--threads") { args.threads = juce::jmax (1, v.getIntValue()); ++i; }
        else if (k == "--seed") { args.seed = v.getIntValue(); ++i; }
        else if (k == "--limit") { args.limit = v.getIntValue(); ++i; }
        else if (k == "--no-pseudo") args.pseudo = false;
        else if (k == "--platos-tocados") { args.playedCymbals = v != "0"; ++i; }
        else if (k == "--desde-integrada") args.fineTune = true;
        else if (k == "--hidden") { args.hidden1 = v.upToFirstOccurrenceOf (",", false, false).getIntValue(); args.hidden2 = v.fromFirstOccurrenceOf (",", false, false).getIntValue(); ++i; }
    }

    if (args.out == juce::File())
    {
        std::cout << "Uso: BeatShufflerTrain --zenodo <carpeta> --catalog <catalog.csv> --out <ClassifierModel.inc> [--refs f] [--docs carpeta]\n";
        return 1;
    }

    const double rate = 48000.0;

    // --- 1. Lista de samples -------------------------------------------------------
    std::vector<SampleRef> refs;

    if (args.zenodo.isDirectory())
    {
        const std::map<juce::String, DrumClass> codes = {
            { "kd", DrumClass::Kick }, { "sd", DrumClass::Snare }, { "hh", DrumClass::ClosedHat }, { "cy", DrumClass::Ride },
            { "cr", DrumClass::Crash }, { "ft", DrumClass::Tom }, { "mt", DrumClass::Tom }, { "ht", DrumClass::Tom } };

        for (const auto& dir : args.zenodo.findChildFiles (juce::File::findDirectories, false))
        {
            Labels labels = 0;
            for (auto& code : juce::StringArray::fromTokens (dir.getFileName(), "+", ""))
                if (auto it = codes.find (code); it != codes.end())
                    labels |= bit (it->second);
            if (labels == 0)
                continue;

            auto files = dir.findChildFiles (juce::File::findFiles, false, "*.wav");
            files.sort();
            juce::Random pick (dir.getFileName().hashCode64());
            for (int i = files.size() - 1; i > 0; --i)
                files.swap (i, pick.nextInt (i + 1));
            for (int i = 0; i < files.size() && i < args.zenodoPerFolder; ++i)
            {
                SampleRef r;
                r.file = files[i];
                r.labels = labels;
                r.variant = singleFamily (labels) >= 0 ? 0 : -1;
                r.origin = 0;
                r.source = Acoustic;
                r.split = splitFor (files[i].getFileName(), args.seed);
                r.machine = "Bateria acustica (Zenodo)";
                r.labelSource = "dataset";
                refs.push_back (r);
            }
        }
    }

    if (args.catalog.existsAsFile())
    {
        juce::StringArray lines;
        args.catalog.readLines (lines);
        for (int li = 1; li < lines.size(); ++li)
        {
            auto p = juce::StringArray::fromTokens (lines[li], ";", "");
            if (p.size() < 7)
                continue;
            SampleRef r;
            r.file = juce::File (p[0]);
            r.machine = p[5];
            r.labelSource = p[4];
            r.catalogVariant = p[2];
            r.catalogOrigin = p[3];
            r.hint = p[6];
            r.source = Machines;
            // Separado por maquina: las de prueba no se han visto al entrenar.
            r.split = splitFor (r.machine, args.seed);

            const auto fam = familyFromKey (p[1]);
            if (fam != DrumClass::Count)
            {
                r.labels = bit (fam);
                int v = variantFromKey (p[2]);
                if (fam == DrumClass::Kick && r.machine.contains ("808"))
                    v = (int) DrumVariant::Kick808;
                r.variant = familyHasVariants ((int) fam) ? v : 0;
                r.origin = p[3] == "Acoustic" ? 0 : p[3] == "Electronic" ? 1 : -1;
            }
            else
            {
                r.trainable = false;
                r.unlabeled = r.labelSource == "sin-pistas";
            }
            refs.push_back (r);
        }
    }

    if (args.limit > 0 && (int) refs.size() > args.limit)
    {
        juce::Random pick (args.seed);
        for (int i = (int) refs.size() - 1; i > 0; --i)
            std::swap (refs[(size_t) i], refs[(size_t) pick.nextInt (i + 1)]);
        refs.resize ((size_t) args.limit);
    }

    // Orden: mismos origen y conjunto juntos (los loops se hacen con vecinos)
    {
        juce::Random shuffle (args.seed);
        for (int i = (int) refs.size() - 1; i > 0; --i)
            std::swap (refs[(size_t) i], refs[(size_t) shuffle.nextInt (i + 1)]);
        std::stable_sort (refs.begin(), refs.end(), [] (const SampleRef& a, const SampleRef& b)
                          { return std::tie (a.source, a.split) < std::tie (b.source, b.split); });
    }

    int trainableRefs = 0, unlabeledRefs = 0;
    for (const auto& r : refs) { trainableRefs += r.trainable ? 1 : 0; unlabeledRefs += r.unlabeled ? 1 : 0; }
    std::cout << "Samples: " << refs.size() << " (" << trainableRefs << " con etiqueta, " << unlabeledRefs << " sin nombre util)" << std::endl;

    // --- 2. Ejemplos (sueltos y en loops), en paralelo --------------------------------
    // Cada trozo de samples (y cada tanda de sinteticos) lleva su semilla y guarda sus
    // ejemplos aparte; se juntan en orden al final: el resultado no depende de los hilos.
    std::vector<Example> data;
    std::atomic<int> nextChunk { 0 }, nextSynth { 0 }, done { 0 }, openHats { 0 }, closedHats { 0 };
    constexpr int chunkSize = 48, synthJobs = 16;
    const int numChunks = ((int) refs.size() + chunkSize - 1) / chunkSize;
    std::vector<std::vector<Example>> chunkData ((size_t) numChunks), synthData ((size_t) synthJobs);

    auto worker = [&]
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        Builder builder (rate);

        for (int chunk = nextChunk++; chunk < numChunks; chunk = nextChunk++)
        {
            drumsynth::Rng rng (args.seed * 1000 + chunk);
            struct Sound { Mono audio; int ref; };
            std::vector<Sound> sounds;

            for (int i = chunk * chunkSize; i < juce::jmin ((int) refs.size(), (chunk + 1) * chunkSize); ++i)
            {
                auto& ref = refs[(size_t) i];
                float duration = 0.0f;
                auto mono = loadMono (fm, ref.file, rate, 1.5, &duration);
                if (mono.size() < 64)
                    continue;

                if (ref.source == Acoustic && (ref.labels & bit (DrumClass::ClosedHat)))
                {
                    // El dataset no distingue hat abierto y cerrado: se decide por la caida.
                    if (decayTime (mono, rate) > 0.25 && ref.labels == bit (DrumClass::ClosedHat))
                    {
                        ref.labels = bit (DrumClass::OpenHat);
                        ++openHats;
                    }
                    else
                        ++closedHats;
                }

                // Ejemplo original (para el catalogo, la ficha y las referencias)
                const auto f = builder.isolatedFeatures (mono, rng);
                auto& e = builder.add (f, ref.labels, ref.variant, ref.origin, ref.source, ref.split, false, i, ref.trainable);
                e.ref = i;
                ref.loaded = true;
                ref.desc = { duration, f.centroidHz, f.decaySec, f.attackSec, f.lowPeakHz, f.flatness, f.wireNoise, f.hiTonality };

                if (ref.unlabeled)
                {
                    // Copia aumentada por si luego se autoetiqueta
                    auto& a = builder.add (builder.isolatedFeatures (augment (mono, rng, rate), rng), 0, -1, -1, ref.source, ref.split, false, i, false);
                    a.ref = -2 - i;   // marca: aumento del sample sin etiqueta i
                    continue;
                }

                if (! ref.trainable)
                    continue;

                builder.isolated (augment (mono, rng, rate), ref.labels, ref.variant, ref.origin, ref.source, ref.split, rng, i, true);
                sounds.push_back ({ std::move (mono), i });
            }

            // Loops con kits de este trozo (sonidos del mismo origen y conjunto)
            if (sounds.size() >= 3)
                for (int l = 0; l < (int) sounds.size() / 2; ++l)
                {
                    const auto& first = refs[(size_t) sounds[(size_t) rng.r.nextInt ((int) sounds.size())].ref];
                    std::vector<const Sound*> same;
                    for (const auto& s : sounds)
                        if (refs[(size_t) s.ref].source == first.source && refs[(size_t) s.ref].split == first.split)
                            same.push_back (&s);
                    if (same.size() < 3)
                        continue;

                    std::vector<Mono> augmented;
                    std::vector<Builder::KitSound> kit;
                    const int k = 3 + rng.r.nextInt (5);
                    augmented.reserve ((size_t) k);
                    for (int j = 0; j < k; ++j)
                    {
                        const auto& s = *same[(size_t) rng.r.nextInt ((int) same.size())];
                        const auto& r = refs[(size_t) s.ref];
                        augmented.push_back (rng.coin (0.5) ? augment (s.audio, rng, rate) : s.audio);
                        kit.push_back ({ &augmented.back(), r.labels, r.variant, r.origin, s.ref });
                    }
                    builder.loop (kit, first.source, first.split, rng);
                }

            // Platos tocados: la mitad de los platos del trozo, con un kick, una caja y (casi
            // siempre) un hat del mismo origen y conjunto.
            if (args.playedCymbals && sounds.size() >= 3)
                for (const auto& c : sounds)
                {
                    const auto& cr = refs[(size_t) c.ref];
                    if ((cr.labels != bit (DrumClass::Ride) && cr.labels != bit (DrumClass::Crash)) || ! rng.coin (0.5))
                        continue;
                    std::vector<Mono> augmented;
                    std::vector<Builder::KitSound> kit;
                    augmented.reserve (4);
                    augmented.push_back (rng.coin (0.5) ? augment (c.audio, rng, rate) : c.audio);
                    kit.push_back ({ &augmented.back(), cr.labels, cr.variant, cr.origin, c.ref });
                    for (auto role : { DrumClass::Kick, DrumClass::Snare, DrumClass::ClosedHat })
                    {
                        std::vector<const Sound*> pool;
                        for (const auto& o : sounds)
                            if (refs[(size_t) o.ref].labels == bit (role) && refs[(size_t) o.ref].source == cr.source && refs[(size_t) o.ref].split == cr.split)
                                pool.push_back (&o);
                        if (pool.empty() || (role == DrumClass::ClosedHat && rng.coin (0.2)))
                            continue;
                        const auto& o = *pool[(size_t) rng.r.nextInt ((int) pool.size())];
                        const auto& r = refs[(size_t) o.ref];
                        augmented.push_back (rng.coin (0.5) ? augment (o.audio, rng, rate) : o.audio);
                        kit.push_back ({ &augmented.back(), r.labels, r.variant, r.origin, o.ref });
                    }
                    builder.loop (kit, cr.source, cr.split, rng, true);
                }

            chunkData[(size_t) chunk] = std::move (builder.out);
            builder.out.clear();

            const int d = ++done;
            if (d % 100 == 0)
                std::cout << "  trozos " << d << " / " << numChunks << std::endl;
        }

        // Sinteticos (los mismos generadores del banco de pruebas): todos electronicos
        const DrumClass synthClasses[] = { DrumClass::Kick, DrumClass::Snare, DrumClass::Clap, DrumClass::Rim, DrumClass::Tom,
                                           DrumClass::ClosedHat, DrumClass::OpenHat, DrumClass::Ride, DrumClass::Crash,
                                           DrumClass::Cowbell, DrumClass::Conga, DrumClass::Bongo, DrumClass::Shaker };
        for (int id = nextSynth++; id < synthJobs; id = nextSynth++)
        {
            drumsynth::Rng synthRng (777 + id);
            for (int n = 0; n < 60; ++n)
            {
                const Split split = n % 10 == 8 ? Val : n % 10 == 9 ? Test : Train;
                std::vector<Mono> kitSounds;
                std::vector<Builder::KitSound> kit;
                kitSounds.reserve (std::size (synthClasses));
                for (auto c : synthClasses)
                {
                    auto s = drumsynth::synth (c, synthRng);
                    const int sid = 10000000 + id * 100000 + n * 20 + (int) c;
                    const int variant = familyHasVariants ((int) c) ? 0 : 0;
                    builder.isolated (s, bit (c), variant, 1, Synthetic, split, synthRng, sid, true);
                    if (synthRng.coin (0.6))
                    {
                        kitSounds.push_back (std::move (s));
                        kit.push_back ({ &kitSounds.back(), bit (c), variant, 1, sid });
                    }
                }
                builder.loop (kit, Synthetic, split, synthRng);
            }
            synthData[(size_t) id] = std::move (builder.out);
            builder.out.clear();
        }
    };

    {
        std::vector<std::thread> pool;
        for (int t = 0; t < args.threads; ++t)
            pool.emplace_back (worker);
        for (auto& t : pool)
            t.join();
    }
    for (auto* part : { &chunkData, &synthData })
        for (auto& v : *part)
            data.insert (data.end(), v.begin(), v.end());

    // Indices de los ejemplos originales de cada sample
    for (size_t i = 0; i < data.size(); ++i)
        if (data[i].ref >= 0)
            refs[(size_t) data[i].ref].example = (int) i;

    int notHits = 0;
    for (const auto& e : data) notHits += (e.labels & notHitBit) ? 1 : 0;
    std::cout << "Ejemplos: " << data.size() << "  (golpes falsos de los loops: " << notHits << "; hats acusticos: "
              << closedHats.load() << " cerrados, " << openHats.load() << " abiertos)" << std::endl;

    // --- 3. Normalizacion ------------------------------------------------------------
    std::vector<float> mean ((size_t) numIn, 0.0f), scale ((size_t) numIn, 1.0f);
    {
        std::vector<double> s ((size_t) numIn, 0.0), s2 ((size_t) numIn, 0.0);
        int n = 0;
        for (const auto& e : data)
            if (e.split == Train && e.trainable)
            {
                for (int i = 0; i < numIn; ++i) { s[(size_t) i] += e.x[(size_t) i]; s2[(size_t) i] += (double) e.x[(size_t) i] * e.x[(size_t) i]; }
                ++n;
            }
        for (int i = 0; i < numIn; ++i)
        {
            const double m = s[(size_t) i] / juce::jmax (1, n);
            const double var = s2[(size_t) i] / juce::jmax (1, n) - m * m;
            mean[(size_t) i] = (float) m;
            scale[(size_t) i] = (float) (1.0 / std::sqrt (juce::jmax (1.0e-6, var)));
        }
    }

    // Ajuste fino: la entrada se normaliza como la red integrada (sus pesos dependen de ello).
    const auto& builtIn = NeuralClassifier::builtIn();
    if (args.fineTune)
    {
        if (! builtIn.isValid() || builtIn.sizes != std::vector<int> { numIn, args.hidden1, args.hidden2, numOut })
        {
            std::cout << "--desde-integrada: la red integrada no tiene el tamano pedido (--hidden)" << std::endl;
            return 1;
        }
        mean = builtIn.mean;
        scale = builtIn.scale;
    }

    std::vector<std::array<float, numIn>> xn (data.size());
    for (size_t i = 0; i < data.size(); ++i)
        for (int k = 0; k < numIn; ++k)
            xn[i][(size_t) k] = juce::jlimit (-8.0f, 8.0f, (data[i].x[(size_t) k] - mean[(size_t) k]) * scale[(size_t) k]);

    // --- 4. Entrenar una red -------------------------------------------------------------
    const int threads = juce::jmin (args.threads, 16);

    auto train = [&] (const juce::String& title) -> Net
    {
        std::vector<int> trainIdx;
        std::array<double, numOut> positives {}, masked {};
        for (size_t i = 0; i < data.size(); ++i)
        {
            const auto& e = data[i];
            if (e.split != Train || ! (e.trainable || e.pseudo))
                continue;
            trainIdx.push_back ((int) i);
            float t[numOut], m[numOut];
            makeTargets (e, t, m);
            for (int o = 0; o < numOut; ++o) { masked[(size_t) o] += m[o]; positives[(size_t) o] += m[o] * t[o]; }
        }

        std::array<float, numOut> posWeight {};
        for (int o = 0; o < numOut; ++o)
        {
            const float k = o <= notHit ? (float) numDrumClasses : 2.0f;
            posWeight[(size_t) o] = positives[(size_t) o] > 0.0
                                  ? juce::jlimit (1.0f, 8.0f, (float) std::sqrt (masked[(size_t) o] / (k * positives[(size_t) o])))
                                  : 1.0f;
        }

        std::cout << "\n== " << title << ": " << trainIdx.size() << " ejemplos de entrenamiento" << std::endl;

        juce::Random rng (args.seed);
        Net net;
        net.init ({ numIn, args.hidden1, args.hidden2, numOut }, rng);
        if (args.fineTune)
        {
            net.W = builtIn.weights;
            net.B = builtIn.biases;
        }

        std::vector<std::vector<float>> mW, vW, mB, vB;
        for (int l = 0; l < net.layers(); ++l)
        {
            mW.emplace_back (net.W[(size_t) l].size(), 0.0f); vW.emplace_back (net.W[(size_t) l].size(), 0.0f);
            mB.emplace_back (net.B[(size_t) l].size(), 0.0f); vB.emplace_back (net.B[(size_t) l].size(), 0.0f);
        }

        const int batch = 256;
        const float beta1 = 0.9f, beta2 = 0.999f, eps = 1.0e-8f, l2 = 1.0e-5f;
        int step = 0;
        float bestVal = -1.0f, lr = args.fineTune ? 3.0e-4f : 1.5e-3f;
        Net best = net;
        int sinceBest = 0;
        if (args.fineTune)
        {
            // Se parte de la integrada: solo se cambia si mejora la validacion
            Predictor p0 { toModel (net, mean, scale, 0.0f) };
            bestVal = evaluate (data, Val, Method::Net, p0).balanced();
            std::cout << "Red integrada, validacion (media por familia) " << juce::String (bestVal * 100.0f, 2) << "%" << std::endl;
        }
        std::vector<Grad> grads;
        for (int t = 0; t < threads; ++t) grads.emplace_back (net);

        for (int epoch = 1; epoch <= args.epochs; ++epoch)
        {
            for (int i = (int) trainIdx.size() - 1; i > 0; --i)
                std::swap (trainIdx[(size_t) i], trainIdx[(size_t) rng.nextInt (i + 1)]);

            double epochLoss = 0.0;

            for (size_t b0 = 0; b0 < trainIdx.size(); b0 += batch)
            {
                const size_t b1 = juce::jmin (trainIdx.size(), b0 + batch);
                std::vector<std::thread> pool;
                for (int t = 0; t < threads; ++t)
                    pool.emplace_back ([&, t]
                    {
                        auto& g = grads[(size_t) t];
                        g.clear();
                        juce::Random drop ((juce::int64) (step * 131 + t));
                        std::vector<std::vector<float>> acts, masks;
                        float target[numOut], mask[numOut];
                        for (size_t k = b0 + (size_t) t; k < b1; k += (size_t) threads)
                        {
                            const auto idx = (size_t) trainIdx[k];
                            const auto& e = data[idx];
                            forward (net, xn[idx].data(), acts, 0.1f, &drop, &masks);
                            makeTargets (e, target, mask);
                            float w = 1.0f;
                            for (int c = 0; c <= notHit; ++c)
                                if ((e.labels >> c) & 1u)
                                    w = juce::jmax (w, posWeight[(size_t) c]);
                            backward (net, acts, &masks, target, mask, posWeight.data(), 0.5f * w * e.weight, g);
                        }
                    });
                for (auto& p : pool) p.join();

                ++step;
                const float n = (float) (b1 - b0);
                const float c1 = 1.0f - std::pow (beta1, (float) step), c2 = 1.0f - std::pow (beta2, (float) step);

                for (int l = 0; l < net.layers(); ++l)
                {
                    auto update = [&] (std::vector<float>& w, std::vector<float>& m, std::vector<float>& v, bool isW, auto getGrad)
                    {
                        for (size_t i = 0; i < w.size(); ++i)
                        {
                            float gsum = 0.0f;
                            for (int t = 0; t < threads; ++t) gsum += getGrad (t, i);
                            float gr = gsum / n + (isW ? l2 * w[i] : 0.0f);
                            m[i] = beta1 * m[i] + (1.0f - beta1) * gr;
                            v[i] = beta2 * v[i] + (1.0f - beta2) * gr * gr;
                            w[i] -= lr * (m[i] / c1) / (std::sqrt (v[i] / c2) + eps);
                        }
                    };
                    update (net.W[(size_t) l], mW[(size_t) l], vW[(size_t) l], true, [&] (int t, size_t i) { return grads[(size_t) t].W[(size_t) l][i]; });
                    update (net.B[(size_t) l], mB[(size_t) l], vB[(size_t) l], false, [&] (int t, size_t i) { return grads[(size_t) t].B[(size_t) l][i]; });
                }

                for (const auto& g : grads) epochLoss += g.loss;
            }

            Predictor p { toModel (net, mean, scale, 0.0f) };
            const float val = evaluate (data, Val, Method::Net, p).balanced();
            std::cout << "Epoca " << epoch << "  perdida " << juce::String (epochLoss / (double) trainIdx.size(), 4)
                      << "  validacion (media por familia) " << juce::String (val * 100.0f, 2) << "%" << std::endl;

            if (val > bestVal)
            {
                bestVal = val;
                best = net;
                sinceBest = 0;
            }
            else
            {
                ++sinceBest;
                if (sinceBest % 3 == 0)
                {
                    lr *= 0.4f;
                    std::cout << "  ritmo de aprendizaje " << lr << std::endl;
                }
                if (sinceBest >= 9)
                {
                    std::cout << "Parada temprana" << std::endl;
                    break;
                }
            }
        }

        return best;
    };

    auto valScore = [&] (const Net& n) { Predictor p { toModel (n, mean, scale, 0.0f) }; return evaluate (data, Val, Method::Net, p).balanced(); };

    Net netA = train ("Red A (solo etiquetas por nombre)");
    const float valA = valScore (netA);
    Net chosen = netA;
    juce::String pseudoNote = "no se uso autoetiquetado";
    int pseudoCount = 0;
    float valB = -1.0f;

    // --- 5. Autoetiquetado de las muestras sin nombre util (se queda solo si mejora) ---
    if (args.pseudo && unlabeledRefs > 0)
    {
        const auto modelA = toModel (netA, mean, scale, 0.0f);
        std::map<int, Labels> pseudoLabel;
        for (const auto& e : data)
        {
            if (e.ref < 0 || ! refs[(size_t) e.ref].unlabeled)
                continue;
            const auto out = NeuralClassifier::runFull (modelA, e.x.data());
            const int best = argmax (out.classes);
            if (out.classes[(size_t) best] >= 0.95f && out.notHit < 0.2f)
                pseudoLabel[e.ref] = bit ((DrumClass) best);
        }

        for (auto& e : data)
        {
            const int r = e.ref >= 0 ? e.ref : e.ref <= -2 ? -2 - e.ref : -1;
            if (r < 0 || ! refs[(size_t) r].unlabeled)
                continue;
            if (auto it = pseudoLabel.find (r); it != pseudoLabel.end())
            {
                e.labels = it->second;
                e.pseudo = true;
                e.weight = 0.5f;
                e.variant = -1;
                e.origin = -1;
            }
        }
        pseudoCount = (int) pseudoLabel.size();

        Net netB = train ("Red B (con " + juce::String (pseudoCount) + " samples autoetiquetados)");
        valB = valScore (netB);
        if (valB > valA)
        {
            chosen = netB;
            for (auto& [r, l] : pseudoLabel)
                refs[(size_t) r].labels = l;   // para el catalogo y la ficha
            pseudoNote = juce::String (pseudoCount) + " samples sin nombre util autoetiquetados (confianza >= 95 %) mejoraron la validacion: "
                       + fmt (valA * 100.0f, 2) + " % -> " + fmt (valB * 100.0f, 2) + " %";
        }
        else
        {
            pseudoNote = "el autoetiquetado de " + juce::String (pseudoCount) + " samples no mejoro la validacion ("
                       + fmt (valA * 100.0f, 2) + " % frente a " + fmt (valB * 100.0f, 2) + " %): se descarto";
            for (auto& e : data)
                if (e.pseudo) { e.pseudo = false; e.labels = 0; }
        }
        std::cout << pseudoNote << std::endl;
    }

    // --- 6. Mezcla con reglas y con la biblioteca de referencias (elegidas en validacion) ---
    Predictor predictor { toModel (chosen, mean, scale, 0.0f) };
    {
        float bestRule = 0.0f, best = -1.0f;
        for (float rw : { 0.0f, 0.1f, 0.2f })
        {
            predictor.model.ruleWeight = rw;
            const float v = evaluate (data, Val, Method::Fused, predictor).balanced();
            if (v > best) { best = v; bestRule = rw; }
        }
        predictor.model.ruleWeight = bestRule;
    }

    // Huellas de los samples etiquetados (las de entrenamiento sirven de referencia al validar)
    std::vector<std::vector<float>> trainEmb;
    std::vector<Labels> trainLab;
    auto normalisedEmbedding = [&] (const Example& e)
    {
        auto emb = NeuralClassifier::runFull (predictor.model, e.x.data()).embedding;
        float n = 0.0f;
        for (auto v : emb) n += v * v;
        n = std::sqrt (juce::jmax (1.0e-12f, n));
        for (auto& v : emb) v /= n;
        return emb;
    };

    for (const auto& r : refs)
        if (r.example >= 0 && r.trainable && r.split == Train && r.source != Synthetic)
        {
            trainEmb.push_back (normalisedEmbedding (data[(size_t) r.example]));
            trainLab.push_back (r.labels);
        }

    predictor.refEmb = &trainEmb;
    predictor.refLabels = &trainLab;
    {
        float best = evaluate (data, Val, Method::Fused, predictor, [] (const Example&) { return true; }, 6000).balanced();
        float bestW = 0.0f;
        for (float w : { 0.1f, 0.2f, 0.3f, 0.5f })
        {
            predictor.knnWeight = w;
            const float v = evaluate (data, Val, Method::Fused, predictor, [] (const Example&) { return true; }, 6000).balanced();
            std::cout << "  referencias con peso " << w << ": " << fmt (v * 100.0f, 2) << " % (sin: " << fmt (best * 100.0f, 2) << " %)" << std::endl;
            if (v > best + 0.002f) { best = v; bestW = w; }
        }
        predictor.knnWeight = bestW;
    }

    // --- 7. Validacion en el conjunto de prueba (samples y maquinas nunca vistos) ------
    juce::String summary;
    summary << "Red " << numIn << "-" << args.hidden1 << "-" << args.hidden2 << "-" << numOut << " (" << numDrumClasses << " familias, "
            << numDrumVariants << " variantes, golpe falso y origen); peso de las reglas " << fmt (predictor.model.ruleWeight, 1)
            << ", de las referencias " << fmt (predictor.knnWeight, 1) << "\n" << pseudoNote << "\n";
    summary << "Prueba (samples y maquinas no vistos al entrenar): acierto reglas / red\n";

    const int evalCap = predictor.knnWeight > 0.0f ? 8000 : 0;
    for (int src = 0; src < NumSources; ++src)
        for (int loop = 0; loop <= 1; ++loop)
        {
            auto filt = [src, loop] (const Example& e) { return e.source == src && (int) e.inLoop == loop; };
            const auto r = evaluate (data, Test, Method::Rules, predictor, filt);
            const auto f = evaluate (data, Test, Method::Fused, predictor, filt, evalCap);
            if (r.all == 0) continue;
            summary << "  " << sourceName (src) << (loop ? ", en loops" : ", sueltos") << " (" << r.all << "): "
                    << fmt (r.accuracy() * 100.0f, 1) << "% / " << fmt (f.accuracy() * 100.0f, 1) << "%\n";
        }

    const auto rAll = evaluate (data, Test, Method::Rules, predictor);
    const auto fAll = evaluate (data, Test, Method::Fused, predictor, [] (const Example&) { return true; }, evalCap * 3);
    summary << "  Total: " << fmt (rAll.accuracy() * 100.0f, 1) << "% / " << fmt (fAll.accuracy() * 100.0f, 1) << "%";

    // Golpes falsos
    int fpTotal = 0, fpCaught = 0, realTotal = 0, realLost = 0;
    for (const auto& e : data)
    {
        if (e.split != Test || ! e.inLoop || ! e.trainable)
            continue;
        const auto out = NeuralClassifier::runFull (predictor.model, e.x.data());
        const bool flagged = out.notHit > 0.5f && out.notHit > *std::max_element (out.classes.begin(), out.classes.end());
        if (e.labels & notHitBit) { ++fpTotal; fpCaught += flagged ? 1 : 0; }
        else                      { ++realTotal; realLost += flagged ? 1 : 0; }
    }
    summary << "\n  Golpes falsos del detector reconocidos: " << fpCaught << " de " << fpTotal
            << " (" << fmt (100.0f * (float) fpCaught / (float) juce::jmax (1, fpTotal), 1) << "%); golpes reales descartados por error: "
            << fmt (100.0f * (float) realLost / (float) juce::jmax (1, realTotal), 2) << "%";

    // Variantes y origen
    std::array<int, (int) DrumVariant::Count> varTotal {}, varOk {};
    int varAll = 0, varAllOk = 0, orgAll = 0, orgOk = 0;
    for (const auto& e : data)
    {
        if (e.split != Test || ! e.trainable || e.inLoop || e.source == Synthetic)
            continue;
        const auto out = NeuralClassifier::runFull (predictor.model, e.x.data());
        const int fam = singleFamily (e.labels);
        if (fam >= 0 && e.variant >= 0 && familyHasVariants (fam))
        {
            const auto v = (int) NeuralClassifier::bestVariant (out, (DrumClass) fam);
            ++varAll; varAllOk += v == e.variant ? 1 : 0;
            ++varTotal[(size_t) e.variant]; varOk[(size_t) e.variant] += v == e.variant ? 1 : 0;
        }
        if (e.origin >= 0)
        {
            ++orgAll;
            orgOk += ((out.electronic > 0.5f) ? 1 : 0) == e.origin ? 1 : 0;
        }
    }
    summary << "\n  Variantes: " << fmt (100.0f * (float) varAllOk / (float) juce::jmax (1, varAll), 1) << "% de " << varAll
            << " golpes sueltos; origen acustico/electronico: " << fmt (100.0f * (float) orgOk / (float) juce::jmax (1, orgAll), 1) << "% de " << orgAll;

    // Confusiones entre familias (golpes reales de un solo sonido)
    std::map<std::pair<int, int>, int> conf;
    std::array<int, numDrumClasses> singles {};
    for (const auto& e : data)
    {
        if (e.split != Test || e.source == Synthetic || ! e.trainable || singleFamily (e.labels) < 0)
            continue;
        const int t = singleFamily (e.labels);
        ++singles[(size_t) t];
        const int c = predictor.choose (e, Method::Net);
        if (c != t) ++conf[{ t, c }];
    }
    auto confRate = [&] (int t, int c)
    {
        const auto it = conf.find ({ t, c });
        return 100.0f * (float) (it == conf.end() ? 0 : it->second) / (float) juce::jmax (1, singles[(size_t) t]);
    };

    std::cout << "\n" << summary << std::endl;

    // --- 8. Archivos para el plugin -------------------------------------------------------
    writeModel (args.out, predictor.model, predictor.knnWeight, summary);
    std::cout << "Escrito " << args.out.getFullPathName() << std::endl;

    // Biblioteca de referencias: todos los samples etiquetados por nombre de la coleccion
    std::vector<int> refChosen, refVariant;
    std::vector<std::vector<float>> refEmb;
    std::vector<float> refElectronic;
    for (int i = 0; i < (int) refs.size(); ++i)
    {
        const auto& r = refs[(size_t) i];
        if (r.example < 0 || ! r.trainable || r.source != Machines || singleFamily (r.labels) < 0)
            continue;
        const auto& e = data[(size_t) r.example];
        const auto out = NeuralClassifier::runFull (predictor.model, e.x.data());
        refChosen.push_back (i);
        refVariant.push_back (r.variant > 0 ? r.variant : (int) NeuralClassifier::bestVariant (out, (DrumClass) singleFamily (r.labels)));
        refElectronic.push_back (r.origin >= 0 ? (float) r.origin : out.electronic);
        refEmb.push_back (normalisedEmbedding (e));
    }
    if (args.refsOut != juce::File())
    {
        writeReferences (args.refsOut, refs, refChosen, refEmb, refVariant, refElectronic);
        std::cout << "Escrito " << args.refsOut.getFullPathName() << " (" << refChosen.size() << " referencias, "
                  << juce::String (args.refsOut.getSize() / 1048576.0, 1) << " MB)" << std::endl;
    }

    // --- 9. Catalogo completo y ficha tecnica ---------------------------------------------
    if (args.docs != juce::File())
    {
        args.docs.createDirectory();
        const auto rootPath = args.root.getFullPathName();

        // Prediccion de la red para cada sample cargado
        struct Pred { int family = -1; float conf = 0, electronic = 0.5f, notHit = 0; int variant = 0; };
        std::vector<Pred> preds (refs.size());
        for (size_t i = 0; i < refs.size(); ++i)
            if (refs[i].example >= 0)
            {
                const auto out = NeuralClassifier::runFull (predictor.model, data[(size_t) refs[i].example].x.data());
                auto& p = preds[i];
                p.family = argmax (out.classes);
                p.conf = out.classes[(size_t) p.family];
                p.electronic = out.electronic;
                p.notHit = out.notHit;
                p.variant = (int) NeuralClassifier::bestVariant (out, (DrumClass) p.family);
            }

        // catalogo.csv
        {
            juce::String csv;
            csv << "ruta;maquina;familia;variante;origen;fuente_etiqueta;familia_ia;confianza_ia;variante_ia;electronico_ia;"
                   "duracion_s;centroide_hz;caida_ms;ataque_ms;grave_hz;conjunto\n";
            for (size_t i = 0; i < refs.size(); ++i)
            {
                const auto& r = refs[i];
                if (r.source != Machines)
                    continue;
                const auto& p = preds[i];
                const int fam = singleFamily (r.labels);
                juce::String family = fam >= 0 ? juce::String (getClassName ((DrumClass) fam)) : juce::String();
                juce::String source = r.labelSource;
                if (r.unlabeled && fam >= 0)
                    source = "ia";
                auto rel = rootPath.isNotEmpty() ? r.file.getRelativePathFrom (args.root) : r.file.getFullPathName();
                csv << rel.replaceCharacter (';', ',') << ";" << r.machine << ";" << family << ";"
                    << (r.variant > 0 ? getVariantInfo ((DrumVariant) r.variant).key : r.catalogVariant.toRawUTF8()) << ";" << r.catalogOrigin << ";"
                    << source << ";" << (p.family >= 0 ? getClassName ((DrumClass) p.family) : juce::String()) << ";" << fmt (p.conf, 3) << ";"
                    << (p.variant > 0 ? getVariantInfo ((DrumVariant) p.variant).key : "") << ";" << fmt (p.electronic, 2) << ";"
                    << (r.loaded ? fmt (r.desc.duration, 3) + ";" + fmt (r.desc.centroid, 0) + ";" + fmt (r.desc.decay * 1000.0f, 0) + ";"
                                   + fmt (r.desc.attack * 1000.0f, 1) + ";" + fmt (r.desc.lowPeak, 0) : juce::String (";;;;"))
                    << ";" << (r.split == Train ? "entrenamiento" : r.split == Val ? "validacion" : "prueba") << "\n";
            }
            args.docs.getChildFile ("catalogo.csv").replaceWithText (csv);
        }

        // DATASHEET.md
        juce::String md;
        md << "# BeatShuffler: ficha tecnica de la IA de percusion\n\n"
           << "Generada por `tools/TrainClassifier.cpp` a partir de las muestras reales. Todo lo necesario va dentro del plugin "
              "(pesos de la red en `Source/dsp/ClassifierModel.inc`, biblioteca de referencias en "
              "`BeatShuffler.vst3/Contents/Resources/references.bsref`): funciona sin conexion.\n\n"
           << "## Datos\n\n";

        std::map<juce::String, int> bySource;
        int machinesLoaded = 0, labeledMachines = 0, rejected = 0;
        std::set<juce::String> machineNames;
        for (const auto& r : refs)
        {
            if (r.source != Machines) continue;
            machineNames.insert (r.machine);
            static const std::map<juce::String, juce::String> sourceNames = {
                { "nombre", "etiquetadas por el nombre del archivo" }, { "carpeta", "etiquetadas por su carpeta" },
                { "names.txt", "etiquetadas por names.txt" }, { "rechazado", "descartadas (bucles, frases, notas, voces)" },
                { "ambiguo", "descartadas por nombre ambiguo" }, { "sin-pistas", "sin nombre util (sin etiqueta)" } };
            const auto key = r.unlabeled && singleFamily (r.labels) >= 0 ? juce::String ("ia") : r.labelSource;
            const auto it = sourceNames.find (key);
            ++bySource[key == "ia" ? juce::String ("etiquetadas por la propia IA (confianza >= 95 %)") : it != sourceNames.end() ? it->second : key];
            machinesLoaded += r.loaded ? 1 : 0;
            labeledMachines += r.trainable ? 1 : 0;
            rejected += (r.labelSource == "rechazado" || r.labelSource == "ambiguo") ? 1 : 0;
        }
        md << "| Fuente | Muestras |\n|---|---|\n"
           << "| Coleccion de cajas de ritmos y sintetizadores (" << (int) machineNames.size() << " maquinas) | " << machinesLoaded << " leidas |\n";
        for (auto& [k, v] : bySource)
            md << "| &nbsp;&nbsp;" << k << " | " << v << " |\n";
        md << "| Bateria acustica real (29kSamplesDrumsDataset, Zenodo, CC BY 4.0) | " << (int) std::count_if (refs.begin(), refs.end(), [] (auto& r) { return r.source == Acoustic; }) << " |\n"
           << "| Golpes sinteticos | " << (int) std::count_if (data.begin(), data.end(), [] (auto& e) { return e.source == Synthetic; }) << " ejemplos |\n"
           << "| Ejemplos totales (sueltos, con aumentos y dentro de loops) | " << (int) data.size() << " |\n"
           << "| Golpes falsos del detector usados para ensenar a descartarlos | " << notHits << " |\n\n"
           << "Las etiquetas salen del nombre del archivo, de sus carpetas y de los `names.txt` (`tools/catalog_samples.py`). "
           << "Los loops, frases, notas de instrumentos y voces se descartan (" << rejected << " archivos rechazados o ambiguos). "
           << pseudoNote << ". La validacion separa las muestras **por maquina**: las de prueba son de maquinas que la red nunca vio.\n\n"
           << "El catalogo completo, muestra a muestra, esta en [`catalogo.csv`](catalogo.csv) (familia, variante, origen, "
              "prediccion de la IA y descriptores acusticos).\n\n";

        md << "## Taxonomia\n\n| Familia | Nota MIDI | Muestras | Maquinas | Acustico / electronico | Variantes |\n|---|---|---|---|---|---|\n";
        for (int c = 0; c < numDrumClasses; ++c)
        {
            int count = 0, ac = 0, el = 0;
            std::set<juce::String> ms;
            std::map<int, int> vars;
            for (const auto& r : refs)
                if (singleFamily (r.labels) == c && r.loaded)
                {
                    ++count;
                    ms.insert (r.machine);
                    ac += r.origin == 0 ? 1 : 0;
                    el += r.origin == 1 ? 1 : 0;
                    if (r.variant > 0) ++vars[r.variant];
                }
            juce::String v;
            for (auto& [k, n] : vars)
                v << (v.isEmpty() ? "" : ", ") << getVariantInfo ((DrumVariant) k).name << " (" << n << ")";
            md << "| **" << getClassName ((DrumClass) c) << "** | " << getInfo ((DrumClass) c).defaultMidiNote << " | " << count << " | "
               << (int) ms.size() << " | " << ac << " / " << el << " | " << v << " |\n";
        }

        md << "\n## Ficha de cada familia\n\nValores: mediana (cuartil 25-75) de las muestras sueltas. Acierto: conjunto de prueba "
              "(maquinas no vistas), sueltos y en loops.\n\n";
        for (int c = 0; c < numDrumClasses; ++c)
        {
            std::vector<float> dur, cen, dec, att, low, flat, wire, hiT;
            for (const auto& r : refs)
                if (singleFamily (r.labels) == c && r.loaded && r.source != Synthetic)
                {
                    dur.push_back (r.desc.duration); cen.push_back (r.desc.centroid); dec.push_back (r.desc.decay * 1000.0f);
                    att.push_back (r.desc.attack * 1000.0f); low.push_back (r.desc.lowPeak); flat.push_back (r.desc.flatness);
                    wire.push_back (r.desc.wire); hiT.push_back (r.desc.hiTon);
                }

            md << "### " << getClassName ((DrumClass) c) << "\n\n" << familyDescription ((DrumClass) c) << "\n\n";
            if (! dur.empty())
                md << "| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |\n"
                      "|---|---|---|---|---|---|---|---|\n"
                   << "| " << range (quantiles (dur), 2) << " s | " << range (quantiles (cen)) << " Hz | " << range (quantiles (dec)) << " ms | "
                   << range (quantiles (att), 1) << " ms | " << range (quantiles (low)) << " Hz | " << range (quantiles (flat), 2) << " | "
                   << range (quantiles (wire), 1) << " dB | " << range (quantiles (hiT), 1) << " dB |\n\n";

            const float accNet = fAll.of (c), accRules = rAll.of (c);
            if (accNet >= 0.0f)
                md << "Acierto en prueba: **" << fmt (accNet * 100.0f, 0) << " %** (reglas antiguas: " << (accRules >= 0.0f ? fmt (accRules * 100.0f, 0) + " %" : juce::String ("-")) << "). ";

            std::vector<std::pair<float, int>> top;
            for (int o = 0; o < numDrumClasses; ++o)
                if (o != c && confRate (c, o) >= 1.0f)
                    top.push_back ({ confRate (c, o), o });
            std::sort (top.rbegin(), top.rend());
            if (! top.empty())
            {
                md << "Se confunde a veces con: ";
                for (size_t k = 0; k < top.size() && k < 3; ++k)
                    md << (k ? ", " : "") << getClassName ((DrumClass) top[k].second) << " (" << fmt (top[k].first, 1) << " %)";
                md << ".";
            }
            md << "\n\n";
        }

        md << "## Variantes\n\n| Variante | Familia | Muestras de prueba | Acierto |\n|---|---|---|---|\n";
        for (int v = 1; v < (int) DrumVariant::Count; ++v)
            md << "| " << getVariantInfo ((DrumVariant) v).name << " | " << getClassName (getVariantInfo ((DrumVariant) v).family) << " | "
               << varTotal[(size_t) v] << " | " << (varTotal[(size_t) v] > 0 ? fmt (100.0f * (float) varOk[(size_t) v] / (float) varTotal[(size_t) v], 0) + " %" : juce::String ("-")) << " |\n";

        md << "\n## Validacion\n\n```\n" << summary << "\n```\n\n"
           << "**Como lo usa el plugin.** Cada golpe detectado pasa por la red. Si la probabilidad de \"no es un golpe\" gana a la de "
              "cualquier familia, el trozo se une al golpe anterior: asi se eliminan los falsos positivos del detector. La familia se "
              "decide por grupos de golpes iguales y su posicion ritmica, la variante y el origen se guardan con cada golpe y la "
              "biblioteca de referencias indica el sample de la coleccion mas parecido.\n\n"
           << "**Reentrenar.** `python -I tools/catalog_samples.py <coleccion> catalog.csv` y despues "
              "`BeatShufflerTrain --zenodo <29kSamplesDrumsDataset> --catalog catalog.csv --out Source/dsp/ClassifierModel.inc "
              "--refs models/references.bsref --docs docs --root <coleccion>`.\n";

        args.docs.getChildFile ("DATASHEET.md").replaceWithText (md);
        std::cout << "Escritos " << args.docs.getChildFile ("DATASHEET.md").getFullPathName() << " y catalogo.csv" << std::endl;
    }

    return 0;
}
