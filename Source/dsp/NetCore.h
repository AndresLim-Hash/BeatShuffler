#pragma once

#include <juce_core/juce_core.h>
#include "dsp/Cancellation.h"
#include <atomic>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

#if defined (_M_X64) || defined (__x86_64__)
 #define BEATSHUFFLER_GEMM_AVX2 1
 #include <immintrin.h>
 #if defined (__clang__) || defined (__GNUC__)
  #define BEATSHUFFLER_TARGET_AVX2 __attribute__ ((target ("avx2,fma")))
 #else
  #define BEATSHUFFLER_TARGET_AVX2
 #endif
#endif

namespace bs::netcore
{

/**
    Piezas de la red de separacion en C++:
    lectura de pesos BSNN (float16), reparto en hilos y producto de matrices.
*/

//==============================================================================
// Archivo BSNN (pesos en float16)

inline float halfToFloat (juce::uint16 h)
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

/** Lee una red (por su nombre: htdemucs, roformer...) del archivo y entrega cada tensor, aun en float16,
    a sink (nombre, dimensiones, valores). */
template <typename Sink>
bool readNet (const juce::File& file, const std::string& wanted, Sink&& sink, juce::String& error)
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
            Cancellation::check();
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
            for (auto& h : half)
                h = juce::ByteOrder::swapIfBigEndian (h);
            sink (tname, dims, std::move (half));
        }

        if (keep)
            return true;
    }

    error = "el modelo no tiene la red " + juce::String (wanted);
    return false;
}

/** Lee una red entera, con los pesos en float32. */
inline bool loadNet (const juce::File& file, const std::string& wanted, NetTensors& out, juce::String& error)
{
    return readNet (file, wanted, [&out] (const std::string& name, const std::vector<int>& dims, std::vector<juce::uint16>&& half)
    {
        Tensor tensor;
        tensor.dims = dims;
        tensor.data.resize (half.size());
        for (size_t i = 0; i < half.size(); ++i)
            tensor.data[i] = halfToFloat (half[i]);
        out[name] = std::move (tensor);
    }, error);
}

//==============================================================================
// Paralelismo simple

/** La mitad de los hilos: deja libres los del DAW. Medido en 16 hilos con 8 ocupados: los bloques de audio
    tardios bajan del 10 % al 4 % y HQ tarda lo mismo (10 s); con la maquina libre tarda un 15 % mas. */
inline int numWorkers()
{
    return juce::jlimit (1, 16, (int) std::thread::hardware_concurrency() / 2);
}

/** Reparte 'count' tareas. Si el trabajo se cancela (Cancellation) no empieza ninguna mas y lanza Cancelled
    cuando han acabado las que estaban en marcha. */
template <typename Fn>
void parallelFor (int count, Fn&& fn)
{
    const int workers = juce::jmin (numWorkers(), count);
    if (workers <= 1)
    {
        for (int i = 0; i < count; ++i)
        {
            Cancellation::check();
            fn (i);
        }
        return;
    }

    std::atomic<int> next { 0 };
    std::atomic<bool> cancelled { false };
    const auto* question = Cancellation::current();
    std::vector<std::thread> pool;
    for (int w = 0; w < workers; ++w)
        pool.emplace_back ([&]
        {
            const Cancellation inherited (question);
            try
            {
                for (int i = next++; i < count; i = next++)
                {
                    Cancellation::check();
                    fn (i);
                }
            }
            catch (const Cancelled&)   // una excepcion no puede salir de un hilo: la lanza el que espera
            {
                cancelled = true;
            }
        });
    for (auto& t : pool) t.join();
    if (cancelled)
        throw Cancelled();
}

//==============================================================================
// C[M x N] += A[M x K] * B[K x N]   (B con salto ldb entre filas, C con ldc)

#if BEATSHUFFLER_GEMM_AVX2
/** Bloques de 4 filas por 16 columnas que se quedan en registros mientras se recorre K. Devuelve
    hasta que columna llego: gemm hace el resto. */
BEATSHUFFLER_TARGET_AVX2
inline int gemmAvx2 (int M, int N, int K, const float* A, const float* B, int ldb, float* C, int ldc)
{
    constexpr int kBlock = 256;
    const int rows = M / 4 * 4, columns = N / 16 * 16;

    for (int k0 = 0; k0 < K; k0 += kBlock)
    {
        const int k1 = juce::jmin (K, k0 + kBlock);
        for (int n = 0; n < columns; n += 16)
            for (int m = 0; m < rows; m += 4)
            {
                float* c0 = C + (size_t) m * ldc + n;
                float* c1 = c0 + ldc;
                float* c2 = c1 + ldc;
                float* c3 = c2 + ldc;
                __m256 s00 = _mm256_loadu_ps (c0), s01 = _mm256_loadu_ps (c0 + 8);
                __m256 s10 = _mm256_loadu_ps (c1), s11 = _mm256_loadu_ps (c1 + 8);
                __m256 s20 = _mm256_loadu_ps (c2), s21 = _mm256_loadu_ps (c2 + 8);
                __m256 s30 = _mm256_loadu_ps (c3), s31 = _mm256_loadu_ps (c3 + 8);
                const float* a0 = A + (size_t) m * K;
                const float* a1 = a0 + K;
                const float* a2 = a1 + K;
                const float* a3 = a2 + K;

                for (int k = k0; k < k1; ++k)
                {
                    const float* b = B + (size_t) k * ldb + n;
                    const __m256 b0 = _mm256_loadu_ps (b), b1 = _mm256_loadu_ps (b + 8);
                    __m256 a = _mm256_broadcast_ss (a0 + k);
                    s00 = _mm256_fmadd_ps (a, b0, s00);
                    s01 = _mm256_fmadd_ps (a, b1, s01);
                    a = _mm256_broadcast_ss (a1 + k);
                    s10 = _mm256_fmadd_ps (a, b0, s10);
                    s11 = _mm256_fmadd_ps (a, b1, s11);
                    a = _mm256_broadcast_ss (a2 + k);
                    s20 = _mm256_fmadd_ps (a, b0, s20);
                    s21 = _mm256_fmadd_ps (a, b1, s21);
                    a = _mm256_broadcast_ss (a3 + k);
                    s30 = _mm256_fmadd_ps (a, b0, s30);
                    s31 = _mm256_fmadd_ps (a, b1, s31);
                }

                _mm256_storeu_ps (c0, s00); _mm256_storeu_ps (c0 + 8, s01);
                _mm256_storeu_ps (c1, s10); _mm256_storeu_ps (c1 + 8, s11);
                _mm256_storeu_ps (c2, s20); _mm256_storeu_ps (c2 + 8, s21);
                _mm256_storeu_ps (c3, s30); _mm256_storeu_ps (c3 + 8, s31);
            }
    }
    return columns;
}
#endif

inline void gemmPlain (int M, int N, int K, const float* A, const float* B, int ldb, float* C, int ldc)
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

inline void gemm (int M, int N, int K, const float* A, const float* B, int ldb, float* C, int ldc)
{
   #if BEATSHUFFLER_GEMM_AVX2
    static const bool avx2 = juce::SystemStats::hasAVX2() && juce::SystemStats::hasFMA3();
    if (avx2 && M >= 4 && N >= 16)
    {
        const int columns = gemmAvx2 (M, N, K, A, B, ldb, C, ldc);
        const int rows = M / 4 * 4;
        if (columns < N)
            gemmPlain (rows, N - columns, K, A, B + columns, ldb, C + columns, ldc);
        if (rows < M)
            gemmPlain (M - rows, N, K, A + (size_t) rows * K, B, ldb, C + (size_t) rows * ldc, ldc);
        return;
    }
   #endif
    gemmPlain (M, N, K, A, B, ldb, C, ldc);
}

} // namespace bs::netcore
