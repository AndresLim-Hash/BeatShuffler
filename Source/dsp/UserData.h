#pragma once

#include <juce_core/juce_core.h>

namespace bs
{

/** Otra carpeta para los datos del usuario (ajustes y correcciones aprendidas), o File() si
    son los de verdad. La usan las comprobaciones: prueban a cambiar el tema o a decir que un
    kick es un cencerro, y eso no puede acabar en el plugin de quien las pasa. Es una variable
    de entorno para que tambien valga con programas ajenos (pluginval, el validador de Steinberg). */
inline juce::File userDataOverride()
{
    const auto path = juce::SystemStats::getEnvironmentVariable ("BEATSHUFFLER_DATOS", {});
    return juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();
}

} // namespace bs
