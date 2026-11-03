#pragma once

#include <juce_core/juce_core.h>
#include <atomic>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace bs::netcore
{

/**
    Piezas comunes de las redes de separacion en C++ (LarsNet y HTDemucs):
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

/** Lee una red (por su nombre: kick, snare, htdemucs...) del archivo. */
inline bool loadNet (const juce::File& file, const std::string& wanted, NetTensors& out, juce::String& error)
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

inline int numWorkers()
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

inline void gemm (int M, int N, int K, const float* A, const float* B, int ldb, float* C, int ldc)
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

} // namespace bs::netcore
