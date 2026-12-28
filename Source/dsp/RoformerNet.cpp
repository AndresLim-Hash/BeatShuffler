#include "dsp/RoformerNet.h"
#include "dsp/NetOps.h"
#include "dsp/PluginResources.h"

namespace bs
{

namespace
{
    using namespace netcore;

    constexpr int dim = 256, heads = 8, headDim = 64, inner = heads * headDim;
    constexpr int hop = 1024, frames = RoformerNet::segmentLength / hop + 1;    // 261
    constexpr int numBands = 62, bins = Spectra::bins;
    constexpr int maskHidden = 1024;
    constexpr int sources = RoformerNet::numSources;
    constexpr int strides[] = { 8, 8, 16 };

    /** Cuantas frecuencias lleva cada banda (suman 1025). */
    int bandWidth (int b)
    {
        return b < 24 ? 2 : b < 36 ? 4 : b < 44 ? 12 : b < 52 ? 24 : b < 60 ? 48 : b == 60 ? 128 : 129;
    }

    constexpr int roundUp16 (int n) { return (n + 15) / 16 * 16; }

    /** RMSNorm: cada fila a longitud raiz(dim), por gamma. */
    void rmsNorm (const float* x, int rows, int n, const std::vector<float>& gamma, float* y)
    {
        for (int r = 0; r < rows; ++r, x += n, y += n)
        {
            float s = 0.0f;
            for (int i = 0; i < n; ++i) s += x[i] * x[i];
            const float k = std::sqrt ((float) n) / juce::jmax (std::sqrt (s), 1.0e-12f);
            for (int i = 0; i < n; ++i) y[i] = x[i] * k * gamma[(size_t) i];
        }
    }

    /** Giro de posicion: cos y sen de cada posicion para los 32 pares de una cabeza. */
    struct Rotary
    {
        std::vector<float> c, s;
        Rotary() : c ((size_t) frames * headDim / 2), s (c.size())
        {
            for (int p = 0; p < frames; ++p)
                for (int j = 0; j < headDim / 2; ++j)
                {
                    const double ph = p / std::pow (10000.0, 2.0 * j / headDim);
                    c[(size_t) (p * headDim / 2 + j)] = (float) std::cos (ph);
                    s[(size_t) (p * headDim / 2 + j)] = (float) std::sin (ph);
                }
        }
        void rotate (float* v, int position) const
        {
            const float* cc = c.data() + position * headDim / 2;
            const float* ss = s.data() + position * headDim / 2;
            for (int j = 0; j < headDim / 2; ++j)
            {
                const float a = v[2 * j], b = v[2 * j + 1];
                v[2 * j] = a * cc[j] - b * ss[j];
                v[2 * j + 1] = b * cc[j] + a * ss[j];
            }
        }
    };

    const Rotary& rotary()
    {
        static const Rotary r;
        return r;
    }

    // Exponencial, GELU y tangente hiperbolica de ocho en ocho: con las de la biblioteca, de una en una,
    // se iba en ellas casi la mitad del tiempo. Error relativo del orden de 1e-7, el del propio float.
   #if BEATSHUFFLER_GEMM_AVX2
    BEATSHUFFLER_TARGET_AVX2
    inline __m256 exp8 (__m256 x)    // polinomio de Cephes
    {
        x = _mm256_max_ps (_mm256_min_ps (x, _mm256_set1_ps (88.0f)), _mm256_set1_ps (-87.0f));
        const __m256 n = _mm256_round_ps (_mm256_mul_ps (x, _mm256_set1_ps (1.44269504088896341f)), _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
        x = _mm256_fnmadd_ps (n, _mm256_set1_ps (0.693359375f), x);
        x = _mm256_fnmadd_ps (n, _mm256_set1_ps (-2.12194440e-4f), x);
        __m256 y = _mm256_set1_ps (1.9875691500e-4f);
        for (const float c : { 1.3981999507e-3f, 8.3334519073e-3f, 4.1665795894e-2f, 1.6666665459e-1f, 5.0000001201e-1f })
            y = _mm256_fmadd_ps (y, x, _mm256_set1_ps (c));
        y = _mm256_add_ps (_mm256_fmadd_ps (y, _mm256_mul_ps (x, x), x), _mm256_set1_ps (1.0f));
        const __m256i e = _mm256_slli_epi32 (_mm256_add_epi32 (_mm256_cvtps_epi32 (n), _mm256_set1_epi32 (127)), 23);
        return _mm256_mul_ps (y, _mm256_castsi256_ps (e));
    }

    /** x[i] = exp (x[i] - top); devuelve cuantos hizo. */
    BEATSHUFFLER_TARGET_AVX2
    int expAvx2 (float* x, int n, float top)
    {
        int i = 0;
        for (; i + 8 <= n; i += 8)
            _mm256_storeu_ps (x + i, exp8 (_mm256_sub_ps (_mm256_loadu_ps (x + i), _mm256_set1_ps (top))));
        return i;
    }

    BEATSHUFFLER_TARGET_AVX2
    size_t geluAvx2 (float* x, size_t n)    // erf: Abramowitz y Stegun 7.1.26
    {
        const __m256 one = _mm256_set1_ps (1.0f), signBit = _mm256_set1_ps (-0.0f);
        size_t i = 0;
        for (; i + 8 <= n; i += 8)
        {
            const __m256 v = _mm256_loadu_ps (x + i);
            const __m256 z = _mm256_mul_ps (_mm256_andnot_ps (signBit, v), _mm256_set1_ps (0.70710678118654752f));
            const __m256 t = _mm256_div_ps (one, _mm256_fmadd_ps (z, _mm256_set1_ps (0.3275911f), one));
            __m256 p = _mm256_set1_ps (1.061405429f);
            for (const float c : { -1.453152027f, 1.421413741f, -0.284496736f, 0.254829592f })
                p = _mm256_fmadd_ps (p, t, _mm256_set1_ps (c));
            // Q = 1 - erf (z), sin restar: exacto tambien en las colas
            const __m256 q = _mm256_mul_ps (_mm256_mul_ps (p, t), exp8 (_mm256_sub_ps (_mm256_setzero_ps(), _mm256_mul_ps (z, z))));
            const __m256 half = _mm256_mul_ps (_mm256_set1_ps (0.5f), q);
            const __m256 phi = _mm256_blendv_ps (_mm256_sub_ps (one, half), half, v);    // v < 0: Q/2; si no, 1 - Q/2
            _mm256_storeu_ps (x + i, _mm256_mul_ps (v, phi));
        }
        return i;
    }

    BEATSHUFFLER_TARGET_AVX2
    size_t tanhAvx2 (float* x, size_t n)
    {
        const __m256 one = _mm256_set1_ps (1.0f);
        size_t i = 0;
        for (; i + 8 <= n; i += 8)
        {
            const __m256 e = exp8 (_mm256_mul_ps (_mm256_set1_ps (-2.0f), _mm256_loadu_ps (x + i)));
            _mm256_storeu_ps (x + i, _mm256_div_ps (_mm256_sub_ps (one, e), _mm256_add_ps (one, e)));
        }
        return i;
    }
    bool hasAvx2()
    {
        static const bool yes = juce::SystemStats::hasAVX2() && juce::SystemStats::hasFMA3();
        return yes;
    }
   #endif

    void expMinus (float* x, int n, float top)
    {
        int i = 0;
       #if BEATSHUFFLER_GEMM_AVX2
        if (hasAvx2()) i = expAvx2 (x, n, top);
       #endif
        for (; i < n; ++i) x[i] = std::exp (x[i] - top);
    }

    void geluInPlace (float* x, size_t n)
    {
        size_t i = 0;
       #if BEATSHUFFLER_GEMM_AVX2
        if (hasAvx2()) i = geluAvx2 (x, n);
       #endif
        for (; i < n; ++i)
            x[i] = 0.5f * x[i] * (1.0f + std::erf (x[i] * 0.70710678118654752f));
    }

    void tanhInPlace (float* x, size_t n)
    {
        size_t i = 0;
       #if BEATSHUFFLER_GEMM_AVX2
        if (hasAvx2()) i = tanhAvx2 (x, n);
       #endif
        for (; i < n; ++i) x[i] = std::tanh (x[i]);
    }

    /** Atencion de una cabeza: q[nq][64] (ya escalada), claves traspuestas [64][ancho] y valores [ancho][64],
        con ancho = nk redondeado a 16 y el sobrante a cero. Escribe o[nq][64] con salto 'stride'. */
    void attend (const float* q, int nq, const float* keysT, const float* values, int nk, float* o, int stride, std::vector<float>& work)
    {
        const int wide = roundUp16 (nk);
        work.assign ((size_t) nq * (size_t) wide, 0.0f);
        gemm (nq, wide, headDim, q, keysT, wide, work.data(), wide);
        for (int r = 0; r < nq; ++r)
        {
            float* row = work.data() + (size_t) r * (size_t) wide;
            float top = row[0];
            for (int i = 1; i < nk; ++i) top = juce::jmax (top, row[i]);
            float sum = 0.0f;
            expMinus (row, nk, top);
            for (int i = 0; i < nk; ++i) sum += row[i];
            const float inv = 1.0f / sum;
            for (int i = 0; i < nk; ++i) row[i] *= inv;
            for (int i = nk; i < wide; ++i) row[i] = 0.0f;
        }
        for (int r = 0; r < nq; ++r) std::fill (o + (size_t) r * (size_t) stride, o + (size_t) r * (size_t) stride + headDim, 0.0f);
        gemm (nq, headDim, wide, work.data(), values, headDim, o, stride);
    }

    /** GroupNorm de un grupo sobre todo el mapa. */
    void groupNorm (Map& x, const Tensor& g, const Tensor& b)
    {
        std::vector<double> part ((size_t) x.c);
        const auto total = [&part] { double s = 0.0; for (double p : part) s += p; return s; };
        const double n = (double) x.d.size();
        parallelFor (x.c, [&] (int c)
        {
            double s = 0.0;
            const float* p = x.ch (c);
            for (int i = 0; i < x.t; ++i) s += p[i];
            part[(size_t) c] = s;
        });
        const double mean = total() / n;
        parallelFor (x.c, [&] (int c)
        {
            double s = 0.0;
            const float* p = x.ch (c);
            for (int i = 0; i < x.t; ++i) s += (p[i] - mean) * (p[i] - mean);
            part[(size_t) c] = s;
        });
        const double inv = 1.0 / std::sqrt (total() / n + 1.0e-5);
        parallelFor (x.c, [&] (int c)
        {
            float* p = x.ch (c);
            const float sc = (float) inv * g.data[(size_t) c], sh = b.data[(size_t) c] - (float) (mean * inv) * g.data[(size_t) c];
            for (int i = 0; i < x.t; ++i) p[i] = p[i] * sc + sh;
        });
    }
}

//==============================================================================
void RoformerNet::Linear::setWeight (int numOut, int numIn, const float* w)
{
    in = numIn;
    out = numOut;
    packed.assign ((size_t) roundUp16 (out) * (size_t) in, 0.0f);
    for (int o = 0; o < out; ++o)
        for (int i = 0; i < in; ++i)
            packed[(size_t) (o / 16) * 16 * (size_t) in + (size_t) i * 16 + (size_t) (o % 16)] = w[(size_t) o * (size_t) in + (size_t) i];
}

void RoformerNet::Linear::apply (const float* x, int rows, float* y) const
{
    constexpr int blockRows = 64;    // para que las filas quepan en la cache mientras pasan todas las columnas
    for (int r0 = 0; r0 < rows; r0 += blockRows)
    {
        const int nr = juce::jmin (blockRows, rows - r0);
        const float* a = x + (size_t) r0 * (size_t) in;
        float* dst = y + (size_t) r0 * (size_t) out;
        for (int r = 0; r < nr; ++r)
            std::copy (bias.begin(), bias.end(), dst + (size_t) r * (size_t) out);

        const int whole = out / 16 * 16;
        for (int o = 0; o < whole; o += 16)
            gemm (nr, 16, in, a, packed.data() + (size_t) o * (size_t) in, 16, dst + o, out);
        if (whole < out)
        {
            float tail[blockRows * 16] {};
            gemm (nr, 16, in, a, packed.data() + (size_t) whole * (size_t) in, 16, tail, 16);
            for (int r = 0; r < nr; ++r)
                for (int o = whole; o < out; ++o)
                    dst[(size_t) r * (size_t) out + (size_t) o] += tail[r * 16 + o - whole];
        }
    }
}

void RoformerNet::runBlock (const Block& b, float* x, int n)
{
    std::vector<float> h ((size_t) n * dim), qkv ((size_t) n * inner * 3), gate ((size_t) n * heads), att ((size_t) n * inner), y ((size_t) n * dim), work;
    rmsNorm (x, n, dim, b.norm, h.data());
    b.qkv.apply (h.data(), n, qkv.data());
    b.gates.apply (h.data(), n, gate.data());

    const int wide = roundUp16 (n);
    std::vector<float> q ((size_t) n * headDim), kT ((size_t) headDim * (size_t) wide), v ((size_t) wide * headDim);
    const float scale = 1.0f / std::sqrt ((float) headDim);
    for (int hd = 0; hd < heads; ++hd)
    {
        std::fill (kT.begin(), kT.end(), 0.0f);
        std::fill (v.begin(), v.end(), 0.0f);
        for (int i = 0; i < n; ++i)
        {
            const float* row = qkv.data() + (size_t) i * inner * 3 + hd * headDim;
            float* qi = q.data() + (size_t) i * headDim;
            float key[headDim];
            std::copy (row, row + headDim, qi);
            std::copy (row + inner, row + inner + headDim, key);
            std::copy (row + 2 * inner, row + 2 * inner + headDim, v.data() + (size_t) i * headDim);
            rotary().rotate (qi, i);
            rotary().rotate (key, i);
            for (int d = 0; d < headDim; ++d)
            {
                qi[d] *= scale;
                kT[(size_t) d * (size_t) wide + (size_t) i] = key[d];
            }
        }
        attend (q.data(), n, kT.data(), v.data(), n, att.data() + hd * headDim, inner, work);
        for (int i = 0; i < n; ++i)
        {
            const float g = 1.0f / (1.0f + std::exp (-gate[(size_t) (i * heads + hd)]));
            float* o = att.data() + (size_t) i * inner + hd * headDim;
            for (int d = 0; d < headDim; ++d) o[d] *= g;
        }
    }
    b.project.apply (att.data(), n, y.data());
    for (size_t i = 0; i < y.size(); ++i) x[i] += y[i];

    rmsNorm (x, n, dim, b.normFf, h.data());
    std::vector<float> f ((size_t) n * dim * 4);
    b.ff1.apply (h.data(), n, f.data());
    geluInPlace (f.data(), f.size());
    b.ff2.apply (f.data(), n, y.data());
    for (size_t i = 0; i < y.size(); ++i) x[i] += y[i];
}

/** Claves traspuestas [cabeza][64][ancho] y valores [cabeza][ancho][64] del contexto. */
void RoformerNet::crossContext (const Cross& c, const float* context, int n, std::vector<float>& keys, std::vector<float>& values)
{
    std::vector<float> h ((size_t) n * dim), kv ((size_t) n * inner * 2);
    rmsNorm (context, n, dim, c.normContext, h.data());
    c.kv.apply (h.data(), n, kv.data());
    const size_t wide = (size_t) roundUp16 (n);
    keys.assign (inner * wide, 0.0f);
    values.assign (inner * wide, 0.0f);
    for (int hd = 0; hd < heads; ++hd)
        for (int i = 0; i < n; ++i)
        {
            const float* row = kv.data() + (size_t) i * inner * 2 + hd * headDim;
            for (int d = 0; d < headDim; ++d)
            {
                keys[(size_t) (hd * headDim + d) * wide + (size_t) i] = row[d];
                values[((size_t) hd * wide + (size_t) i) * headDim + (size_t) d] = row[inner + d];
            }
        }
}

void RoformerNet::runCross (const Cross& c, float* x, int n, const float* keys, const float* values, int nk)
{
    std::vector<float> h ((size_t) n * dim), q ((size_t) n * inner), one ((size_t) n * headDim), att ((size_t) n * inner), work;
    rmsNorm (x, n, dim, c.norm, h.data());
    c.q.apply (h.data(), n, q.data());
    const float scale = 1.0f / std::sqrt ((float) headDim);
    const size_t wide = (size_t) roundUp16 (nk);
    for (int hd = 0; hd < heads; ++hd)
    {
        for (int i = 0; i < n; ++i)
            for (int d = 0; d < headDim; ++d)
                one[(size_t) (i * headDim + d)] = q[(size_t) i * inner + (size_t) (hd * headDim + d)] * scale;
        attend (one.data(), n, keys + (size_t) hd * headDim * wide, values + (size_t) hd * wide * headDim, nk, att.data() + hd * headDim, inner, work);
    }
    c.project.apply (att.data(), n, h.data());
    for (int i = 0; i < n; ++i)
        for (int d = 0; d < dim; ++d)
            x[(size_t) i * dim + (size_t) d] += h[(size_t) i * dim + (size_t) d] * c.scale[(size_t) d];
}

//==============================================================================
juce::File RoformerNet::findModelFile()
{
    return findPluginResource ("roformer_drums.bsnn");
}

bool RoformerNet::load (const juce::File& file, juce::String& error)
{
    NetTensors t;
    std::map<std::string, std::vector<juce::uint16>> maskWeights;
    if (! readNet (file, "roformer", [&] (const std::string& name, const std::vector<int>& dims, std::vector<juce::uint16>&& half)
        {
            if (name.rfind ("mask_estimators.", 0) == 0 && dims.size() == 2)
            {
                maskWeights[name] = std::move (half);
                return;
            }
            Tensor x;
            x.dims = dims;
            x.data.resize (half.size());
            for (size_t i = 0; i < half.size(); ++i) x.data[i] = halfToFloat (half[i]);
            t[name] = std::move (x);
        }, error))
        return false;

    // Cada pieza comprueba su tamano: con otra arquitectura no se carga nada a medias.
    juce::String wrong;
    auto values = [&] (const std::string& name, size_t count)
    {
        const auto it = t.find (name);
        if (it == t.end() || it->second.data.size() != count)
        {
            if (wrong.isEmpty()) wrong = name;
            return std::vector<float> (count, 0.0f);
        }
        return std::move (it->second.data);
    };
    auto shared = [&] (const std::string& name, size_t count)
    {
        const auto it = t.find (name);
        if (it == t.end() || it->second.data.size() != count)
        {
            if (wrong.isEmpty()) wrong = name;
            return std::vector<float> (count, 0.0f);
        }
        return it->second.data;
    };
    auto linear = [&] (Linear& l, const std::string& name, int numOut, int numIn, const std::string& bias = {})
    {
        l.setWeight (numOut, numIn, values (name + ".weight", (size_t) numOut * (size_t) numIn).data());
        l.bias = bias.empty() ? values (name + ".bias", (size_t) numOut) : shared (bias, (size_t) numOut);
    };
    auto block = [&] (Block& b, const std::string& attention, const std::string& dense)
    {
        b.norm = values (attention + ".norm.gamma", dim);
        linear (b.qkv, attention + ".to_qkv", inner * 3, dim, "linear_62_bias_0");
        linear (b.gates, attention + ".to_gates", heads, dim);
        linear (b.project, attention + ".to_out.0", dim, inner, "linear_64_bias_0");
        b.normFf = values (dense + ".net.0.gamma", dim);
        linear (b.ff1, dense + ".net.1", dim * 4, dim);
        linear (b.ff2, dense + ".net.4", dim, dim * 4);
    };
    auto cross = [&] (Cross& c, const std::string& p)
    {
        c.norm = values (p + ".norm.gamma", dim);
        c.normContext = values (p + ".norm_ctx.gamma", dim);
        c.scale = values (p + ".scale", dim);
        linear (c.q, p + ".q", inner, dim, "linear_78_bias_0");
        linear (c.kv, p + ".kv", inner * 2, dim, "linear_79_bias_0");
        linear (c.project, p + ".out", dim, inner, "linear_64_bias_0");
    };

    for (size_t i = 0; i < layers.size(); ++i)
        for (size_t axis = 0; axis < 2; ++axis)
        {
            const auto p = "layers." + std::to_string (i) + "." + std::to_string (axis) + ".layers.0.";
            block (layers[i][axis], p + "0", p + "1");
        }
    for (size_t i = 0; i < bridges.size(); ++i)
    {
        const auto p = "cross_bridges." + std::to_string (i) + ".";
        auto& b = bridges[i];
        block (b.self, p + "time_self_attn", p + "time_self_ff");
        b.normContext = values (p + "freq_to_time_proj.0.gamma", dim);
        linear (b.contextProject, p + "freq_to_time_proj.1", dim, dim);
        cross (b.time, p + "time_cross");
        cross (b.freq, p + "freq_cross");
    }

    finalNorm = values ("final_norm.gamma", dim);
    bandNorm.assign ((size_t) numBands, {});
    bandProject.assign ((size_t) numBands, {});
    masks.assign ((size_t) (sources * numBands), {});
    for (int b = 0; b < numBands; ++b)
    {
        const int width = bandWidth (b) * 4;    // dos canales, parte real e imaginaria
        const auto p = "band_split.to_features." + std::to_string (b);
        bandNorm[(size_t) b] = values (p + ".0.gamma", (size_t) width);
        linear (bandProject[(size_t) b], p + ".1", dim, width);
        for (int s = 0; s < sources; ++s)
        {
            const auto m = "mask_estimators." + std::to_string (s) + ".to_freqs." + std::to_string (b) + ".0.";
            auto& head = masks[(size_t) (s * numBands + b)];
            head.w1 = std::move (maskWeights[m + "0.weight"]);
            head.w2 = std::move (maskWeights[m + "2.weight"]);
            head.b1 = values (m + "0.bias", maskHidden);
            head.b2 = values (m + "2.bias", (size_t) width * 2);
            if ((head.w1.size() != (size_t) maskHidden * dim || head.w2.size() != (size_t) width * 2 * maskHidden) && wrong.isEmpty())
                wrong = m;
        }
    }

    // La red convolucional: canales 64, 128, 192, 256
    time.clear();
    transposed.clear();
    auto need = [&] (const std::string& name, std::vector<int> dims)
    {
        const auto it = t.find (name);
        if (it == t.end() || it->second.dims != dims)
        {
            if (wrong.isEmpty()) wrong = name;
            return;
        }
        time[name] = std::move (it->second);
    };
    auto normed = [&] (const std::string& p, int c)
    {
        need (p + ".weight", { c });
        need (p + ".bias", { c });
    };
    auto gated = [&] (const std::string& stage, int c)
    {
        for (int j = 0; j < 2; ++j)
        {
            const auto p = stage + "dconv_layers." + std::to_string (j) + ".";
            need (p + "dconv_layers.0.weight", { c / 4, c, 3 });
            need (p + "dconv_layers.0.bias", { c / 4 });
            normed (p + "dconv_layers.1", c / 4);
            need (p + "dconv_layers.3.weight", { c * 2, c / 4, 1 });
            need (p + "dconv_layers.3.bias", { c * 2 });
            normed (p + "norm2", c * 2);
            need (p + "res_scale", { c, 1 });
        }
    };
    const int channels[] = { 64, 128, 192, 256 };
    need ("time_input_conv.0.weight", { 64, 2, 7 });
    need ("time_input_conv.0.bias", { 64 });
    normed ("time_input_conv.1", 64);
    need ("time_output_conv.weight", { sources * 2, 64, 7 });
    need ("time_output_conv.bias", { sources * 2 });
    for (int i = 0; i < 3; ++i)
    {
        const auto e = "time_encoder." + std::to_string (i) + ".", d = "time_decoder." + std::to_string (i) + ".";
        const int co = channels[2 - i], ci = channels[3 - i];
        need (e + "conv.weight", { channels[i + 1], channels[i], 16 });
        need (e + "conv.bias", { channels[i + 1] });
        normed (e + "norm", channels[i + 1]);
        gated (e, channels[i + 1]);
        need (d + "conv_tr.weight", { ci, co, 16 });
        need (d + "conv_tr.bias", { co });
        need (d + "skip_proj.weight", { co, co * 2, 1 });
        need (d + "skip_proj.bias", { co });
        normed (d + "norm", co);
        gated (d, co);
        if (wrong.isNotEmpty())
            break;

        // ConvTranspose: [Ci][Co][16] -> [Co*16][Ci]
        const auto& w = time[d + "conv_tr.weight"].data;
        auto& dst = transposed[d + "conv_tr.weight"];
        dst.resize (w.size());
        for (int a = 0; a < ci; ++a)
            for (int k = 0; k < co * 16; ++k)
                dst[(size_t) k * (size_t) ci + (size_t) a] = w[(size_t) a * (size_t) co * 16 + (size_t) k];
    }

    if (wrong.isNotEmpty())
    {
        error = "el modelo no tiene la arquitectura esperada (" + wrong + ")";
        return false;
    }
    return true;
}

//==============================================================================
void RoformerNet::forward (const Stereo& mix, Output& out, const Trace& trace) const
{
    const int L = segmentLength;
    auto emit = [&trace] (const std::string& name, const std::vector<float>& d) { if (trace) trace (name, d.data(), d.size()); };
    auto get = [this] (const std::string& name) -> const Tensor& { return time.at (name); };

    // 1. Espectro: [trama][frecuencia][canal][real, imaginaria]
    constexpr int row = bins * 4;
    std::vector<float> spec ((size_t) frames * row);
    parallelFor (frames, [&] (int f)
    {
        juce::dsp::FFT fft (11);
        std::vector<float> work ((size_t) Spectra::size * 2), one ((size_t) bins * 2);
        for (int ch = 0; ch < 2; ++ch)
        {
            Spectra::forward (fft, mix[(size_t) ch].data(), L, hop, f, one.data(), work.data());
            float* dst = spec.data() + (size_t) f * row;
            for (int k = 0; k < bins; ++k)
            {
                dst[k * 4 + ch * 2] = one[(size_t) (2 * k)];
                dst[k * 4 + ch * 2 + 1] = one[(size_t) (2 * k + 1)];
            }
        }
    });

    // 2. La onda, a media cero y desviacion uno, por la red convolucional
    double sum = 0.0, square = 0.0;
    for (const auto& ch : mix)
        for (int i = 0; i < L; ++i) sum += ch[(size_t) i];
    const double mean = sum / (2.0 * L);
    for (const auto& ch : mix)
        for (int i = 0; i < L; ++i) square += (ch[(size_t) i] - mean) * (ch[(size_t) i] - mean);
    const double deviation = std::sqrt (square / (2.0 * L));

    Map x (2, 1, L);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < L; ++i) x.ch (ch)[i] = (float) ((mix[(size_t) ch][(size_t) i] - mean) / (deviation + 1.0e-5));

    auto normGelu = [&] (Map& m, const std::string& p)
    {
        groupNorm (m, get (p + ".weight"), get (p + ".bias"));
        gelu (m);
    };
    auto gated = [&] (Map& m, const std::string& stage)
    {
        for (int j = 0; j < 2; ++j)
        {
            const auto p = stage + "dconv_layers." + std::to_string (j) + ".";
            Map h = convAlongT (m, get (p + "dconv_layers.0.weight"), get (p + "dconv_layers.0.bias"), 3, 1, 1 + j, 1 + j, m.t);
            normGelu (h, p + "dconv_layers.1");
            h = conv1x1 (h, get (p + "dconv_layers.3.weight"), get (p + "dconv_layers.3.bias"));
            groupNorm (h, get (p + "norm2.weight"), get (p + "norm2.bias"));
            const auto& scale = get (p + "res_scale").data;
            parallelFor (m.c, [&] (int c)
            {
                float* d = m.ch (c);
                const float* v = h.ch (c);
                const float* g = h.ch (c + m.c);
                const float s = scale[(size_t) c];
                for (int i = 0; i < m.t; ++i) d[i] += s * v[i] / (1.0f + std::exp (-g[i]));
            });
        }
    };

    x = convAlongT (x, get ("time_input_conv.0.weight"), get ("time_input_conv.0.bias"), 7, 1, 3, 1, L);
    normGelu (x, "time_input_conv.1");
    std::vector<Map> skips;
    for (int i = 0; i < 3; ++i)
    {
        skips.push_back (x);
        const auto p = "time_encoder." + std::to_string (i) + ".";
        x = convAlongT (x, get (p + "conv.weight"), get (p + "conv.bias"), 16, strides[i], 8, 1, x.t / strides[i] + 1);
        normGelu (x, p + "norm");
        gated (x, p);
    }
    jassert (x.t == frames);
    emit ("time_encoder", x.d);

    std::vector<float> hidden ((size_t) frames * dim);    // [trama][rasgo]
    for (int c = 0; c < dim; ++c)
        for (int i = 0; i < frames; ++i) hidden[(size_t) i * dim + (size_t) c] = x.ch (c)[i];

    // 3. El espectro, por bandas: [banda][trama][rasgo]
    std::vector<float> tokens ((size_t) numBands * frames * dim);
    std::array<int, numBands + 1> bandStart {};
    for (int b = 0; b < numBands; ++b) bandStart[(size_t) b + 1] = bandStart[(size_t) b] + bandWidth (b) * 4;
    auto token = [&] (int b, int f) { return tokens.data() + ((size_t) b * frames + (size_t) f) * dim; };

    parallelFor (numBands, [&] (int b)
    {
        const int width = bandWidth (b) * 4;
        std::vector<float> in ((size_t) frames * (size_t) width);
        for (int f = 0; f < frames; ++f)
            rmsNorm (spec.data() + (size_t) f * row + bandStart[(size_t) b], 1, width, bandNorm[(size_t) b], in.data() + (size_t) f * (size_t) width);
        bandProject[(size_t) b].apply (in.data(), frames, token (b, 0));
    });
    emit ("band_split", tokens);

    for (int i = 0; i < (int) layers.size(); ++i)
    {
        parallelFor (numBands, [&] (int b) { runBlock (layers[(size_t) i][0], token (b, 0), frames); });
        parallelFor (frames, [&] (int f)
        {
            std::vector<float> seq ((size_t) numBands * dim);
            for (int b = 0; b < numBands; ++b) std::copy (token (b, f), token (b, f) + dim, seq.data() + (size_t) b * dim);
            runBlock (layers[(size_t) i][1], seq.data(), numBands);
            for (int b = 0; b < numBands; ++b) std::copy (seq.data() + (size_t) b * dim, seq.data() + (size_t) (b + 1) * dim, token (b, f));
        });

        if (i % 3 == 0)    // puentes tras las capas 0, 3, 6 y 9
        {
            const auto& bridge = bridges[(size_t) (i / 3)];
            runBlock (bridge.self, hidden.data(), frames);

            std::vector<float> average ((size_t) frames * dim, 0.0f), context (average.size());
            for (int b = 0; b < numBands; ++b)
                for (size_t k = 0; k < average.size(); ++k) average[k] += token (b, 0)[k];
            for (auto& v : average) v /= (float) numBands;
            std::vector<float> normed (average.size()), keys, values;
            rmsNorm (average.data(), frames, dim, bridge.normContext, normed.data());
            bridge.contextProject.apply (normed.data(), frames, context.data());
            crossContext (bridge.time, context.data(), frames, keys, values);
            runCross (bridge.time, hidden.data(), frames, keys.data(), values.data(), frames);

            crossContext (bridge.freq, hidden.data(), frames, keys, values);    // el mismo contexto para todas las bandas
            parallelFor (numBands, [&] (int b) { runCross (bridge.freq, token (b, 0), frames, keys.data(), values.data(), frames); });
            emit ("bridge." + std::to_string (i / 3), hidden);
        }
        emit ("layer." + std::to_string (i), tokens);
    }

    // 4. Mascaras: cada pista y banda, por el espectro de la mezcla
    std::vector<std::vector<float>> masked ((size_t) sources, std::vector<float> (spec.size()));
    std::vector<float> normed (tokens.size());
    parallelFor (numBands, [&] (int b) { rmsNorm (token (b, 0), frames, dim, finalNorm, normed.data() + (size_t) b * frames * dim); });
    parallelFor (numBands * sources, [&] (int task)
    {
        const int b = numBands - 1 - task / sources, s = task % sources;    // las bandas anchas, que tardan mas, primero
        const int width = bandWidth (b) * 4;
        const auto& head = masks[(size_t) (s * numBands + b)];
        auto expand = [] (const std::vector<juce::uint16>& half, int numOut, int numIn, const std::vector<float>& bias)
        {
            std::vector<float> w (half.size());
            for (size_t i = 0; i < half.size(); ++i) w[i] = halfToFloat (half[i]);
            Linear l;
            l.setWeight (numOut, numIn, w.data());
            l.bias = bias;
            return l;
        };
        std::vector<float> h ((size_t) frames * maskHidden), m ((size_t) frames * (size_t) width * 2);
        expand (head.w1, maskHidden, dim, head.b1).apply (normed.data() + (size_t) b * frames * dim, frames, h.data());
        tanhInPlace (h.data(), h.size());
        expand (head.w2, width * 2, maskHidden, head.b2).apply (h.data(), frames, m.data());

        for (int f = 0; f < frames; ++f)
        {
            const float* v = m.data() + (size_t) f * (size_t) width * 2;
            const float* in = spec.data() + (size_t) f * row + bandStart[(size_t) b];
            float* dst = masked[(size_t) s].data() + (size_t) f * row + bandStart[(size_t) b];
            for (int k = 0; k < width; k += 2)
            {
                const float re = v[k] / (1.0f + std::exp (-v[width + k])), im = v[k + 1] / (1.0f + std::exp (-v[width + k + 1]));
                dst[k] = in[k] * re - in[k + 1] * im;
                dst[k + 1] = in[k] * im + in[k + 1] * re;
            }
        }
    });

    // 5. Decodificador de la onda
    for (int c = 0; c < dim; ++c)
        for (int i = 0; i < frames; ++i) x.ch (c)[i] = hidden[(size_t) i * dim + (size_t) c];
    for (int i = 0; i < 3; ++i)
    {
        const auto p = "time_decoder." + std::to_string (i) + ".";
        const Map skip = std::move (skips.back());
        skips.pop_back();
        const Map up = convTranspose (x, transposed.at (p + "conv_tr.weight"), get (p + "conv_tr.bias"), skip.c, false, skip.t, 16, strides[2 - i], 8);
        Map both (skip.c * 2, 1, skip.t);
        std::copy (up.d.begin(), up.d.end(), both.d.begin());
        std::copy (skip.d.begin(), skip.d.end(), both.d.begin() + (std::ptrdiff_t) up.d.size());
        x = conv1x1 (both, get (p + "skip_proj.weight"), get (p + "skip_proj.bias"));
        normGelu (x, p + "norm");
        gated (x, p);
    }
    x = convAlongT (x, get ("time_output_conv.weight"), get ("time_output_conv.bias"), 7, 1, 3, 1, L);
    emit ("time_output", x.d);

    // 6. Vuelta a audio: espectro enmascarado mas la onda
    const auto env = Spectra::envelope (L, hop);
    parallelFor (sources * 2, [&] (int task)
    {
        const int s = task / 2, ch = task % 2;
        juce::dsp::FFT fft (11);
        std::vector<float> work ((size_t) Spectra::size * 2), one ((size_t) bins * 2);
        auto& dst = out[(size_t) s][(size_t) ch];
        dst.assign ((size_t) L, 0.0f);
        for (int f = 0; f < frames; ++f)
        {
            const float* src = masked[(size_t) s].data() + (size_t) f * row;
            for (int k = 0; k < bins; ++k)
            {
                one[(size_t) (2 * k)] = src[k * 4 + ch * 2];
                one[(size_t) (2 * k + 1)] = src[k * 4 + ch * 2 + 1];
            }
            Spectra::inverse (fft, one.data(), hop, f, dst.data(), 0, L, work.data());
        }
        const float* wave = x.ch (task);
        for (int i = 0; i < L; ++i)
            dst[(size_t) i] = dst[(size_t) i] / env[(size_t) i] + (float) (wave[i] * deviation + mean);
    });
}

bool RoformerNet::separate (const Stereo& mix, Output& out, const std::function<bool (float)>& progress) const
{
    const int L = (int) mix[0].size(), C = segmentLength, step = C / 2, fade = C / 10;
    for (auto& s : out)
        for (auto& ch : s) ch.assign ((size_t) L, 0.0f);
    if (L <= 0)
        return true;

    std::vector<int> starts;
    for (int s = 0; s + C <= L; s += step) starts.push_back (s);
    if (starts.empty()) starts.push_back (0);
    else if (starts.back() != L - C) starts.push_back (L - C);
    const int total = juce::jmax (L, C);

    std::vector<float> sumWeight ((size_t) L, 0.0f);
    for (size_t c = 0; c < starts.size(); ++c)
    {
        const int start = starts[c];
        Stereo seg;
        for (size_t ch = 0; ch < 2; ++ch)
        {
            seg[ch].assign ((size_t) C, 0.0f);
            std::copy (mix[ch].begin() + start, mix[ch].begin() + juce::jmin (L, start + C), seg[ch].begin());
        }
        Output y;
        forward (seg, y);

        for (int i = 0; i < juce::jmin (C, L - start); ++i)
        {
            float w = 1.0f;
            if (start > 0 && i < fade) w = (float) i / (float) (fade - 1);
            if (start + C < total && i >= C - fade) w = (float) (C - 1 - i) / (float) (fade - 1);
            for (size_t s = 0; s < (size_t) sources; ++s)
                for (size_t ch = 0; ch < 2; ++ch) out[s][ch][(size_t) (start + i)] += w * y[s][ch][(size_t) i];
            sumWeight[(size_t) (start + i)] += w;
        }
        if (progress && ! progress ((float) (c + 1) / (float) starts.size()))
            return false;
    }

    parallelFor (sources * 2, [&] (int task)
    {
        auto& ch = out[(size_t) (task / 2)][(size_t) (task % 2)];
        for (int i = 0; i < L; ++i) ch[(size_t) i] /= juce::jmax (1.0e-8f, sumWeight[(size_t) i]);
    });
    return true;
}

} // namespace bs
