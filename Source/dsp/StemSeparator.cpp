#include "dsp/StemSeparator.h"
#include "dsp/PluginResources.h"
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <map>
#include <thread>

namespace bs
{

namespace
{
    // LarsNet trabaja a 44,1 kHz con STFT de 4096 / 1024 y bloques de 512 tramas.
    constexpr double modelRate = 44100.0;
    constexpr int nfft = 4096, hop = 1024, numBins = nfft / 2 + 1, netF = 2048, netT = 512;

    //==============================================================================
    // Archivo BSNN (pesos en float16)

    float halfToFloat (juce::uint16 h)
    {
        const juce::uint32 sign = (juce::uint32) (h & 0x8000u) << 16;
        const int exponent = (h >> 10) & 0x1f;
        const juce::uint32 mantissa = h & 0x3ffu;

        if (exponent == 0)
        {
            const float v = (float) mantissa * 5.9604644775390625e-8f;   // 2^-24
            return sign != 0 ? -v : v;
        }

        juce::uint32 bits;
        if (exponent == 31)
            bits = sign | 0x7f800000u | (mantissa << 13);
        else
            bits = sign | ((juce::uint32) (exponent + 112) << 23) | (mantissa << 13);

        float f;
        std::memcpy (&f, &bits, sizeof (f));
        return f;
    }

    struct Tensor
    {
        std::vector<int> dims;
        std::vector<float> data;
        size_t size() const { return data.size(); }
    };

    using NetTensors = std::map<std::string, Tensor>;

    /** Lee una red (por su nombre: kick, snare...) del archivo. */
    bool loadNet (const juce::File& file, const std::string& wanted, NetTensors& out, juce::String& error)
    {
        juce::FileInputStream in (file);
        if (! in.openedOk())
        {
            error = "no se puede abrir " + file.getFullPathName();
            return false;
        }

        char magic[4] {};
        in.read (magic, 4);
        if (std::memcmp (magic, "BSNN", 4) != 0 || in.readInt() != 1)
        {
            error = "archivo de modelo no valido";
            return false;
        }

        auto readString = [&in]
        {
            const int len = in.readInt();
            if (len <= 0 || len > 256) return std::string();
            std::string s ((size_t) len, '\0');
            in.read (s.data(), len);
            return s;
        };

        const int nets = in.readInt();
        for (int n = 0; n < nets && ! in.isExhausted(); ++n)
        {
            const auto name = readString();
            const int count = in.readInt();
            const bool keep = name == wanted;

            for (int t = 0; t < count; ++t)
            {
                const auto tname = readString();
                const int ndim = in.readInt();
                std::vector<int> dims ((size_t) juce::jmax (0, ndim));
                size_t total = 1;
                for (auto& d : dims) { d = in.readInt(); total *= (size_t) juce::jmax (0, d); }

                if (! keep)
                {
                    in.skipNextBytes ((juce::int64) total * 2);
                    continue;
                }

                std::vector<juce::uint16> half (total);
                in.read (half.data(), (int) (total * 2));
                Tensor tensor;
                tensor.dims = dims;
                tensor.data.resize (total);
                for (size_t i = 0; i < total; ++i)
                    tensor.data[i] = halfToFloat (juce::ByteOrder::swapIfBigEndian (half[i]));
                out[tname] = std::move (tensor);
            }

            if (keep)
                return true;
        }

        error = "el modelo no tiene la red " + juce::String (wanted);
        return false;
    }

    //==============================================================================
    // Paralelismo simple

    int numWorkers()
    {
        return juce::jlimit (1, 16, (int) std::thread::hardware_concurrency() - 1);
    }

    template <typename Fn>
    void parallelFor (int count, Fn&& fn)
    {
        const int workers = juce::jmin (numWorkers(), count);
        if (workers <= 1)
        {
            for (int i = 0; i < count; ++i) fn (i);
            return;
        }

        std::atomic<int> next { 0 };
        std::vector<std::thread> pool;
        for (int w = 0; w < workers; ++w)
            pool.emplace_back ([&] { for (int i = next++; i < count; i = next++) fn (i); });
        for (auto& t : pool) t.join();
    }

    //==============================================================================
    // C[M x N] += A[M x K] * B[K x N]   (B con salto ldb entre filas, C con ldc)

    void gemm (int M, int N, int K, const float* A, const float* B, int ldb, float* C, int ldc)
    {
        constexpr int kBlock = 128;
        int m = 0;

        for (; m + 4 <= M; m += 4)
        {
            float* c0 = C + (size_t) m * ldc;
            float* c1 = c0 + ldc;
            float* c2 = c1 + ldc;
            float* c3 = c2 + ldc;

            for (int k0 = 0; k0 < K; k0 += kBlock)
            {
                const int k1 = juce::jmin (K, k0 + kBlock);
                for (int k = k0; k < k1; ++k)
                {
                    const float a0 = A[(size_t) m * K + k], a1 = A[(size_t) (m + 1) * K + k];
                    const float a2 = A[(size_t) (m + 2) * K + k], a3 = A[(size_t) (m + 3) * K + k];
                    const float* b = B + (size_t) k * ldb;
                    for (int n = 0; n < N; ++n)
                    {
                        const float bv = b[n];
                        c0[n] += a0 * bv;
                        c1[n] += a1 * bv;
                        c2[n] += a2 * bv;
                        c3[n] += a3 * bv;
                    }
                }
            }
        }

        for (; m < M; ++m)
        {
            float* c = C + (size_t) m * ldc;
            for (int k = 0; k < K; ++k)
            {
                const float a = A[(size_t) m * K + k];
                const float* b = B + (size_t) k * ldb;
                for (int n = 0; n < N; ++n)
                    c[n] += a * b[n];
            }
        }
    }

    //==============================================================================
    // Capas de la U-Net (todo en formato canal x alto x ancho)

    struct Image
    {
        int c = 0, h = 0, w = 0;
        std::vector<float> data;

        Image() = default;
        Image (int ch, int height, int width) : c (ch), h (height), w (width), data ((size_t) ch * height * width, 0.0f) {}
        float* plane (int ch)             { return data.data() + (size_t) ch * h * w; }
        const float* plane (int ch) const { return data.data() + (size_t) ch * h * w; }
    };

    /** Conv2d 5x5, paso 2, relleno 2. Pesos [Co][Ci][5][5]. */
    Image conv5s2 (const Image& in, const Tensor& weight, const Tensor& bias)
    {
        const int co = weight.dims[0], ci = in.c;
        Image out (co, in.h / 2, in.w / 2);
        const int K = ci * 25;
        const int rowsPerTask = juce::jmax (1, 1024 / out.w);
        const int tasks = (out.h + rowsPerTask - 1) / rowsPerTask;

        parallelFor (tasks, [&] (int task)
        {
            const int oy0 = task * rowsPerTask, oy1 = juce::jmin (out.h, oy0 + rowsPerTask);
            const int nb = (oy1 - oy0) * out.w;
            std::vector<float> col ((size_t) K * nb, 0.0f);

            for (int c = 0; c < ci; ++c)
                for (int ky = 0; ky < 5; ++ky)
                    for (int kx = 0; kx < 5; ++kx)
                    {
                        float* row = col.data() + (size_t) (c * 25 + ky * 5 + kx) * nb;
                        const float* src = in.plane (c);
                        for (int oy = oy0; oy < oy1; ++oy)
                        {
                            const int iy = oy * 2 - 2 + ky;
                            float* dst = row + (size_t) (oy - oy0) * out.w;
                            if (iy < 0 || iy >= in.h)
                                continue;
                            const float* line = src + (size_t) iy * in.w;
                            for (int ox = 0; ox < out.w; ++ox)
                            {
                                const int ix = ox * 2 - 2 + kx;
                                dst[ox] = (ix >= 0 && ix < in.w) ? line[ix] : 0.0f;
                            }
                        }
                    }

            for (int o = 0; o < co; ++o)
                std::fill (out.plane (o) + (size_t) oy0 * out.w, out.plane (o) + (size_t) oy1 * out.w, bias.data[(size_t) o]);

            gemm (co, nb, K, weight.data.data(), col.data(), nb, out.data.data() + (size_t) oy0 * out.w, out.h * out.w);
        });

        return out;
    }

    /** ConvTranspose2d 5x5, paso 2, relleno 2, relleno de salida 1 (dobla el tamano).
        wt: pesos ya traspuestos a [Co*25][Ci]. */
    Image convT5s2 (const Image& in, const std::vector<float>& wt, const Tensor& bias, int co)
    {
        const int ci = in.c;
        Image out (co, in.h * 2, in.w * 2);
        const int rowsPerTask = juce::jmax (2, 2048 / out.w);
        const int tasks = (out.h + rowsPerTask - 1) / rowsPerTask;

        parallelFor (tasks, [&] (int task)
        {
            const int oy0 = task * rowsPerTask, oy1 = juce::jmin (out.h, oy0 + rowsPerTask);
            // Filas de entrada que tocan [oy0, oy1): oy = iy*2 - 2 + ky, ky en 0..4
            const int iy0 = juce::jmax (0, (oy0 - 2 + 1) / 2 - 1);
            const int iy1 = juce::jmin (in.h - 1, (oy1 - 1 + 2) / 2);
            const int rows = iy1 - iy0 + 1;
            const int nb = rows * in.w;

            std::vector<float> cols ((size_t) co * 25 * nb, 0.0f);
            gemm (co * 25, nb, ci, wt.data(), in.data.data() + (size_t) iy0 * in.w, in.h * in.w, cols.data(), nb);

            for (int o = 0; o < co; ++o)
            {
                float* dst = out.plane (o);
                for (int oy = oy0; oy < oy1; ++oy)
                    std::fill (dst + (size_t) oy * out.w, dst + (size_t) (oy + 1) * out.w, bias.data[(size_t) o]);

                for (int ky = 0; ky < 5; ++ky)
                    for (int kx = 0; kx < 5; ++kx)
                    {
                        const float* src = cols.data() + (size_t) (o * 25 + ky * 5 + kx) * nb;
                        for (int iy = iy0; iy <= iy1; ++iy)
                        {
                            const int oy = iy * 2 - 2 + ky;
                            if (oy < oy0 || oy >= oy1)
                                continue;
                            float* line = dst + (size_t) oy * out.w;
                            const float* s = src + (size_t) (iy - iy0) * in.w;
                            for (int ix = 0; ix < in.w; ++ix)
                            {
                                const int ox = ix * 2 - 2 + kx;
                                if (ox >= 0 && ox < out.w)
                                    line[ox] += s[ix];
                            }
                        }
                    }
            }
        });

        return out;
    }

    void batchNorm (Image& x, const Tensor& scale, const Tensor& shift)
    {
        for (int c = 0; c < x.c; ++c)
        {
            const float s = scale.data[(size_t) c], b = shift.data[(size_t) c];
            float* p = x.plane (c);
            for (size_t i = 0; i < (size_t) x.h * x.w; ++i)
                p[i] = p[i] * s + b;
        }
    }

    void leakyRelu (Image& x, float slope)
    {
        for (auto& v : x.data)
            v = v > 0.0f ? v : v * slope;
    }

    Image concat (const Image& a, const Image& b)
    {
        Image out (a.c + b.c, a.h, a.w);
        std::copy (a.data.begin(), a.data.end(), out.data.begin());
        std::copy (b.data.begin(), b.data.end(), out.data.begin() + (std::ptrdiff_t) a.data.size());
        return out;
    }

    //==============================================================================
    struct UNet
    {
        NetTensors t;
        std::array<std::vector<float>, 6> decT;   // pesos de las ConvTranspose traspuestos
        std::array<int, 6> decOut {};

        const Tensor& get (const std::string& name) const
        {
            static const Tensor empty;
            const auto it = t.find (name);
            jassert (it != t.end());
            return it != t.end() ? it->second : empty;
        }

        void prepare()
        {
            for (int i = 0; i < 6; ++i)
            {
                const auto& w = get ("dec" + std::to_string (i + 1) + ".conv_trans.weight");   // [Ci][Co][5][5]
                const int ci = w.dims[0], co = w.dims[1];
                decOut[(size_t) i] = co;
                auto& dst = decT[(size_t) i];
                dst.assign ((size_t) co * 25 * ci, 0.0f);
                for (int a = 0; a < ci; ++a)
                    for (int b = 0; b < co; ++b)
                        for (int k = 0; k < 25; ++k)
                            dst[((size_t) b * 25 + (size_t) k) * (size_t) ci + (size_t) a] = w.data[((size_t) a * co + (size_t) b) * 25 + (size_t) k];
            }
        }

        /** Mascara (2 x 2048 x 512) para un bloque de magnitudes. */
        Image mask (const Image& mag) const
        {
            // Normalizacion de entrada por frecuencia (BatchNorm sobre el eje de frecuencias)
            Image x = mag;
            const auto& ns = get ("input_norm.scale");
            const auto& nb = get ("input_norm.shift");
            for (int c = 0; c < x.c; ++c)
                for (int f = 0; f < x.h; ++f)
                {
                    float* row = x.plane (c) + (size_t) f * x.w;
                    const float s = ns.data[(size_t) f], b = nb.data[(size_t) f];
                    for (int i = 0; i < x.w; ++i)
                        row[i] = row[i] * s + b;
                }

            std::array<Image, 6> skip;
            Image d = std::move (x);
            for (int i = 0; i < 6; ++i)
            {
                const std::string n = "enc" + std::to_string (i + 1);
                skip[(size_t) i] = conv5s2 (d, get (n + ".conv.weight"), get (n + ".conv.bias"));
                if (i < 5)
                {
                    d = skip[(size_t) i];
                    batchNorm (d, get (n + ".bn.scale"), get (n + ".bn.shift"));
                    leakyRelu (d, 0.2f);
                }
            }

            Image u = skip[5];
            for (int i = 0; i < 6; ++i)
            {
                const std::string n = "dec" + std::to_string (i + 1);
                if (i > 0)
                    u = concat (skip[(size_t) (5 - i)], u);
                u = convT5s2 (u, decT[(size_t) i], get (n + ".conv_trans.bias"), decOut[(size_t) i]);
                leakyRelu (u, 0.0f);   // ReLU antes de la BatchNorm (como en LarsNet)
                batchNorm (u, get (n + ".bn.scale"), get (n + ".bn.shift"));
            }

            // Capa de mascara: Conv2d 2->2, 4x4, dilatacion 2, relleno 3, y sigmoide.
            const auto& mw = get ("mask_layer.0.weight");   // [2][2][4][4]
            const auto& mb = get ("mask_layer.0.bias");
            Image m (2, u.h, u.w);
            parallelFor (u.h, [&] (int y)
            {
                for (int o = 0; o < 2; ++o)
                {
                    float* dst = m.plane (o) + (size_t) y * u.w;
                    for (int xx = 0; xx < u.w; ++xx)
                    {
                        float s = mb.data[(size_t) o];
                        for (int c = 0; c < 2; ++c)
                            for (int ky = 0; ky < 4; ++ky)
                            {
                                const int iy = y - 3 + ky * 2;
                                if (iy < 0 || iy >= u.h) continue;
                                const float* line = u.plane (c) + (size_t) iy * u.w;
                                for (int kx = 0; kx < 4; ++kx)
                                {
                                    const int ix = xx - 3 + kx * 2;
                                    if (ix >= 0 && ix < u.w)
                                        s += mw.data[(((size_t) o * 2 + (size_t) c) * 4 + (size_t) ky) * 4 + (size_t) kx] * line[ix];
                                }
                            }
                        dst[xx] = 1.0f / (1.0f + std::exp (-s));
                    }
                }
            });

            return m;
        }
    };

    //==============================================================================
    // STFT como torch.stft (center, reflect) y su inversa

    struct Spectrum
    {
        int frames = 0;
        std::array<std::vector<float>, 2> mag, phase;   // [bin * frames + t]
    };

    std::vector<float> hannPeriodic()
    {
        std::vector<float> w ((size_t) nfft);
        for (int i = 0; i < nfft; ++i)
            w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / nfft));
        return w;
    }

    Spectrum stft (const std::array<std::vector<float>, 2>& x, int length)
    {
        // Relleno final para que (L - nfft) sea multiplo de hop (pad_stft_input de LarsNet)
        const int padEnd = ((-(length - nfft)) % hop + hop) % hop;
        const int L = length + padEnd;
        const int p = nfft / 2;
        Spectrum s;
        s.frames = 1 + L / hop;
        const auto window = hannPeriodic();

        for (int ch = 0; ch < 2; ++ch)
        {
            std::vector<float> padded ((size_t) (L + 2 * p), 0.0f);
            auto sample = [&] (int i) { return i >= 0 && i < length ? x[(size_t) ch][(size_t) i] : 0.0f; };
            for (int i = 0; i < L; ++i)  padded[(size_t) (p + i)] = sample (i);
            for (int j = 0; j < p; ++j)  padded[(size_t) j] = sample (p - j);                 // reflejo izquierdo
            for (int j = 0; j < p; ++j)  padded[(size_t) (p + L + j)] = sample (L - 2 - j);   // reflejo derecho

            s.mag[(size_t) ch].assign ((size_t) numBins * s.frames, 0.0f);
            s.phase[(size_t) ch].assign ((size_t) numBins * s.frames, 0.0f);

            parallelFor (s.frames, [&] (int t)
            {
                juce::dsp::FFT fft (12);
                std::vector<float> buf ((size_t) nfft * 2, 0.0f);
                for (int i = 0; i < nfft; ++i)
                    buf[(size_t) i] = padded[(size_t) (t * hop + i)] * window[(size_t) i];
                fft.performRealOnlyForwardTransform (buf.data(), true);
                for (int k = 0; k < numBins; ++k)
                {
                    const float re = buf[(size_t) (2 * k)], im = buf[(size_t) (2 * k + 1)];
                    s.mag[(size_t) ch][(size_t) k * s.frames + (size_t) t] = std::sqrt (re * re + im * im);
                    s.phase[(size_t) ch][(size_t) k * s.frames + (size_t) t] = std::atan2 (im, re);
                }
            });
        }

        return s;
    }

    /** Inversa con suma solapada normalizada por la ventana (como torch.istft). */
    std::vector<float> istft (const std::vector<float>& mag, const std::vector<float>& phase, int frames, int length)
    {
        const int p = nfft / 2;
        const int total = (frames - 1) * hop + nfft;
        std::vector<float> out ((size_t) total, 0.0f), norm ((size_t) total, 0.0f);
        const auto window = hannPeriodic();
        juce::dsp::FFT fft (12);
        std::vector<float> buf ((size_t) nfft * 2);

        for (int t = 0; t < frames; ++t)
        {
            std::fill (buf.begin(), buf.end(), 0.0f);
            for (int k = 0; k < numBins; ++k)
            {
                const float m = mag[(size_t) k * frames + (size_t) t], ph = phase[(size_t) k * frames + (size_t) t];
                buf[(size_t) (2 * k)] = m * std::cos (ph);
                buf[(size_t) (2 * k + 1)] = m * std::sin (ph);
            }
            // Espectro completo (simetria conjugada) para la inversa real
            for (int k = 1; k < nfft / 2; ++k)
            {
                buf[(size_t) (2 * (nfft - k))] = buf[(size_t) (2 * k)];
                buf[(size_t) (2 * (nfft - k) + 1)] = -buf[(size_t) (2 * k + 1)];
            }
            fft.performRealOnlyInverseTransform (buf.data());

            for (int i = 0; i < nfft; ++i)
            {
                out[(size_t) (t * hop + i)] += buf[(size_t) i] * window[(size_t) i];
                norm[(size_t) (t * hop + i)] += window[(size_t) i] * window[(size_t) i];
            }
        }

        std::vector<float> y ((size_t) length, 0.0f);
        for (int i = 0; i < length && p + i < total; ++i)
        {
            const float n = norm[(size_t) (p + i)];
            y[(size_t) i] = n > 1.0e-8f ? out[(size_t) (p + i)] / n : 0.0f;
        }
        return y;
    }

    std::vector<float> resample (const float* in, int numIn, double ratio)   // ratio = entrada / salida
    {
        const int numOut = (int) std::floor ((double) numIn / ratio);
        std::vector<float> out ((size_t) juce::jmax (0, numOut), 0.0f);
        if (numOut <= 0)
            return out;

        std::vector<float> padded (in, in + numIn);
        padded.resize ((size_t) numIn + 64, 0.0f);   // cola para el interpolador
        juce::WindowedSincInterpolator interp;
        interp.process (ratio, padded.data(), out.data(), numOut);

        // Compensar el retardo del interpolador para que todo quede alineado a la muestra
        const int latency = (int) std::round (interp.getBaseLatency() / ratio);
        if (latency > 0 && latency < numOut)
        {
            std::rotate (out.begin(), out.begin() + latency, out.end());
            std::fill (out.end() - latency, out.end(), 0.0f);
        }
        return out;
    }
}

//==============================================================================
float StemSeparator::selfTest()
{
    juce::Random r (3);
    auto randomTensor = [&r] (std::vector<int> dims)
    {
        Tensor t;
        t.dims = dims;
        size_t n = 1;
        for (int d : dims) n *= (size_t) d;
        t.data.resize (n);
        for (auto& v : t.data) v = r.nextFloat() * 2.0f - 1.0f;
        return t;
    };

    float maxErr = 0.0f;
    const int ci = 3, co = 5, h = 12, w = 10;
    Image in (ci, h, w);
    for (auto& v : in.data) v = r.nextFloat() * 2.0f - 1.0f;

    // Conv2d 5x5 paso 2
    {
        const auto wt = randomTensor ({ co, ci, 5, 5 }), b = randomTensor ({ co });
        const auto fast = conv5s2 (in, wt, b);
        for (int o = 0; o < co; ++o)
            for (int oy = 0; oy < h / 2; ++oy)
                for (int ox = 0; ox < w / 2; ++ox)
                {
                    double s = b.data[(size_t) o];
                    for (int c = 0; c < ci; ++c)
                        for (int ky = 0; ky < 5; ++ky)
                            for (int kx = 0; kx < 5; ++kx)
                            {
                                const int iy = oy * 2 - 2 + ky, ix = ox * 2 - 2 + kx;
                                if (iy >= 0 && iy < h && ix >= 0 && ix < w)
                                    s += in.plane (c)[iy * w + ix] * wt.data[(((size_t) o * ci + c) * 5 + ky) * 5 + kx];
                            }
                    maxErr = juce::jmax (maxErr, (float) std::abs (s - fast.plane (o)[oy * (w / 2) + ox]));
                }
    }

    // ConvTranspose2d 5x5 paso 2 (pesos [Ci][Co][5][5])
    {
        const auto wt = randomTensor ({ ci, co, 5, 5 }), b = randomTensor ({ co });
        std::vector<float> wtT ((size_t) co * 25 * ci);
        for (int a = 0; a < ci; ++a)
            for (int o = 0; o < co; ++o)
                for (int k = 0; k < 25; ++k)
                    wtT[((size_t) o * 25 + (size_t) k) * (size_t) ci + (size_t) a] = wt.data[((size_t) a * co + (size_t) o) * 25 + (size_t) k];

        const auto fast = convT5s2 (in, wtT, b, co);
        std::vector<double> ref ((size_t) co * h * 2 * w * 2, 0.0);
        for (int o = 0; o < co; ++o)
            for (size_t i = 0; i < (size_t) h * 2 * w * 2; ++i)
                ref[(size_t) o * h * 2 * w * 2 + i] = b.data[(size_t) o];
        for (int c = 0; c < ci; ++c)
            for (int iy = 0; iy < h; ++iy)
                for (int ix = 0; ix < w; ++ix)
                    for (int o = 0; o < co; ++o)
                        for (int ky = 0; ky < 5; ++ky)
                            for (int kx = 0; kx < 5; ++kx)
                            {
                                const int oy = iy * 2 - 2 + ky, ox = ix * 2 - 2 + kx;
                                if (oy >= 0 && oy < h * 2 && ox >= 0 && ox < w * 2)
                                    ref[((size_t) o * h * 2 + (size_t) oy) * w * 2 + (size_t) ox]
                                        += in.plane (c)[iy * w + ix] * wt.data[(((size_t) c * co + o) * 5 + ky) * 5 + kx];
                            }
        for (size_t i = 0; i < ref.size(); ++i)
            maxErr = juce::jmax (maxErr, (float) std::abs (ref[i] - fast.data[i]));
    }

    // STFT -> ISTFT devuelve la senal
    {
        std::array<std::vector<float>, 2> x;
        const int len = 20000;
        for (auto& ch : x)
        {
            ch.resize ((size_t) len);
            for (auto& v : ch) v = r.nextFloat() * 2.0f - 1.0f;
        }
        const auto s = stft (x, len);
        const auto y = istft (s.mag[0], s.phase[0], s.frames, len);
        for (int i = 0; i < len; ++i)
            maxErr = juce::jmax (maxErr, std::abs (y[(size_t) i] - x[0][(size_t) i]));
    }

    return maxErr;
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

juce::File StemSeparator::findModelFile()
{
    return findPluginResource ("larsnet.bsnn");
}

bool StemSeparator::separate (const juce::AudioBuffer<float>& input, double sampleRate, Stems& out,
                              const std::function<bool (float)>& progress, juce::String* error)
{
    juce::String err;
    const auto modelFile = findModelFile();
    if (! modelFile.existsAsFile())
    {
        if (error != nullptr) *error = "no se encuentra larsnet.bsnn";
        return false;
    }

    const int numChannels = input.getNumChannels();
    const int length = input.getNumSamples();
    if (numChannels <= 0 || length < nfft)
    {
        if (error != nullptr) *error = "audio demasiado corto";
        return false;
    }

    // 1. Estereo a 44,1 kHz
    const double ratio = sampleRate / modelRate;
    const bool needResample = std::abs (ratio - 1.0) > 1.0e-6;
    std::array<std::vector<float>, 2> x;
    for (int ch = 0; ch < 2; ++ch)
    {
        const float* src = input.getReadPointer (juce::jmin (ch, numChannels - 1));
        x[(size_t) ch] = needResample ? resample (src, length, ratio) : std::vector<float> (src, src + length);
    }

    const int modelLength = (int) x[0].size();
    if (modelLength < nfft)
        return false;

    // 2. Espectro
    const auto spec = stft (x, modelLength);
    const int frames = spec.frames;
    const int chunks = (frames + netT - 1) / netT;
    const std::string netNames[NumStems] = { "kick", "snare", "toms", "hihat", "cymbals" };

    // 3. Una mascara por red (guardadas en 16 bits para ahorrar memoria)
    std::array<std::array<std::vector<juce::uint16>, 2>, NumStems> masks;
    int done = 0;
    const int totalUnits = NumStems * chunks + 1;

    for (int s = 0; s < NumStems; ++s)
    {
        UNet net;
        if (! loadNet (modelFile, netNames[s], net.t, err))
        {
            if (error != nullptr) *error = err;
            return false;
        }
        net.prepare();

        for (auto& m : masks[(size_t) s])
            m.assign ((size_t) numBins * frames, 0);

        for (int c = 0; c < chunks; ++c)
        {
            Image block (2, netF, netT);
            const int t0 = c * netT;
            for (int ch = 0; ch < 2; ++ch)
                for (int f = 0; f < netF; ++f)
                {
                    float* dst = block.plane (ch) + (size_t) f * netT;
                    const float* src = spec.mag[(size_t) ch].data() + (size_t) f * frames;
                    for (int t = 0; t < netT && t0 + t < frames; ++t)
                        dst[t] = src[t0 + t];
                }

            const auto m = net.mask (block);

            for (int ch = 0; ch < 2; ++ch)
                for (int f = 0; f < netF; ++f)
                {
                    const float* src = m.plane (ch) + (size_t) f * netT;
                    auto* dst = masks[(size_t) s][(size_t) ch].data() + (size_t) f * frames;
                    for (int t = 0; t < netT && t0 + t < frames; ++t)
                        dst[t0 + t] = (juce::uint16) juce::jlimit (0, 65535, (int) std::lround (src[t] * 65535.0f));
                }

            ++done;
            if (progress && ! progress ((float) done / (float) totalUnits))
                return false;
        }
    }

    // 4. Filtro de Wiener: cada pista se queda con su parte de la mezcla (suman el original)
    for (int s = 0; s < NumStems; ++s)
        out[(size_t) s] = std::make_shared<juce::AudioBuffer<float>> (numChannels, length);

    for (int ch = 0; ch < 2 && ch < juce::jmax (2, numChannels); ++ch)
    {
        std::array<std::vector<float>, NumStems> stemMag;
        for (auto& v : stemMag)
            v.assign ((size_t) numBins * frames, 0.0f);

        const auto& mag = spec.mag[(size_t) ch];
        for (size_t i = 0; i < mag.size(); ++i)
        {
            float pred[NumStems], sum = 1.0e-7f;
            for (int s = 0; s < NumStems; ++s)
            {
                pred[s] = mag[i] * (float) masks[(size_t) s][(size_t) ch][i] / 65535.0f;
                sum += pred[s];
            }
            for (int s = 0; s < NumStems; ++s)
                stemMag[(size_t) s][i] = mag[i] * pred[s] / sum;
        }

        std::array<std::vector<float>, NumStems> stemAudio;
        parallelFor (NumStems, [&] (int s)
        {
            auto y = istft (stemMag[(size_t) s], spec.phase[(size_t) ch], frames, modelLength);
            if (needResample)
                y = resample (y.data(), (int) y.size(), 1.0 / ratio);
            stemAudio[(size_t) s] = std::move (y);
        });

        for (int s = 0; s < NumStems; ++s)
        {
            const auto& y = stemAudio[(size_t) s];
            for (int outCh = 0; outCh < numChannels; ++outCh)
            {
                // Mono: se usa el canal izquierdo (las dos copias son iguales)
                if ((numChannels == 1 && ch != 0) || (numChannels >= 2 && outCh != ch))
                    continue;
                auto* dst = out[(size_t) s]->getWritePointer (outCh);
                for (int i = 0; i < length; ++i)
                    dst[i] = i < (int) y.size() ? y[(size_t) i] : 0.0f;
            }
        }
    }

    if (progress)
        progress (1.0f);
    return true;
}

} // namespace bs
