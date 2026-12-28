#pragma once

#include "dsp/NetCore.h"
#include <juce_dsp/juce_dsp.h>
#include <cmath>

namespace bs::netcore
{

/** Operaciones comunes de las dos redes de separacion (DemucsNet y RoformerNet). */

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
inline void matmul (int M, int N, int K, const float* A, const float* B, float* C)
{
    constexpr int block = 128;
    const int tasks = (N + block - 1) / block;
    parallelFor (tasks, [&] (int task)
    {
        const int n0 = task * block, nb = juce::jmin (block, N - n0);
        gemm (M, nb, K, A, B + n0, N, C + n0, N);
    });
}

inline void fillBias (Map& m, const Tensor& b)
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
inline Map conv1x1 (const Map& x, const Tensor& w, const Tensor& b)
{
    Map out (w.dims[0], x.f, x.t);
    fillBias (out, b);
    matmul (out.c, (int) x.plane(), x.c, w.data.data(), x.d.data(), out.d.data());
    return out;
}

/** Convolucion a lo largo de las columnas (tiempo), fila a fila. Pesos [Co][Ci][k].
    Lo que cae fuera de la entrada cuenta como cero. */
inline Map convAlongT (const Map& x, const Tensor& w, const Tensor& b, int k, int stride, int pad, int dil, int tout)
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

/** ConvTranspose de nucleo k y paso stride a lo largo de las filas (frecuencia) o de las columnas
    (tiempo), quitando crop posiciones al principio y dejando outLen. wt: pesos como [Co*k][Ci]. */
inline Map convTranspose (const Map& x, const std::vector<float>& wt, const Tensor& b, int co, bool alongF, int outLen,
                          int k, int stride, int crop)
{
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

inline void gelu (Map& x)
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

/** x += scale[c] * y */
inline void addScaled (Map& x, const Map& y, const Tensor& scale)
{
    parallelFor (x.c, [&] (int c)
    {
        float* a = x.ch (c);
        const float* b = y.ch (c);
        const float s = scale.data[(size_t) c];
        for (size_t i = 0; i < x.plane(); ++i) a[i] += s * b[i];
    });
}

/** Convenio de la FFT de JUCE frente al de PyTorch, medido una vez: signo de la parte imaginaria
    de la directa y escala de la inversa (inversa(directa(x)) = escala * x). */
struct FftConvention
{
    float imagSign = 1.0f, inverseScale = 1.0f;

    explicit FftConvention (int order)
    {
        const int nfft = 1 << order;
        juce::dsp::FFT fft (order);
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

template <int order>
const FftConvention& fftConvention()
{
    static const FftConvention c (order);
    return c;
}

//==============================================================================
// Espectros como torch.stft / torch.istft (ventana de Hann de 2048, centrados, sin normalizar)

struct Spectra
{
    static constexpr int size = 2048, bins = size / 2 + 1;

    static const std::vector<float>& window()
    {
        static const std::vector<float> w = []
        {
            std::vector<float> v ((size_t) size);
            for (int i = 0; i < size; ++i)
                v[(size_t) i] = (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / size));
            return v;
        }();
        return w;
    }

    static int frames (int length, int hop)     { return length / hop + 1; }

    /** Trama 'frame' de x (con los bordes reflejados): bins pares (real, imaginaria) en out. work: 2 * size. */
    static void forward (const juce::dsp::FFT& fft, const float* x, int length, int hop, int frame, float* out, float* work)
    {
        const auto& w = window();
        for (int i = 0; i < size; ++i)
        {
            int j = frame * hop - size / 2 + i;
            if (j < 0) j = -j;
            else if (j >= length) j = 2 * (length - 1) - j;
            work[i] = x[j] * w[(size_t) i];
        }
        std::fill (work + size, work + 2 * size, 0.0f);
        fft.performRealOnlyForwardTransform (work, true);
        const float sign = fftConvention<11>().imagSign;
        for (int k = 0; k < bins; ++k)
        {
            out[2 * k] = work[2 * k];
            out[2 * k + 1] = work[2 * k + 1] * sign;
        }
    }

    /** Suma la trama (inversa por la ventana) en dst, que empieza en la muestra dstStart. */
    static void inverse (const juce::dsp::FFT& fft, const float* spec, int hop, int frame, float* dst, int dstStart, int dstLength, float* work)
    {
        const auto& w = window();
        const auto& fc = fftConvention<11>();
        for (int k = 0; k < bins; ++k)
        {
            const bool real = k == 0 || k == size / 2;
            const float re = spec[2 * k], im = real ? 0.0f : spec[2 * k + 1] * fc.imagSign;
            work[2 * k] = re;
            work[2 * k + 1] = im;
            if (! real)
            {
                work[2 * (size - k)] = re;
                work[2 * (size - k) + 1] = -im;
            }
        }
        fft.performRealOnlyInverseTransform (work);
        for (int i = 0; i < size; ++i)
        {
            const int j = frame * hop - size / 2 + i - dstStart;
            if (j >= 0 && j < dstLength) dst[j] += work[i] * fc.inverseScale * w[(size_t) i];
        }
    }

    /** Suma de las ventanas al cuadrado: por ella divide torch.istft. */
    static std::vector<float> envelope (int length, int hop)
    {
        const auto& w = window();
        std::vector<float> env ((size_t) length, 0.0f);
        for (int f = 0; f < frames (length, hop); ++f)
            for (int i = 0; i < size; ++i)
            {
                const int j = f * hop - size / 2 + i;
                if (j >= 0 && j < length) env[(size_t) j] += w[(size_t) i] * w[(size_t) i];
            }
        return env;
    }
};

} // namespace bs::netcore
