#pragma once

#include <juce_core/juce_core.h>

namespace bs
{

/** Busca un archivo que va con el plugin: dentro del paquete (Contents/Resources), en la carpeta
    BeatShuffler.resources (en Windows un .clap es un archivo suelto), junto al binario o en
    %APPDATA%/BeatShuffler/models. File vacio si no esta. */
inline juce::File findPluginResource (const juce::String& name)
{
    const auto binary = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    const juce::File candidates[] = {
        // Windows: BeatShuffler.vst3/Contents/x86_64-win/BeatShuffler.vst3
        // Mac:     BeatShuffler.vst3/Contents/MacOS/BeatShuffler (y lo mismo en .component)
        binary.getParentDirectory().getParentDirectory().getChildFile ("Resources").getChildFile (name),
        binary.getParentDirectory().getChildFile ("BeatShuffler.resources").getChildFile (name),
        binary.getParentDirectory().getChildFile (name),
        juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("BeatShuffler/models").getChildFile (name),
        juce::File::getSpecialLocation (juce::File::commonApplicationDataDirectory).getChildFile ("BeatShuffler/models").getChildFile (name),
    };

    for (const auto& f : candidates)
        if (f.existsAsFile())
            return f;

    return {};
}

} // namespace bs
