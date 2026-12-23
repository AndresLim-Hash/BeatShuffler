// Comprueba HitListener (ADTOF en C++) frente a PyTorch: el espectro de entrada y lo que oye.
// Las referencias las escribe tools/convert_adtof.py.
//
// Uso: BeatShufflerHitListenerCheck <audio.wav> <referencias.bsrf>
// adtof_drums.bsnn tiene que estar junto al programa.

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/HitListener.h"
#include <iostream>
#include <map>

using namespace bs;

int main (int argc, char* argv[])
{
    if (argc < 3 || ! HitListener::isAvailable())
    {
        std::cout << "Uso: BeatShufflerHitListenerCheck <audio.wav> <referencias.bsrf> (con adtof_drums.bsnn al lado)\n";
        return 1;
    }

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (juce::File (juce::String (argv[1]))));
    juce::FileInputStream in { juce::File (juce::String (argv[2])) };
    char magic[4] {};
    if (reader == nullptr || ! in.openedOk() || in.read (magic, 4) != 4 || std::memcmp (magic, "BSRF", 4) != 0)
    {
        std::cout << "No se pueden leer el audio o las referencias\n";
        return 1;
    }

    std::map<std::string, std::vector<float>> refs;
    for (int k = in.readInt(); k > 0; --k)
    {
        std::string name ((size_t) in.readInt(), '\0');
        in.read (name.data(), (int) name.size());
        size_t total = 1;
        for (int d = in.readInt(); d > 0; --d) total *= (size_t) in.readInt();
        auto& r = refs[name];
        r.resize (total);
        in.read (r.data(), (int) (total * sizeof (float)));
    }

    const int n = (int) reader->lengthInSamples, channels = (int) reader->numChannels;
    juce::AudioBuffer<float> audio (channels, n);
    reader->read (&audio, 0, n, 0, true, true);
    std::vector<float> mono ((size_t) n, 0.0f);
    for (int ch = 0; ch < channels; ++ch)
        for (int i = 0; i < n; ++i)
            mono[(size_t) i] += audio.getSample (ch, i) / (float) channels;

    int bad = 0;
    auto worst = [] (const std::vector<float>& a, const std::vector<float>& b)
    {
        if (a.size() != b.size()) return 1.0e9;
        double d = 0.0;
        for (size_t i = 0; i < a.size(); ++i) d = juce::jmax (d, (double) std::abs (a[i] - b[i]));
        return d;
    };
    auto check = [&] (const juce::String& what, double value, double limit)
    {
        std::cout << (value <= limit ? "  [OK]   " : "  [MAL]  ") << what << ": diferencia maxima " << value << " (limite " << limit << ")" << std::endl;
        bad += value <= limit ? 0 : 1;
    };

    int frames = 0;
    check ("espectro", worst (HitListener::features (mono.data(), n, reader->sampleRate, frames), refs["features"]), 1.0e-3);

    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    const auto heard = HitListener::hear (mono.data(), n, reader->sampleRate);
    std::cout << "  " << frames << " tramas (" << juce::String (n / reader->sampleRate, 1) << " s de audio) en "
              << juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 0) << " ms\n";

    // PyTorch: kick, caja, tom, hat, plato
    const std::array<int, 5> family { OnsetNet::Kick, OnsetNet::Snare, OnsetNet::Tom, OnsetNet::Hat, OnsetNet::Cymbal };
    std::vector<float> ours;
    for (int f = 0; f < heard.frames; ++f)
        for (int o = 0; o < 5; ++o)
            ours.push_back (heard.at (f, family[(size_t) o]));
    check ("lo que oye, con los mismos pesos", worst (ours, refs["activations"]), 2.0e-3);
    check ("lo que oye, con los pesos originales (float32)", worst (ours, refs["exact"]), 5.0e-3);

    std::cout << (bad == 0 ? "\nTODO CORRECTO\n" : "\nHAY FALLOS\n");
    return bad;
}
