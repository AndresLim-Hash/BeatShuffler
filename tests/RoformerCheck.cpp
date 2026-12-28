// Comprueba la red grande en C++ (RoformerNet) frente a PyTorch, por partes.
//
// Las referencias las escribe referencias_roformer.py (con los datos de entrenamiento, fuera del
// repositorio) con los mismos pesos en float16: "in", cada parte intermedia, "out", y una
// separacion larga ("largo.in" / "largo.out").
//
// Uso: BeatShufflerRoformerCheck <roformer_drums.bsnn> <referencias.bsrf>
//      BeatShufflerRoformerCheck --combina <entrada.f32> <salida.f32>
// Lo segundo separa con las dos redes y las combina como el modo HQ, para compararlo con la misma
// combinacion en Python. Audio en float32 sin cabecera, canal tras canal a 44,1 kHz (2 canales); la
// salida lleva seguidas las 5 pistas de la pequena, las 6 de la grande y las 6 combinadas.

#include "dsp/DemucsNet.h"
#include "dsp/RoformerNet.h"
#include "dsp/StemSeparator.h"
#include <cmath>
#include <iostream>

using namespace bs;

int main (int argc, char* argv[])
{
    if (argc == 4 && juce::String (argv[1]) == "--combina")
    {
        juce::MemoryBlock data;
        if (! juce::File (juce::String (argv[2])).loadFileAsData (data))
            return 1;
        const auto n = data.getSize() / sizeof (float) / 2;
        const auto* p = static_cast<const float*> (data.getData());
        const std::array<std::vector<float>, 2> x { std::vector<float> (p, p + n), std::vector<float> (p + n, p + 2 * n) };
        juce::String error;
        DemucsNet small;
        RoformerNet big;
        DemucsNet::Output y;
        RoformerNet::Output z;
        if (! small.load (StemSeparator::findModelFile(), error) || ! big.load (RoformerNet::findModelFile(), error)
            || ! small.separate (x, y, {}) || ! big.separate (x, z, {}))
        {
            std::cout << error << "\n";
            return 1;
        }
        const juce::File file { juce::String (argv[3]) };
        file.deleteFile();
        juce::FileOutputStream out (file);
        const auto write = [&] (const auto& stems) { for (const auto& s : stems) for (const auto& ch : s) out.write (ch.data(), ch.size() * sizeof (float)); };
        write (y);
        write (z);
        StemSeparator::combine (x, y, z);
        write (z);
        return out.getStatus().wasOk() ? 0 : 1;
    }

    if (argc < 3)
    {
        std::cout << "Uso: BeatShufflerRoformerCheck <roformer_drums.bsnn> <referencias.bsrf>\n";
        return 1;
    }

    std::map<std::string, std::vector<float>> refs;
    {
        juce::FileInputStream in { juce::File (juce::String (argv[2])) };
        char magic[4] {};
        if (! in.openedOk() || in.read (magic, 4) != 4 || std::memcmp (magic, "BSRF", 4) != 0)
        {
            std::cout << "No se pueden leer las referencias\n";
            return 1;
        }
        for (int n = in.readInt(); n > 0; --n)
        {
            std::string name ((size_t) in.readInt(), '\0');
            in.read (name.data(), (int) name.size());
            std::vector<float> v ((size_t) in.readInt());
            in.read (v.data(), (int) (v.size() * sizeof (float)));
            refs[name] = std::move (v);
        }
    }

    const auto now = [] { return juce::Time::getMillisecondCounterHiRes() / 1000.0; };
    double worst = -1000.0;
    int missing = 0;
    auto compare = [&] (const std::string& name, const float* a, size_t n)
    {
        const auto it = refs.find (name);
        if (it == refs.end() || it->second.size() != n)
        {
            std::cout << "  " << name << ": sin referencia o de otro tamano\n";
            ++missing;
            return;
        }
        double num = 0.0, den = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double d = (double) a[i] - it->second[i];
            num += d * d;
            den += (double) it->second[i] * it->second[i];
        }
        const double db = 10.0 * std::log10 ((num + 1.0e-30) / (den + 1.0e-30));
        worst = std::isfinite (db) ? std::max (worst, db) : 1000.0;
        std::cout << "  " << juce::String (name).paddedRight (' ', 16) << juce::String (db, 1) << " dB" << std::endl;
    };
    auto stereo = [&] (const std::string& name)
    {
        const auto& v = refs.at (name);
        const auto half = (std::ptrdiff_t) v.size() / 2;
        return RoformerNet::Stereo { std::vector<float> (v.begin(), v.begin() + half), std::vector<float> (v.begin() + half, v.end()) };
    };
    auto flat = [] (const RoformerNet::Output& y)
    {
        std::vector<float> v;
        for (const auto& s : y)
            for (const auto& ch : s) v.insert (v.end(), ch.begin(), ch.end());
        return v;
    };

    RoformerNet net;
    juce::String error;
    double t0 = now();
    if (! net.load (juce::File (juce::String (argv[1])), error))
    {
        std::cout << "No se puede cargar el modelo: " << error << std::endl;
        return 1;
    }
    std::cout << "Modelo cargado en " << juce::String (now() - t0, 2) << " s\nUn segmento, por partes (error relativo):\n";

    RoformerNet::Output y;
    t0 = now();
    net.forward (stereo ("in"), y, [&] (const std::string& name, const float* d, size_t n)
    {
        const double pause = now();
        compare (name, d, n);
        t0 += now() - pause;
    });
    const double seconds = now() - t0;
    const auto one = flat (y);
    compare ("out", one.data(), one.size());
    std::cout << "  (" << juce::String (seconds, 2) << " s para 6 s de audio)\n";

    if (refs.count ("largo.in") > 0)
    {
        t0 = now();
        net.separate (stereo ("largo.in"), y);
        const double s = now() - t0;
        const auto whole = flat (y);
        compare ("largo.out", whole.data(), whole.size());
        std::cout << "  (" << juce::String (s, 1) << " s para " << juce::String ((double) refs["largo.in"].size() / 88200.0, 1) << " s de audio)\n";
    }

    const bool ok = worst < -80.0 && missing == 0;
    std::cout << (ok ? "BIEN" : "MAL") << ": peor error relativo " << juce::String (worst, 1) << " dB" << std::endl;
    return ok ? 0 : 1;
}
