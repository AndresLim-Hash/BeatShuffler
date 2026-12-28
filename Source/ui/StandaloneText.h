#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace bs
{

/** Los textos de la ventana de JUCE del programa suelto (menu, avisos, ajustes de audio), en español. */
inline void useSpanishStandaloneText()
{
    juce::LocalisedStrings::setCurrentMappings (new juce::LocalisedStrings (juce::String::fromUTF8 (R"TXT(language: Spanish
countries: es

"Options" = "Opciones"
"Audio/MIDI Settings..." = "Ajustes de audio..."
"Audio/MIDI Settings" = "Ajustes de audio"
"Save current state..." = "Guardar la sesión..."
"Load a saved state..." = "Abrir una sesión guardada..."
"Reset to default state" = "Empezar de cero"
"Save current state" = "Guardar la sesión"
"Load a saved state" = "Abrir una sesión guardada"
"Error whilst saving" = "No se ha podido guardar"
"Error whilst loading" = "No se ha podido abrir"
"Couldn't write to the specified file!" = "No se puede escribir en ese archivo."
"Couldn't read from the specified file!" = "No se puede leer ese archivo."
"Audio input is muted to avoid feedback loop" = "La entrada está silenciada para que no se acople. Para grabar, actívala en Ajustes"
"Settings..." = "Ajustes..."
"Feedback Loop:" = "Acople:"
"Mute audio input" = "Silenciar la entrada de audio"
"Audio device type:" = "Tipo de dispositivo:"
"Output:" = "Salida:"
"Input:" = "Entrada:"
"Device:" = "Dispositivo:"
"Test" = "Probar"
"Active output channels:" = "Canales de salida:"
"Active input channels:" = "Canales de entrada:"
"Sample rate:" = "Frecuencia:"
"Audio buffer size:" = "Tamaño del búfer:"
"Control Panel" = "Panel de control"
"Show this device's control panel" = "Abrir el panel de este dispositivo"
"Reset Device" = "Reiniciar"
"Show advanced settings..." = "Más ajustes..."
"Active MIDI inputs:" = "Entradas MIDI:"
"No MIDI inputs available" = "No hay entradas MIDI"
"none" = "ninguno"
"(no audio output channels found)" = "(no hay canales de salida)"
"(no audio input channels found)" = "(no hay canales de entrada)"
"Error when trying to open audio device!" = "No se ha podido abrir el dispositivo de audio"
"OK" = "Aceptar"
"Cancel" = "Cancelar"
)TXT"), false));
}

/** JUCE deja sin traducir algunos botones y avisos de su ventana: se cambian ya creados. */
inline void translateStandaloneWindow (juce::Component& c)
{
    if (auto* button = dynamic_cast<juce::Button*> (&c))
        button->setButtonText (juce::translate (button->getButtonText()));
    else if (auto* label = dynamic_cast<juce::Label*> (&c))
        label->setText (juce::translate (label->getText()), juce::dontSendNotification);

    for (auto* child : c.getChildren())
        if (dynamic_cast<juce::AudioProcessorEditor*> (child) == nullptr)      // la ventana de BeatShuffler ya esta en español
            translateStandaloneWindow (*child);
}

} // namespace bs
