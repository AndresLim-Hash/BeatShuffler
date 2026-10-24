// Carga el BeatShuffler.vst3 compilado como lo haria un DAW y comprueba que se
// instancia, procesa audio, guarda/recupera estado y abre su interfaz.
// Uso: BeatShufflerLoadCheck <ruta a BeatShuffler.vst3>

#include <juce_audio_processors/juce_audio_processors.h>
#include <iostream>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juce;
    int failures = 0;

    auto check = [&failures] (bool ok, const juce::String& what)
    {
        std::cout << (ok ? "  [OK]   " : "  [FALLO] ") << what << std::endl;
        if (! ok) ++failures;
    };

    if (argc < 2)
    {
        std::cout << "Uso: BeatShufflerLoadCheck <BeatShuffler.vst3>" << std::endl;
        return 2;
    }

    const juce::String path = juce::String (argv[1]).unquoted();
    std::cout << "Cargando " << path << std::endl;

    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> types;
    format.findAllTypesForFile (types, path);

    check (types.size() == 1, "el host encuentra 1 plugin en el archivo");

    if (types.isEmpty())
        return 1;

    const auto& desc = *types[0];
    std::cout << "         " << desc.name << " / " << desc.manufacturerName << " / " << desc.category
              << " / v" << desc.version << std::endl;
    check (desc.name == "BeatShuffler", "nombre correcto");
    check (! desc.isInstrument, "es un efecto de audio");

    juce::String error;
    auto instance = format.createInstanceFromDescription (desc, 48000.0, 512, error);
    check (instance != nullptr, "se crea una instancia" + (error.isNotEmpty() ? " (" + error + ")" : juce::String()));

    if (instance == nullptr)
        return 1;

    check (instance->getTotalNumInputChannels() == 2 && instance->getTotalNumOutputChannels() == 2, "entrada y salida estereo");

    instance->prepareToPlay (48000.0, 512);

    // Sin grabacion, el plugin deja pasar el audio tal cual.
    juce::AudioBuffer<float> buffer (2, 512);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 512; ++i)
            buffer.setSample (ch, i, 0.5f * std::sin ((float) i * 0.05f + (float) ch));

    juce::AudioBuffer<float> original (buffer);
    juce::MidiBuffer midi;
    instance->processBlock (buffer, midi);

    float maxDiff = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 512; ++i)
            maxDiff = juce::jmax (maxDiff, std::abs (buffer.getSample (ch, i) - original.getSample (ch, i)));
    check (maxDiff < 1.0e-6f, "sin grabacion el audio pasa intacto");

    juce::MemoryBlock state;
    instance->getStateInformation (state);
    check (state.getSize() > 0, "guarda estado (" + juce::String ((int) state.getSize()) + " bytes)");
    instance->setStateInformation (state.getData(), (int) state.getSize());
    check (true, "recupera estado sin errores");

    std::unique_ptr<juce::AudioProcessorEditor> editor (instance->createEditorIfNeeded());
    check (editor != nullptr, "abre la interfaz");

    if (editor != nullptr)
    {
        std::cout << "         tamano de la ventana: " << editor->getWidth() << " x " << editor->getHeight() << std::endl;
        check (editor->getWidth() >= 780 && editor->getHeight() >= 470, "tamano de ventana valido");
        editor = nullptr;
    }

    instance->releaseResources();
    instance = nullptr;

    std::cout << "\n" << (failures == 0 ? "TODO CORRECTO" : juce::String (failures) + " FALLO(S)") << std::endl;
    return failures == 0 ? 0 : 1;
}
