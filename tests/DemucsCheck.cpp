// Comprueba la HTDemucs en C++ (DemucsNet) frente a PyTorch, capa a capa.
//
// Las referencias las escribe D:\BeatShufflerData\train\referencias_cpp.py con los mismos pesos
// redondeados a float16: la salida de cada codificador, del transformer y de cada decodificador
// para un segmento de 7,8 s de StemGMD, la salida del segmento y la separacion completa (troceado
// de apply_model + reparto del residuo) de 17 s de IDMT.
//
// Uso: BeatShufflerDemucsCheck <htdemucs_drums.bsnn> <referencias.bsrf>

#include "dsp/DemucsNet.h"
#include <juce_core/juce_core.h>
#include <cmath>
#include <iostream>
#include <map>

using namespace bs;

namespace
{
    struct Ref
    {
        std::vector<int> dims;
        std::vector<float> data;
    };

    std::map<std::string, Ref> readRefs (const juce::File& f)
    {
        std::map<std::string, Ref> refs;
        juce::FileInputStream in (f);
        char magic[4] {};
        if (! in.openedOk() || in.read (magic, 4) != 4 || std::memcmp (magic, "BSRF", 4) != 0)
            return refs;
        const int n = in.readInt();
        for (int k = 0; k < n; ++k)
        {
            const int len = in.readInt();
            std::string name ((size_t) len, '\0');
            in.read (name.data(), len);
            Ref r;
            r.dims.resize ((size_t) in.readInt());
            size_t total = 1;
            for (auto& d : r.dims) { d = in.readInt(); total *= (size_t) d; }
            r.data.resize (total);
            in.read (r.data.data(), (int) (total * sizeof (float)));
            refs[name] = std::move (r);
        }
        return refs;
    }

    /** Error relativo ||a - b|| / ||b|| (en dB, mas negativo es mejor) y error maximo. */
    void compare (const std::string& name, const float* a, const std::vector<float>& b, size_t n, double& worstDb)
    {
        double num = 0.0, den = 0.0, mx = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double d = (double) a[i] - b[i];
            num += d * d;
            den += (double) b[i] * b[i];
            mx = std::max (mx, std::abs (d));
        }
        const double rel = 10.0 * std::log10 ((num + 1.0e-30) / (den + 1.0e-30));
        worstDb = std::max (worstDb, rel);
        std::cout << "  " << juce::String (name).paddedRight (' ', 26) << " error relativo " << juce::String (rel, 1)
                  << " dB   maximo " << juce::String (mx, 7) << std::endl;
    }
}

int main (int argc, char* argv[])
{
    if (argc < 3)
    {
        std::cout << "Uso: BeatShufflerDemucsCheck <htdemucs_drums.bsnn> <referencias.bsrf>\n";
        return 1;
    }

    DemucsNet net;
    juce::String err;
    auto t0 = juce::Time::getMillisecondCounterHiRes();
    if (! net.load (juce::File (juce::String (argv[1])), err))
    {
        std::cout << "No se puede cargar el modelo: " << err << std::endl;
        return 1;
    }
    std::cout << "Modelo cargado en " << juce::String ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0, 2) << " s\n";

    const auto refs = readRefs (juce::File (juce::String (argv[2])));
    if (refs.empty())
    {
        std::cout << "No se pueden leer las referencias\n";
        return 1;
    }

    double worst = -1000.0;
    int missing = 0;

    // 1. Un segmento (la entrada de 343980 muestras se rellena con ceros hasta 8 s, como hace la red)
    {
        const auto& in = refs.at ("seg.in");
        const int n = in.dims[1];
        DemucsNet::Stereo mix;
        for (int ch = 0; ch < 2; ++ch)
        {
            mix[(size_t) ch].assign ((size_t) DemucsNet::segmentLength, 0.0f);
            std::copy (in.data.begin() + (std::ptrdiff_t) ch * n, in.data.begin() + (std::ptrdiff_t) (ch + 1) * n, mix[(size_t) ch].begin());
        }

        std::cout << "Segmento de " << n << " muestras, capa a capa:\n";
        DemucsNet::Output out;
        t0 = juce::Time::getMillisecondCounterHiRes();
        net.forward (mix, out, [&] (const std::string& name, const std::vector<int>& dims, const float* data)
        {
            const auto it = refs.find (name);
            if (it == refs.end())
            {
                std::cout << "  " << name << ": no hay referencia\n";
                ++missing;
                return;
            }
            if (it->second.dims != dims)
            {
                std::cout << "  " << name << ": dimensiones distintas\n";
                worst = 1000.0;
                return;
            }
            compare (name, data, it->second.data, it->second.data.size(), worst);
        });
        const double secs = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;

        const auto& ref = refs.at ("seg.out");   // (5, 2, n)
        std::vector<float> flat;
        for (int s = 0; s < DemucsNet::numSources; ++s)
            for (int ch = 0; ch < 2; ++ch)
                flat.insert (flat.end(), out[(size_t) s][(size_t) ch].begin(), out[(size_t) s][(size_t) ch].begin() + n);
        compare ("salida del segmento", flat.data(), ref.data, ref.data.size(), worst);
        std::cout << "  (" << juce::String (secs, 2) << " s para 8 s de audio)\n";
    }

    // 2. Separacion completa de una mezcla larga
    {
        const auto& in = refs.at ("largo.in");
        const int n = in.dims[1];
        DemucsNet::Stereo mix;
        for (int ch = 0; ch < 2; ++ch)
            mix[(size_t) ch].assign (in.data.begin() + (std::ptrdiff_t) ch * n, in.data.begin() + (std::ptrdiff_t) (ch + 1) * n);

        DemucsNet::Output out;
        t0 = juce::Time::getMillisecondCounterHiRes();
        net.separate (mix, out);
        const double secs = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;

        const auto& ref = refs.at ("largo.out");
        std::vector<float> flat;
        for (int s = 0; s < DemucsNet::numSources; ++s)
            for (int ch = 0; ch < 2; ++ch)
                flat.insert (flat.end(), out[(size_t) s][(size_t) ch].begin(), out[(size_t) s][(size_t) ch].end());
        std::cout << "Separacion completa de " << juce::String (n / 44100.0, 1) << " s:\n";
        compare ("pistas", flat.data(), ref.data, ref.data.size(), worst);

        double num = 0.0, den = 0.0;   // las pistas suman la mezcla
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < n; ++i)
            {
                double s = 0.0;
                for (int k = 0; k < DemucsNet::numSources; ++k) s += out[(size_t) k][(size_t) ch][(size_t) i];
                num += (s - mix[(size_t) ch][(size_t) i]) * (s - mix[(size_t) ch][(size_t) i]);
                den += (double) mix[(size_t) ch][(size_t) i] * mix[(size_t) ch][(size_t) i];
            }
        std::cout << "  suma de las pistas frente a la mezcla: " << juce::String (10.0 * std::log10 ((num + 1e-30) / den), 1) << " dB\n";
        std::cout << "  (" << juce::String (secs, 1) << " s)\n";
    }

    // Float32 con otro orden de operaciones: se espera del orden de -100 dB o menos
    const bool ok = worst < -80.0 && missing == 0;
    std::cout << (ok ? "BIEN" : "MAL") << ": peor error relativo " << juce::String (worst, 1) << " dB" << std::endl;
    return ok ? 0 : 1;
}
