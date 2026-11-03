#include "dsp/DemucsNet.h"
#include "dsp/PluginResources.h"
#include <juce_dsp/juce_dsp.h>
#include <cmath>
#include <mutex>

namespace bs
{

namespace
{
    using namespace netcore;

    // Configuracion del entrenamiento (HTDemucs por defecto con 5 fuentes y segmento de 8 s)
    constexpr int nfft = 4096, hop = 1024, bins = nfft / 2;   // la red usa 2048 bandas (sin la de Nyquist)
    constexpr int depth = 4, numLayers = 5;
    constexpr int dim = 384, heads = 8, headDim = dim / heads;
    constexpr int sources = DemucsNet::numSources;

    /** Mapa de rasgos [canal][fila][columna]: rama de frecuencia [C][F][T], rama de tiempo y
        secuencias del transformer [C][1][N]. */
    struct Map
    {
        int c = 0, f = 0, t = 0;
        std::vector<float> d;

        Map() = default;
        Map (int ch, int rows, int cols) : c (ch), f (rows), t (cols), d ((size_t) ch * (size_t) rows * (size_t) cols, 0.0f) {}
        size_t plane() const               { return (size_t) f * (size_t) t; }
        float* ch (int i)                  { return d.data() + (size_t) i * plane(); }
        const float* ch (int i) const      { return d.data() + (size_t) i * plane(); }
        std::vector<int> dims4() const     { return { 1, c, f, t }; }
        std::vector<int> dims3() const     { return { 1, c, t }; }
    };

    /** C[M x N] += A[M x K] * B[K x N], repartido en hilos por columnas. */
    void matmul (int M, int N, int K, const float* A, const float* B, float* C)
    {
        constexpr int block = 128;
        const int tasks = (N + block - 1) / block;
        parallelFor (tasks, [&] (int task)
        {
            const int n0 = task * block, nb = juce::jmin (block, N - n0);
            gemm (M, nb, K, A, B + n0, N, C + n0, N);
        });
    }

    void fillBias (Map& m, const Tensor& b)
    {
        for (int i = 0; i < m.c; ++i)
            std::fill (m.ch (i), m.ch (i) + m.plane(), b.data[(size_t) i]);
    }

    /** Convolucion como producto de matrices, por trozos de posiciones de salida repartidos en
        hilos. fetch (c, j, p0, n, dst) escribe en dst la entrada del canal c y el elemento j del
        nucleo para las posiciones de salida p0 .. p0+n-1. Pesos [Co][Ci * taps]. */
    template <typename Fetch>
    void convGemm (Map& out, const float* w, int ci, int taps, Fetch&& fetch)
    {
        const size_t n = out.plane();
        const int K = ci * taps;
        const size_t block = (size_t) juce::jlimit (64, 4096, 262144 / K);
        const int tasks = (int) ((n + block - 1) / block);
        parallelFor (tasks, [&] (int task)
        {
            const size_t p0 = (size_t) task * block, nb = std::min (block, n - p0);
            std::vector<float> col ((size_t) K * nb);
            for (int row = 0; row < K; ++row)
                fetch (row / taps, row % taps, p0, nb, col.data() + (size_t) row * nb);
            gemm (out.c, (int) nb, K, w, col.data(), (int) nb, out.d.data() + p0, (int) n);
        });
    }

    /** Convolucion 1x1 (y las capas lineales del transformer). Pesos [Co][Ci]. */
    Map conv1x1 (const Map& x, const Tensor& w, const Tensor& b)
    {
        Map out (w.dims[0], x.f, x.t);
        fillBias (out, b);
        matmul (out.c, (int) x.plane(), x.c, w.data.data(), x.d.data(), out.d.data());
        return out;
    }

    /** Convolucion a lo largo de las columnas (tiempo), fila a fila. Pesos [Co][Ci][k].
        Lo que cae fuera de la entrada cuenta como cero. */
    Map convAlongT (const Map& x, const Tensor& w, const Tensor& b, int k, int stride, int pad, int dil, int tout)
    {
        Map out (w.dims[0], x.f, tout);
        fillBias (out, b);
        convGemm (out, w.data.data(), x.c, k, [&] (int c, int j, size_t p0, size_t n, float* dst)
        {
            const float* src = x.ch (c);
            for (size_t q = 0; q < n; ++q)
            {
                const size_t p = p0 + q;
                const int r = (int) (p / (size_t) tout), o = (int) (p % (size_t) tout);
                const int i = o * stride - pad + j * dil;
                dst[q] = (i >= 0 && i < x.t) ? src[(size_t) r * (size_t) x.t + (size_t) i] : 0.0f;
            }
        });
        return out;
    }

    /** Convolucion a lo largo de las filas (frecuencia). Pesos [Co][Ci][k][1]. */
    Map convAlongF (const Map& x, const Tensor& w, const Tensor& b, int k, int stride, int pad)
    {
        const int fout = (x.f + 2 * pad - k) / stride + 1;
        Map out (w.dims[0], fout, x.t);
        fillBias (out, b);
        convGemm (out, w.data.data(), x.c, k, [&] (int c, int j, size_t p0, size_t n, float* dst)
        {
            const float* src = x.ch (c);
            for (size_t q = 0; q < n; ++q)
            {
                const size_t p = p0 + q;
                const int r = (int) (p / (size_t) x.t), o = (int) (p % (size_t) x.t);
                const int i = r * stride - pad + j;
                dst[q] = (i >= 0 && i < x.f) ? src[(size_t) i * (size_t) x.t + (size_t) o] : 0.0f;
            }
        });
        return out;
    }

    /** Convolucion 3x3 con relleno 1 (decodificador de frecuencia). Pesos [Co][Ci][3][3]. */
    Map conv3x3 (const Map& x, const Tensor& w, const Tensor& b)
    {
        Map out (w.dims[0], x.f, x.t);
        fillBias (out, b);
        convGemm (out, w.data.data(), x.c, 9, [&] (int c, int j, size_t p0, size_t n, float* dst)
        {
            const float* src = x.ch (c);
            const int ky = j / 3, kx = j % 3;
            for (size_t q = 0; q < n; ++q)
            {
                const size_t p = p0 + q;
                const int r = (int) (p / (size_t) x.t) - 1 + ky, o = (int) (p % (size_t) x.t) - 1 + kx;
                dst[q] = (r >= 0 && r < x.f && o >= 0 && o < x.t) ? src[(size_t) r * (size_t) x.t + (size_t) o] : 0.0f;
            }
        });
        return out;
    }

    /** ConvTranspose de nucleo 8 y paso 4 a lo largo de las filas (frecuencia) o de las columnas
        (tiempo), quitando 2 posiciones al principio y dejando outLen. wt: pesos como [Co*8][Ci]. */
    Map convTranspose (const Map& x, const std::vector<float>& wt, const Tensor& b, int co, bool alongF, int outLen)
    {
        constexpr int k = 8, stride = 4, crop = 2;
        const int A = alongF ? x.f : x.t, inner = alongF ? x.t : 1;
        Map out = alongF ? Map (co, outLen, x.t) : Map (co, 1, outLen);
        fillBias (out, b);

        // Bloques a lo largo del eje; dos bloques vecinos escriben en salidas comunes, asi que primero
        // los pares y despues los impares (nunca dos hilos en la misma salida).
        const int blockA = juce::jmax (2, 4096 / inner);
        const int blocks = (A + blockA - 1) / blockA;
        for (int phase = 0; phase < 2; ++phase)
            parallelFor ((blocks + 1 - phase) / 2, [&] (int bi)
            {
                const int a0 = (bi * 2 + phase) * blockA, a1 = juce::jmin (A, a0 + blockA);
                const int nb = (a1 - a0) * inner;
                std::vector<float> cols ((size_t) co * k * (size_t) nb, 0.0f);
                gemm (co * k, nb, x.c, wt.data(), x.d.data() + (size_t) a0 * (size_t) inner, (int) x.plane(), cols.data(), nb);

                for (int o = 0; o < co; ++o)
                    for (int kk = 0; kk < k; ++kk)
                    {
                        const float* src = cols.data() + ((size_t) o * k + (size_t) kk) * (size_t) nb;
                        float* dst = out.ch (o);
                        for (int a = a0; a < a1; ++a)
                        {
                            const int ao = a * stride + kk - crop;
                            if (ao < 0 || ao >= outLen)
                                continue;
                            float* line = dst + (size_t) ao * (size_t) inner;
                            const float* s = src + (size_t) (a - a0) * (size_t) inner;
                            for (int i = 0; i < inner; ++i)
                                line[i] += s[i];
                        }
                    }
            });
        return out;
    }

    void gelu (Map& x)
    {
        const size_t n = x.d.size(), block = 65536;
        parallelFor ((int) ((n + block - 1) / block), [&] (int task)
        {
            const size_t i1 = std::min (n, (size_t) (task + 1) * block);
            for (size_t i = (size_t) task * block; i < i1; ++i)
            {
                const float v = x.d[i];
                x.d[i] = 0.5f * v * (1.0f + std::erf (v * 0.70710678118654752f));
            }
        });
    }

    /** GLU sobre los canales: primera mitad * sigmoide (segunda mitad). */
    Map glu (const Map& x)
    {
        const int h = x.c / 2;
        Map out (h, x.f, x.t);
        parallelFor (h, [&] (int c)
        {
            const float* a = x.ch (c);
            const float* g = x.ch (c + h);
            float* o = out.ch (c);
            for (size_t i = 0; i < x.plane(); ++i)
                o[i] = a[i] / (1.0f + std::exp (-g[i]));
        });
        return out;
    }

    /** GroupNorm de un grupo, por separado en cada fila (las DConv de la rama de frecuencia tratan
        cada banda como una secuencia aparte; en la rama de tiempo hay una sola fila). */
    void groupNormRows (Map& x, const Tensor& g, const Tensor& b)
    {
        parallelFor (x.f, [&] (int r)
        {
            double s = 0.0;
            for (int c = 0; c < x.c; ++c)
            {
                const float* p = x.ch (c) + (size_t) r * (size_t) x.t;
                for (int i = 0; i < x.t; ++i) s += p[i];
            }
            const double n = (double) x.c * x.t, mean = s / n;
            double v = 0.0;
            for (int c = 0; c < x.c; ++c)
            {
                const float* p = x.ch (c) + (size_t) r * (size_t) x.t;
                for (int i = 0; i < x.t; ++i) v += (p[i] - mean) * (p[i] - mean);
            }
            const double inv = 1.0 / std::sqrt (v / n + 1.0e-5);
            for (int c = 0; c < x.c; ++c)
            {
                float* p = x.ch (c) + (size_t) r * (size_t) x.t;
                const float sc = (float) inv * g.data[(size_t) c], sh = b.data[(size_t) c] - (float) (mean * inv) * g.data[(size_t) c];
                for (int i = 0; i < x.t; ++i) p[i] = p[i] * sc + sh;
            }
        });
    }

    /** x += scale[c] * y */
    void addScaled (Map& x, const Map& y, const Tensor& scale)
    {
        parallelFor (x.c, [&] (int c)
        {
            float* a = x.ch (c);
            const float* b = y.ch (c);
            const float s = scale.data[(size_t) c];
            for (size_t i = 0; i < x.plane(); ++i) a[i] += s * b[i];
        });
    }

    void addInPlace (Map& x, const Map& y)
    {
        jassert (x.d.size() == y.d.size());
        for (size_t i = 0; i < x.d.size(); ++i) x.d[i] += y.d[i];
    }

    //==============================================================================
    // Transformer: secuencias [C][1][N] (cada columna es una posicion)

    /** LayerNorm de cada posicion sobre los canales. */
    Map layerNorm (const Map& x, const Tensor& g, const Tensor& b)
    {
        Map out (x.c, 1, x.t);
        constexpr int block = 256;
        parallelFor ((x.t + block - 1) / block, [&] (int task)
        {
            const int i0 = task * block, n = juce::jmin (block, x.t - i0);
            std::vector<double> mean ((size_t) n, 0.0), var ((size_t) n, 0.0);
            for (int c = 0; c < x.c; ++c)
                for (int i = 0; i < n; ++i) mean[(size_t) i] += x.ch (c)[i0 + i];
            for (auto& m : mean) m /= x.c;
            for (int c = 0; c < x.c; ++c)
                for (int i = 0; i < n; ++i)
                {
                    const double d = x.ch (c)[i0 + i] - mean[(size_t) i];
                    var[(size_t) i] += d * d;
                }
            for (int i = 0; i < n; ++i) var[(size_t) i] = 1.0 / std::sqrt (var[(size_t) i] / x.c + 1.0e-5);
            for (int c = 0; c < x.c; ++c)
                for (int i = 0; i < n; ++i)
                    out.ch (c)[i0 + i] = (float) ((x.ch (c)[i0 + i] - mean[(size_t) i]) * var[(size_t) i]) * g.data[(size_t) c] + b.data[(size_t) c];
        });
        return out;
    }

    /** GroupNorm de un grupo sobre toda la secuencia (norm_out de cada capa). */
    void groupNormAll (Map& x, const Tensor& g, const Tensor& b)
    {
        double s = 0.0;
        for (float v : x.d) s += v;
        const double mean = s / (double) x.d.size();
        double v2 = 0.0;
        for (float v : x.d) v2 += (v - mean) * (v - mean);
        const double inv = 1.0 / std::sqrt (v2 / (double) x.d.size() + 1.0e-5);
        parallelFor (x.c, [&] (int c)
        {
            float* p = x.ch (c);
            const float sc = (float) inv * g.data[(size_t) c], sh = b.data[(size_t) c] - (float) (mean * inv) * g.data[(size_t) c];
            for (size_t i = 0; i < x.plane(); ++i) p[i] = p[i] * sc + sh;
        });
    }

    /** Atencion de varias cabezas (nn.MultiheadAttention): consultas de q, claves y valores de kv. */
    Map attention (const Map& q, const Map& kv, const Tensor& inW, const Tensor& inB, const Tensor& outW, const Tensor& outB)
    {
        const int C = q.c, nq = q.t, nk = kv.t;
        Map Q (C, 1, nq), K (C, 1, nk), V (C, 1, nk);
        for (int c = 0; c < C; ++c)
        {
            std::fill (Q.ch (c), Q.ch (c) + nq, inB.data[(size_t) c]);
            std::fill (K.ch (c), K.ch (c) + nk, inB.data[(size_t) (C + c)]);
            std::fill (V.ch (c), V.ch (c) + nk, inB.data[(size_t) (2 * C + c)]);
        }
        matmul (C, nq, C, inW.data.data(), q.d.data(), Q.d.data());
        matmul (C, nk, C, inW.data.data() + (size_t) C * C, kv.d.data(), K.d.data());
        matmul (C, nk, C, inW.data.data() + (size_t) 2 * C * C, kv.d.data(), V.d.data());

        // Consultas (ya escaladas) y valores por posicion: [N][C]
        const float scale = 1.0f / std::sqrt ((float) headDim);
        std::vector<float> QT ((size_t) nq * C), VT ((size_t) nk * C);
        parallelFor (C, [&] (int c)
        {
            for (int i = 0; i < nq; ++i) QT[(size_t) i * C + (size_t) c] = Q.ch (c)[i] * scale;
            for (int i = 0; i < nk; ++i) VT[(size_t) i * C + (size_t) c] = V.ch (c)[i];
        });

        Map att (C, 1, nq);
        constexpr int rows = 32;
        const int blocks = (nq + rows - 1) / rows;
        parallelFor (heads * blocks, [&] (int task)
        {
            const int h = task / blocks, r0 = (task % blocks) * rows, nr = juce::jmin (rows, nq - r0);
            std::vector<float> a ((size_t) nr * headDim), s ((size_t) nr * nk, 0.0f), o ((size_t) nr * headDim, 0.0f);
            for (int r = 0; r < nr; ++r)
                for (int dd = 0; dd < headDim; ++dd)
                    a[(size_t) r * headDim + (size_t) dd] = QT[(size_t) (r0 + r) * C + (size_t) (h * headDim + dd)];

            gemm (nr, nk, headDim, a.data(), K.ch (h * headDim), nk, s.data(), nk);

            for (int r = 0; r < nr; ++r)
            {
                float* row = s.data() + (size_t) r * nk;
                float mx = row[0];
                for (int i = 1; i < nk; ++i) mx = juce::jmax (mx, row[i]);
                double sum = 0.0;
                for (int i = 0; i < nk; ++i) { row[i] = std::exp (row[i] - mx); sum += row[i]; }
                const float inv = (float) (1.0 / sum);
                for (int i = 0; i < nk; ++i) row[i] *= inv;
            }

            gemm (nr, headDim, nk, s.data(), VT.data() + (size_t) h * headDim, C, o.data(), headDim);

            for (int r = 0; r < nr; ++r)
                for (int dd = 0; dd < headDim; ++dd)
                    att.ch (h * headDim + dd)[r0 + r] = o[(size_t) r * headDim + (size_t) dd];
        });

        return conv1x1 (att, outW, outB);
    }

    //==============================================================================
    // Transformadas (como torch.stft / torch.istft con normalized=True)

    std::vector<float> hannPeriodic()
    {
        std::vector<float> w ((size_t) nfft);
        for (int i = 0; i < nfft; ++i)
            w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / nfft));
        return w;
    }

    /** Convenio de la FFT de JUCE frente al de PyTorch, medido una vez: signo de la parte imaginaria
        de la directa y escala de la inversa (inversa(directa(x)) = escala * x). */
    struct FftConvention
    {
        float imagSign = 1.0f, inverseScale = 1.0f;

        FftConvention()
        {
            juce::dsp::FFT fft (12);
            std::vector<float> buf ((size_t) nfft * 2, 0.0f);
            for (int i = 0; i < nfft; ++i)
                buf[(size_t) i] = (float) std::sin (juce::MathConstants<double>::twoPi * i / nfft);
            fft.performRealOnlyForwardTransform (buf.data());
            imagSign = buf[3] < 0.0f ? 1.0f : -1.0f;   // PyTorch: X[1] = -i N/2

            std::vector<float> x ((size_t) nfft * 2, 0.0f);
            for (int i = 0; i < nfft; ++i)
                x[(size_t) i] = (float) std::cos (0.37 * i) + (i == 5 ? 1.0f : 0.0f);
            std::vector<float> y (x);
            fft.performRealOnlyForwardTransform (y.data());
            fft.performRealOnlyInverseTransform (y.data());
            double num = 0.0, den = 0.0;
            for (int i = 0; i < nfft; ++i) { num += (double) y[(size_t) i] * x[(size_t) i]; den += (double) x[(size_t) i] * x[(size_t) i]; }
            inverseScale = (float) (den / num);
        }
    };

    const FftConvention& fftConvention()
    {
        static const FftConvention c;
        return c;
    }

    float meanOf (const std::vector<float>& v, double& stdOut)
    {
        double s = 0.0;
        for (float x : v) s += x;
        const double mean = s / (double) v.size();
        double s2 = 0.0;
        for (float x : v) s2 += (x - mean) * (x - mean);
        stdOut = std::sqrt (s2 / (double) (v.size() - 1));   // torch.std: insesgada
        return (float) mean;
    }
}

//==============================================================================
juce::File DemucsNet::findModelFile()
{
    return findPluginResource ("htdemucs_drums.bsnn");
}

const netcore::Tensor& DemucsNet::get (const std::string& name) const
{
    static const Tensor empty;
    const auto it = t.find (name);
    jassert (it != t.end());
    return it != t.end() ? it->second : empty;
}

bool DemucsNet::load (const juce::File& file, juce::String& error)
{
    t.clear();
    transposed.clear();
    if (! loadNet (file, "htdemucs", t, error))
        return false;

    // Todos los tensores que usa la inferencia, y la forma de los que fijan la arquitectura
    std::vector<std::string> needed { "freq_emb.embedding.weight",
                                      "crosstransformer.norm_in.weight", "crosstransformer.norm_in.bias",
                                      "crosstransformer.norm_in_t.weight", "crosstransformer.norm_in_t.bias" };
    for (const std::string br : { "encoder", "tencoder" })
        for (int i = 0; i < depth; ++i)
        {
            const auto p = br + "." + std::to_string (i) + ".";
            for (const char* n : { "conv.weight", "conv.bias", "rewrite.weight", "rewrite.bias" }) needed.push_back (p + n);
            for (int j = 0; j < 2; ++j)
            {
                const auto q = p + "dconv.layers." + std::to_string (j) + ".";
                for (const char* n : { "0.weight", "0.bias", "1.weight", "1.bias", "3.weight", "3.bias", "4.weight", "4.bias", "6.scale" })
                    needed.push_back (q + n);
            }
        }
    for (const std::string br : { "decoder", "tdecoder" })
        for (int i = 0; i < depth; ++i)
            for (const char* n : { "conv_tr.weight", "conv_tr.bias", "rewrite.weight", "rewrite.bias" })
                needed.push_back (br + "." + std::to_string (i) + "." + n);
    for (const std::string lt : { "layers", "layers_t" })
        for (int i = 0; i < numLayers; ++i)
        {
            const auto p = "crosstransformer." + lt + "." + std::to_string (i) + ".";
            const std::string at = i % 2 == 0 ? "self_attn." : "cross_attn.";
            for (const auto& n : { at + "in_proj_weight", at + "in_proj_bias", at + "out_proj.weight", at + "out_proj.bias",
                                   std::string ("linear1.weight"), std::string ("linear1.bias"), std::string ("linear2.weight"),
                                   std::string ("linear2.bias"), std::string ("norm1.weight"), std::string ("norm1.bias"),
                                   std::string ("norm2.weight"), std::string ("norm2.bias"), std::string ("norm_out.weight"),
                                   std::string ("norm_out.bias"), std::string ("gamma_1.scale"), std::string ("gamma_2.scale") })
                needed.push_back (p + n);
            if (i % 2 == 1)
                for (const char* n : { "norm3.weight", "norm3.bias" }) needed.push_back (p + n);
        }

    for (const auto& n : needed)
        if (t.find (n) == t.end())
        {
            error = "al modelo le falta " + juce::String (n);
            return false;
        }

    const std::pair<const char*, std::vector<int>> shapes[] = {
        { "encoder.0.conv.weight", { 48, 4, 8, 1 } },
        { "tencoder.0.conv.weight", { 48, 2, 8 } },
        { "decoder.3.conv_tr.weight", { 48, sources * 4, 8, 1 } },
        { "tdecoder.3.conv_tr.weight", { 48, sources * 2, 8 } },
        { "freq_emb.embedding.weight", { 512, 48 } },
        { "crosstransformer.layers.0.linear1.weight", { 1536, dim } },
    };
    for (const auto& [name, dims] : shapes)
        if (get (name).dims != dims)
        {
            error = "el modelo no tiene la arquitectura esperada (" + juce::String (name) + ")";
            return false;
        }

    // ConvTranspose: [Ci][Co][8](1) -> [Co*8][Ci]
    for (const std::string br : { "decoder", "tdecoder" })
        for (int i = 0; i < depth; ++i)
        {
            const auto name = br + "." + std::to_string (i) + ".conv_tr.weight";
            const auto& w = get (name);
            const int ci = w.dims[0], co = w.dims[1], k = w.dims[2];
            auto& dst = transposed[name];
            dst.assign ((size_t) co * k * ci, 0.0f);
            for (int a = 0; a < ci; ++a)
                for (int o = 0; o < co; ++o)
                    for (int kk = 0; kk < k; ++kk)
                        dst[((size_t) o * k + (size_t) kk) * (size_t) ci + (size_t) a] = w.data[((size_t) a * co + (size_t) o) * k + (size_t) kk];
        }

    return true;
}

void DemucsNet::forward (const Stereo& mix, Output& out, const Trace& trace) const
{
    const int L = segmentLength;
    const int T = (L + hop - 1) / hop;                  // 345 tramas
    const auto window = hannPeriodic();
    const auto& fc = fftConvention();
    const float norm = 1.0f / std::sqrt ((float) nfft);  // normalized=True
    auto emit = [&trace] (const std::string& name, const std::vector<int>& dims, const Map& m)
    {
        if (trace) trace (name, dims, m.d.data());
    };

    // 1. Espectro (HTDemucs._spec): relleno por reflexion de 1536 a cada lado (mas lo que falte
    //    para T tramas enteras); la trama t empieza en t*hop del audio rellenado.
    Map x (4, bins, T);   // [canal*2 + (real, imaginaria)][banda][trama]
    {
        const int pad = hop / 2 * 3, padR = pad + T * hop - L;
        for (int ch = 0; ch < 2; ++ch)
        {
            const auto& src = mix[(size_t) ch];
            std::vector<float> s ((size_t) (L + pad + padR));
            for (int i = 0; i < (int) s.size(); ++i)
            {
                int j = i - pad;
                if (j < 0) j = -j;
                else if (j >= L) j = 2 * (L - 1) - j;
                s[(size_t) i] = src[(size_t) j];
            }

            parallelFor (T, [&] (int fr)
            {
                juce::dsp::FFT fft (12);
                std::vector<float> buf ((size_t) nfft * 2, 0.0f);
                for (int i = 0; i < nfft; ++i)
                    buf[(size_t) i] = s[(size_t) (fr * hop + i)] * window[(size_t) i];
                fft.performRealOnlyForwardTransform (buf.data(), true);
                for (int k = 0; k < bins; ++k)
                {
                    x.ch (ch * 2)[(size_t) k * T + (size_t) fr] = buf[(size_t) (2 * k)] * norm;
                    x.ch (ch * 2 + 1)[(size_t) k * T + (size_t) fr] = buf[(size_t) (2 * k + 1)] * norm * fc.imagSign;
                }
            });
        }
    }

    // 2. Normalizacion de las dos entradas
    double stdF = 0.0, stdT = 0.0;
    const float meanF = meanOf (x.d, stdF);
    for (auto& v : x.d) v = (float) ((v - meanF) / (1.0e-5 + stdF));

    Map xt (2, 1, L);
    std::copy (mix[0].begin(), mix[0].begin() + L, xt.ch (0));
    std::copy (mix[1].begin(), mix[1].begin() + L, xt.ch (1));
    const float meanT = meanOf (xt.d, stdT);
    for (auto& v : xt.d) v = (float) ((v - meanT) / (1.0e-5 + stdT));

    // 3. Codificadores (rama de tiempo y de frecuencia)
    auto dconv = [this] (Map& y, const std::string& p)
    {
        for (int j = 0; j < 2; ++j)
        {
            const auto q = p + "dconv.layers." + std::to_string (j) + ".";
            const int dil = 1 << j;
            Map h = convAlongT (y, get (q + "0.weight"), get (q + "0.bias"), 3, 1, dil, dil, y.t);
            groupNormRows (h, get (q + "1.weight"), get (q + "1.bias"));
            gelu (h);
            h = conv1x1 (h, get (q + "3.weight"), get (q + "3.bias"));
            groupNormRows (h, get (q + "4.weight"), get (q + "4.bias"));
            addScaled (y, glu (h), get (q + "6.scale"));
        }
    };

    std::vector<Map> saved, savedT;
    std::vector<int> lengthsT;
    for (int i = 0; i < depth; ++i)
    {
        {
            const auto p = "tencoder." + std::to_string (i) + ".";
            lengthsT.push_back (xt.t);
            const int tout = (xt.t + 3) / 4;   // relleno a multiplo de 4 + conv de nucleo 8, paso 4, relleno 2
            Map y = convAlongT (xt, get (p + "conv.weight"), get (p + "conv.bias"), 8, 4, 2, 1, tout);
            gelu (y);
            dconv (y, p);
            xt = glu (conv1x1 (y, get (p + "rewrite.weight"), get (p + "rewrite.bias")));
            emit ("tencoder." + std::to_string (i) + ".out", xt.dims3(), xt);
            savedT.push_back (xt);
        }
        {
            const auto p = "encoder." + std::to_string (i) + ".";
            Map y = convAlongF (x, get (p + "conv.weight"), get (p + "conv.bias"), 8, 4, 2);
            gelu (y);
            dconv (y, p);
            x = glu (conv1x1 (y, get (p + "rewrite.weight"), get (p + "rewrite.bias")));
            emit ("encoder." + std::to_string (i) + ".out", x.dims4(), x);

            if (i == 0)   // incrustacion de frecuencia: 0,2 * 10 * peso[f][c]
            {
                const auto& e = get ("freq_emb.embedding.weight");
                for (int c = 0; c < x.c; ++c)
                    for (int f = 0; f < x.f; ++f)
                    {
                        const float v = 2.0f * e.data[(size_t) f * (size_t) x.c + (size_t) c];
                        float* row = x.ch (c) + (size_t) f * (size_t) x.t;
                        for (int k = 0; k < x.t; ++k) row[k] += v;
                    }
            }
            saved.push_back (x);
        }
    }

    // 4. Transformer cruzado entre las dos ramas
    {
        const int Fr = x.f, T1 = x.t, n1 = Fr * T1, n2 = xt.t;
        Map a (dim, 1, n1);   // posiciones de frecuencia en orden (trama, banda)
        for (int c = 0; c < dim; ++c)
            for (int f = 0; f < Fr; ++f)
                for (int k = 0; k < T1; ++k)
                    a.ch (c)[k * Fr + f] = x.ch (c)[(size_t) f * (size_t) T1 + (size_t) k];

        const std::string pre = "crosstransformer.";
        a = layerNorm (a, get (pre + "norm_in.weight"), get (pre + "norm_in.bias"));
        {
            // incrustacion de posicion 2D (create_2d_sin_embedding): mitad para la trama, mitad para la banda
            const int half = dim / 2;
            for (int j = 0; j < half / 2; ++j)
            {
                const float div = std::exp ((float) (2 * j) * (float) (-(std::log (10000.0) / half)));
                for (int k = 0; k < T1; ++k)
                    for (int f = 0; f < Fr; ++f)
                    {
                        const int n = k * Fr + f;
                        a.ch (2 * j)[n] += std::sin ((float) k * div);
                        a.ch (2 * j + 1)[n] += std::cos ((float) k * div);
                        a.ch (half + 2 * j)[n] += std::sin ((float) f * div);
                        a.ch (half + 2 * j + 1)[n] += std::cos ((float) f * div);
                    }
            }
        }

        Map b = xt;
        b = layerNorm (b, get (pre + "norm_in_t.weight"), get (pre + "norm_in_t.bias"));
        {
            // incrustacion de posicion 1D (create_sin_embedding): coseno y seno
            const int half = dim / 2;
            for (int j = 0; j < half; ++j)
            {
                const float period = std::pow (10000.0f, (float) j / (float) (half - 1));
                for (int k = 0; k < n2; ++k)
                {
                    const float ph = (float) k / period;
                    b.ch (j)[k] += std::cos (ph);
                    b.ch (half + j)[k] += std::sin (ph);
                }
            }
        }

        auto feedForward = [this] (const Map& y, const std::string& p)
        {
            Map h = conv1x1 (y, get (p + "linear1.weight"), get (p + "linear1.bias"));
            gelu (h);
            return conv1x1 (h, get (p + "linear2.weight"), get (p + "linear2.bias"));
        };

        auto layer = [&] (Map& q, const Map* kv, const std::string& p)
        {
            if (kv == nullptr)
            {
                const Map n1m = layerNorm (q, get (p + "norm1.weight"), get (p + "norm1.bias"));
                addScaled (q, attention (n1m, n1m, get (p + "self_attn.in_proj_weight"), get (p + "self_attn.in_proj_bias"),
                                         get (p + "self_attn.out_proj.weight"), get (p + "self_attn.out_proj.bias")),
                           get (p + "gamma_1.scale"));
                addScaled (q, feedForward (layerNorm (q, get (p + "norm2.weight"), get (p + "norm2.bias")), p), get (p + "gamma_2.scale"));
            }
            else
            {
                const Map n1m = layerNorm (q, get (p + "norm1.weight"), get (p + "norm1.bias"));
                const Map n2m = layerNorm (*kv, get (p + "norm2.weight"), get (p + "norm2.bias"));
                addScaled (q, attention (n1m, n2m, get (p + "cross_attn.in_proj_weight"), get (p + "cross_attn.in_proj_bias"),
                                         get (p + "cross_attn.out_proj.weight"), get (p + "cross_attn.out_proj.bias")),
                           get (p + "gamma_1.scale"));
                addScaled (q, feedForward (layerNorm (q, get (p + "norm3.weight"), get (p + "norm3.bias")), p), get (p + "gamma_2.scale"));
            }
            groupNormAll (q, get (p + "norm_out.weight"), get (p + "norm_out.bias"));
        };

        for (int i = 0; i < numLayers; ++i)
        {
            const auto pf = pre + "layers." + std::to_string (i) + ".";
            const auto pt = pre + "layers_t." + std::to_string (i) + ".";
            if (i % 2 == 0)
            {
                layer (a, nullptr, pf);
                layer (b, nullptr, pt);
            }
            else
            {
                const Map old = a;
                layer (a, &b, pf);
                layer (b, &old, pt);
            }
        }

        for (int c = 0; c < dim; ++c)
            for (int f = 0; f < Fr; ++f)
                for (int k = 0; k < T1; ++k)
                    x.ch (c)[(size_t) f * (size_t) T1 + (size_t) k] = a.ch (c)[k * Fr + f];
        xt = std::move (b);
        emit ("crosstransformer.out.0", x.dims4(), x);
        emit ("crosstransformer.out.1", xt.dims3(), xt);
    }

    // 5. Decodificadores
    for (int i = 0; i < depth; ++i)
    {
        const bool last = i == depth - 1;
        {
            const auto p = "decoder." + std::to_string (i) + ".";
            addInPlace (x, saved.back());
            saved.pop_back();
            const Map y = glu (conv3x3 (x, get (p + "rewrite.weight"), get (p + "rewrite.bias")));
            const auto& wt = transposed.at (p + "conv_tr.weight");
            const auto& bias = get (p + "conv_tr.bias");
            x = convTranspose (y, wt, bias, (int) bias.size(), true, y.f * 4);
            if (! last) gelu (x);
            emit (p + "out.0", x.dims4(), x);
            emit (p + "out.1", y.dims4(), y);
        }
        {
            const auto p = "tdecoder." + std::to_string (i) + ".";
            addInPlace (xt, savedT.back());
            savedT.pop_back();
            const int length = lengthsT.back();
            lengthsT.pop_back();
            const Map y = glu (convAlongT (xt, get (p + "rewrite.weight"), get (p + "rewrite.bias"), 3, 1, 1, 1, xt.t));
            const auto& wt = transposed.at (p + "conv_tr.weight");
            const auto& bias = get (p + "conv_tr.bias");
            xt = convTranspose (y, wt, bias, (int) bias.size(), false, length);
            if (! last) gelu (xt);
            emit (p + "out.0", xt.dims3(), xt);
            emit (p + "out.1", y.dims3(), y);
        }
    }

    // 6. Espectro de cada pista -> audio (HTDemucs._ispec) y suma con la rama de tiempo
    {
        // Envolvente de la ventana: torch.istft divide por la suma de ventanas al cuadrado de todas
        // las tramas, tambien las 2 de relleno a cada lado. Muestra i <-> posicion 3584 + i.
        const int offset = 2 * hop + hop / 2 * 3, frames = T + 4;
        std::vector<float> env ((size_t) L, 0.0f);
        for (int m = 0; m < frames; ++m)
            for (int q = 0; q < nfft; ++q)
            {
                const int i = m * hop + q - offset;
                if (i >= 0 && i < L) env[(size_t) i] += window[(size_t) q] * window[(size_t) q];
            }

        const float unnorm = std::sqrt ((float) nfft) * fc.inverseScale;
        parallelFor (sources * 2, [&] (int task)
        {
            const int s = task / 2, ch = task % 2;
            const float* re = x.ch (s * 4 + ch * 2);
            const float* im = x.ch (s * 4 + ch * 2 + 1);
            std::vector<float> acc ((size_t) L, 0.0f), buf ((size_t) nfft * 2);
            juce::dsp::FFT fft (12);

            for (int fr = 0; fr < T; ++fr)
            {
                std::fill (buf.begin(), buf.end(), 0.0f);
                for (int k = 0; k < bins; ++k)
                {
                    const float r = (float) (re[(size_t) k * T + (size_t) fr] * stdF + meanF);
                    const float j = (float) (im[(size_t) k * T + (size_t) fr] * stdF + meanF) * fc.imagSign;
                    buf[(size_t) (2 * k)] = r;
                    buf[(size_t) (2 * k + 1)] = j;
                    if (k > 0)
                    {
                        buf[(size_t) (2 * (nfft - k))] = r;
                        buf[(size_t) (2 * (nfft - k) + 1)] = -j;
                    }
                }
                buf[1] = 0.0f;   // la inversa real ignora la parte imaginaria de la banda 0
                fft.performRealOnlyInverseTransform (buf.data());

                const int start = (fr + 2) * hop - offset;
                for (int q = 0; q < nfft; ++q)
                {
                    const int i = start + q;
                    if (i >= 0 && i < L) acc[(size_t) i] += buf[(size_t) q] * unnorm * window[(size_t) q];
                }
            }

            auto& dst = out[(size_t) s][(size_t) ch];
            dst.resize ((size_t) L);
            const float* tb = xt.ch (s * 2 + ch);
            for (int i = 0; i < L; ++i)
                dst[(size_t) i] = acc[(size_t) i] / env[(size_t) i] + (float) (tb[i] * stdT + meanT);
        });
    }
}

bool DemucsNet::separate (const Stereo& mix, Output& out, const std::function<bool (float)>& progress) const
{
    const int L = (int) mix[0].size();
    for (auto& s : out)
        for (auto& ch : s) ch.assign ((size_t) L, 0.0f);
    if (L <= 0)
        return true;

    // Como apply_model (split=True, overlap=0.25, transition_power=1)
    const int S = segmentLength, stride = (int) (0.75 * S);
    std::vector<float> weight ((size_t) S);
    for (int i = 0; i < S; ++i)
        weight[(size_t) i] = (float) (i < S / 2 ? i + 1 : S - i) / (float) (S / 2);
    std::vector<float> sumWeight ((size_t) L, 0.0f);

    const int chunks = (L + stride - 1) / stride;
    for (int c = 0; c < chunks; ++c)
    {
        const int offset = c * stride;
        const int len = juce::jmin (S, L - offset);
        const int delta = S - len, start = offset - delta / 2;   // TensorChunk.padded: centrado, con audio vecino

        Stereo seg;
        for (int ch = 0; ch < 2; ++ch)
        {
            seg[(size_t) ch].assign ((size_t) S, 0.0f);
            for (int i = 0; i < S; ++i)
            {
                const int j = start + i;
                if (j >= 0 && j < L) seg[(size_t) ch][(size_t) i] = mix[(size_t) ch][(size_t) j];
            }
        }

        Output y;
        forward (seg, y);

        const int trim = delta / 2;   // center_trim
        for (int s = 0; s < sources; ++s)
            for (int ch = 0; ch < 2; ++ch)
            {
                auto& dst = out[(size_t) s][(size_t) ch];
                const auto& src = y[(size_t) s][(size_t) ch];
                for (int i = 0; i < len; ++i)
                    dst[(size_t) (offset + i)] += weight[(size_t) i] * src[(size_t) (trim + i)];
            }
        for (int i = 0; i < len; ++i)
            sumWeight[(size_t) (offset + i)] += weight[(size_t) i];

        if (progress && ! progress ((float) (c + 1) / (float) (chunks + 1)))
            return false;
    }

    // Normalizar por los pesos y repartir el residuo: las 5 pistas suman la mezcla
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < L; ++i)
        {
            float sum = 0.0f;
            for (int s = 0; s < sources; ++s)
            {
                auto& v = out[(size_t) s][(size_t) ch][(size_t) i];
                v /= sumWeight[(size_t) i];
                sum += v;
            }
            const float r = (mix[(size_t) ch][(size_t) i] - sum) / (float) sources;
            for (int s = 0; s < sources; ++s)
                out[(size_t) s][(size_t) ch][(size_t) i] += r;
        }

    if (progress)
        progress (1.0f);
    return true;
}

} // namespace bs
