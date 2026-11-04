#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace bs
{

/** Ficha que se arrastra al DAW: al empezar a arrastrar genera los archivos
    (audio, MIDI o stems) y se los pasa a Ableton como si vinieran del explorador. */
class DragChip : public juce::Component,
                 public juce::SettableTooltipClient
{
public:
    enum class Icon { Wave, Midi, Stems };

    DragChip (const juce::String& title, const juce::String& subtitle, Icon icon, juce::Colour colour);

    /** Crea los archivos y devuelve sus rutas (vacio = nada que arrastrar). */
    std::function<juce::StringArray()> createFiles;
    std::function<void (const juce::StringArray&)> onDragged;

    void setChipColour (juce::Colour c)   { colour = c; repaint(); }
    bool isDragging() const noexcept      { return dragging; }

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override  { repaint(); }
    void mouseExit (const juce::MouseEvent&) override   { repaint(); }
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override     { dragging = false; repaint(); }

private:
    juce::String title, subtitle;
    Icon icon;
    juce::Colour colour;
    bool dragging = false;
};

} // namespace bs
