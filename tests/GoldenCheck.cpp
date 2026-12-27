// Huella exacta de lo que produce el motor: golpes, capas, patrones de cada genero y audio renderizado.
// Se guarda antes de una limpieza y se compara despues: una limpieza no puede cambiar ninguna huella.
//
//   BeatShufflerGoldenCheck <salida.txt> <carpeta para el audio> <audio 1> [audio 2...]
//
// Y para cambiar de JUCE (o de compilador), lo que pasa por sus lectores y grabadores:
//   BeatShufflerGoldenCheck --proyectos <salida.txt> <carpeta>      abre los .proyecto que otra version dejo ahi
//   BeatShufflerGoldenCheck --clips <salida.txt> <carpeta> <archivo...>   clips soltados: WAV, FLAC, MP3...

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

    juce::String hashOf (const juce::File& file)
    {
        juce::MemoryBlock data;
        file.loadFileAsData (data);
        Hash h;
        h.bytes (data.getData(), data.getSize());
        return h.text() + " (" + juce::String ((juce::int64) data.getSize()) + " bytes)";
    }

    /** Todo lo que se oye de una sesion: su audio, sus capas, sus golpes y el patron renderizado. */
    juce::String soundOf (const bs::Session& session)
    {
        Hash audio, layers, pattern, render;
        audio.audio (*session.recording.audio);
        if (session.recording.layers != nullptr)
            layers.audio (*session.recording.layers);
        addPattern (pattern, session.pattern);
        render.audio (bs::Exporter::render (session, {}));
        return "audio " + audio.text() + " capas " + layers.text() + " golpes " + hashOf (session.slices)
               + " patron " + pattern.text() + " render " + render.text();
    }

    void saveRaw (const juce::AudioBuffer<float>& audio, const juce::File& file)
    {
        file.deleteFile();
        juce::FileOutputStream out (file);
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            out.write (audio.getReadPointer (ch), sizeof (float) * (size_t) audio.getNumSamples());
    }

    /** Los toms y la percusion que se anaden, de cada kit: los sampleados se leen de un FLAC. */
    void addedKits (std::ofstream& out, const bs::Session& session)
    {
        for (int tom = 0; tom < (int) bs::TomSource::Count; ++tom)
            for (int perc = 0; perc < (int) bs::PercSource::Count; ++perc)
                if (tom == 0 || perc == 0)
                {
                    auto with = session;
                    if (! bs::isPercSourceAvailable ((bs::PercSource) perc))
                    {
                        out << "  FALTA el kit " << bs::getPercSourceName ((bs::PercSource) perc) << "\n";
                        continue;
                    }
                    bs::AddedKit::attach (with, (bs::TomSource) tom, (bs::PercSource) perc);
                    Hash h;
                    if (with.recording.layers != nullptr)
                        h.audio (*with.recording.layers);
                    out << "  kit " << tom << "/" << perc << " " << h.text() << " " << hashOf (with.slices) << "\n";
                }
    }

    /** El proyecto como lo guarda el DAW (audio en FLAC), lo que se exporta y lo que se vuelve a abrir. */
    void savedFiles (std::ofstream& out, const bs::Session& session, const juce::File& base)
    {
        const auto project = base.withFileExtension ("proyecto"), wav = base.withFileExtension ("wav"), midi = base.withFileExtension ("mid");
        for (const auto& f : { project, wav, midi })
            f.deleteFile();
        {
            juce::FileOutputStream stream (project);
            bs::SessionIO::toValueTree (session).writeToStream (stream);
        }
        bs::Exporter::writeWav (bs::Exporter::render (session, {}), session.recording.sampleRate, wav);
        bs::Exporter::writeMidi (bs::Exporter::buildMidi (session, {}, false), midi);

        juce::FileInputStream stream (project);
        bs::Session again;
        out << "  proyecto " << (bs::SessionIO::fromValueTree (juce::ValueTree::readFromStream (stream), again) ? soundOf (again) : juce::String ("NO SE ABRE")) << "\n"
            << "  wav " << hashOf (wav) << " midi " << hashOf (midi) << "\n";
    }

    int openProjects (std::ofstream& out, const juce::File& folder)
    {
        auto files = folder.findChildFiles (juce::File::findFiles, false, "*.proyecto");
        files.sort();
        for (const auto& file : files)
        {
            juce::FileInputStream stream (file);
            bs::Session session;
            const bool opened = bs::SessionIO::fromValueTree (juce::ValueTree::readFromStream (stream), session);
            out << file.getFileName() << " " << (opened ? soundOf (session) : juce::String ("NO SE ABRE")) << "\n";
        }
        std::cout << files.size() << " proyectos" << std::endl;
        return files.isEmpty() ? 1 : 0;
    }

    int openClips (std::ofstream& out, const juce::File& folder, const juce::StringArray& paths)
    {
        for (const auto& path : paths)
        {
            const juce::File file (path);
            bs::Recording recording;
            juce::String tempoSource;
            const auto error = bs::AudioFileLoader::load (file, {}, recording, tempoSource);
            out << file.getFileName() << " ";
            if (error.isNotEmpty())
            {
                out << "ERROR " << error << "\n";
                continue;
            }
            Hash h;
            h.audio (*recording.audio);
            out << recording.bpm << " BPM, " << recording.bars << " compases, " << recording.audio->getNumSamples() << " muestras, " << h.text() << "\n";
            saveRaw (*recording.audio, folder.getChildFile (file.getFileName() + ".raw"));
        }
        return 0;
    }
}

int main (int argc, char* argv[])
{
    if (argc < 4)
    {
        std::cout << "Uso: BeatShufflerGoldenCheck <salida.txt> <carpeta para el audio> <audio 1> [audio 2...]" << std::endl;
        return 2;
    }

    const juce::String first (argv[1]);
    if (first == "--proyectos" || first == "--clips")
    {
        std::ofstream list (argv[2]);
        const juce::File folder (juce::String::fromUTF8 (argv[3]));
        folder.createDirectory();
        juce::StringArray files;
        for (int a = 4; a < argc; ++a)
            files.add (juce::String::fromUTF8 (argv[a]));
        return first == "--clips" ? openClips (list, folder, files) : openProjects (list, folder);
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
                if (mode == bs::SeparationMode::Fast && sensitivity == 0.5f)
                    addedKits (out, session);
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
                savedFiles (out, session, audioFolder.getChildFile (name + "_" + juce::String ((int) mode)));
            }

        out.flush();
        std::cout << file.getFileName() << " hecho" << std::endl;
    }
    return 0;
}
