// Huella exacta de lo que produce el motor: golpes, capas, patrones de cada genero y audio renderizado.
// Se guarda antes de una limpieza y se compara despues: una limpieza no puede cambiar ninguna huella.
//
//   BeatShufflerGoldenCheck <salida.txt> <carpeta para el audio> <audio 1> [audio 2...]

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/AudioFileLoader.h"
#include "dsp/DrumAnalyzer.h"
#include "dsp/AddedKit.h"
#include "export/Exporter.h"
#include "gen/PatternGenerator.h"
#include "gen/Styles.h"
#include "model/Pattern.h"
#include <fstream>
#include <iostream>

namespace
{
    struct Hash
    {
        juce::uint64 value = 1469598103934665603ULL;

        void bytes (const void* data, size_t size)
        {
            const auto* p = static_cast<const juce::uint8*> (data);
            for (size_t i = 0; i < size; ++i)
                value = (value ^ p[i]) * 1099511628211ULL;
        }

        template <typename T> void add (T v) { bytes (&v, sizeof (v)); }

        void audio (const juce::AudioBuffer<float>& b)
        {
            add (b.getNumChannels());
            add (b.getNumSamples());
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                bytes (b.getReadPointer (ch), sizeof (float) * (size_t) b.getNumSamples());
        }

        juce::String text() const { return juce::String::toHexString ((juce::int64) value); }
    };

    juce::String hashOf (const std::vector<bs::Slice>& slices)
    {
        Hash h;
        for (const auto& s : slices)
        {
            h.add (s.start); h.add (s.length); h.add ((int) s.cls); h.add (s.confidence); h.add (s.midiNote); h.add (s.velocity);
            h.add (s.pitchHz); h.add (s.group); h.add (s.electronic); h.add (s.reference); h.add (s.layerStart); h.add (s.attack);
            h.add (s.generated); h.add (s.cleanStart); h.add (s.cleanLength);
        }
        return h.text();
    }

    void addPattern (Hash& h, const bs::Pattern& p)
    {
        for (const auto& hit : p.hits)
        {
            h.add (hit.sliceIndex);
            h.add (hit.ppq);
            h.add (hit.gain);
        }
    }

    void saveRaw (const juce::AudioBuffer<float>& audio, const juce::File& file)
    {
        file.deleteFile();
        juce::FileOutputStream out (file);
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            out.write (audio.getReadPointer (ch), sizeof (float) * (size_t) audio.getNumSamples());
    }
}

int main (int argc, char* argv[])
{
    if (argc < 4)
    {
        std::cout << "Uso: BeatShufflerGoldenCheck <salida.txt> <carpeta para el audio> <audio 1> [audio 2...]" << std::endl;
        return 2;
    }

    std::ofstream out (argv[1]);
    const juce::File audioFolder (juce::String::fromUTF8 (argv[2]));
    audioFolder.createDirectory();

    for (int a = 3; a < argc; ++a)
    {
        const juce::File file (juce::String::fromUTF8 (argv[a]));
        bs::Recording recording;
        juce::String tempoSource;
        const auto error = bs::AudioFileLoader::load (file, {}, recording, tempoSource);
        if (error.isNotEmpty())
        {
            std::cout << file.getFileName() << ": " << error << std::endl;
            return 1;
        }

        const auto name = juce::String (a - 3);
        out << name << " " << recording.bpm << " BPM, " << recording.bars << " compases, " << recording.audio->getNumSamples() << " muestras\n";

        for (const auto mode : { bs::SeparationMode::Off, bs::SeparationMode::Fast, bs::SeparationMode::HQ, bs::SeparationMode::Stem })
            for (const float sensitivity : { 0.5f, 0.8f })
            {
                if (mode == bs::SeparationMode::HQ && sensitivity != 0.5f)
                    continue;

                bs::AnalysisOptions options;
                options.separation = mode;
                options.sensitivity = sensitivity;
                auto result = bs::DrumAnalyzer::analyze (recording, options);

                Hash layers;
                if (result.layers != nullptr)
                    layers.audio (*result.layers);
                out << name << " modo " << (int) mode << " sensibilidad " << sensitivity << ": " << result.slices.size() << " golpes "
                    << hashOf (result.slices) << " capas " << layers.text() << "\n";

                bs::Session session;
                session.recording = recording;
                session.recording.layers = result.layers;
                session.slices = std::move (result.slices);
                session.pattern = bs::PatternOps::makeOriginal (session.recording, session.slices);
                bs::AddedKit::attach (session, bs::TomSource::Made, bs::PercSource::Made);

                Hash original;
                original.audio (bs::Exporter::render (session, {}));
                out << "  render " << original.text() << "\n";

                if (sensitivity != 0.5f || mode == bs::SeparationMode::Off)
                    continue;

                Hash patterns;
                for (int style = 0; style < (int) bs::StyleId::Count; ++style)
                    for (int genMode = 0; genMode < (int) bs::GenMode::Count; ++genMode)
                        for (const float intensity : { 0.25f, 0.75f })
                            for (juce::uint32 seed = 1; seed <= 3; ++seed)
                            {
                                bs::GeneratorSettings settings;
                                settings.style = (bs::StyleId) style;
                                settings.mode = (bs::GenMode) genMode;
                                settings.intensity = intensity;
                                settings.fillLength = (bs::FillLength) (seed % (juce::uint32) bs::FillLength::Count);
                                addPattern (patterns, bs::PatternGenerator::generate (session, session.pattern, settings, 0.0, 0.0, seed));
                            }
                out << "  patrones " << patterns.text() << "\n";

                bs::GeneratorSettings rolled;
                rolled.style = bs::findStyle ("rock");
                rolled.mode = bs::GenMode::Fill;
                rolled.fillLength = bs::FillLength::OneBar;
                session.pattern = bs::PatternGenerator::generate (session, session.pattern, rolled, 0.0, 0.0, 5);
                const auto render = bs::Exporter::render (session, {});
                Hash generated;
                generated.audio (render);
                out << "  render de un fill " << generated.text() << "\n";
                saveRaw (render, audioFolder.getChildFile (name + "_" + juce::String ((int) mode) + ".raw"));
            }

        out.flush();
        std::cout << file.getFileName() << " hecho" << std::endl;
    }
    return 0;
}
