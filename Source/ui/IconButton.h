#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace bs
{

/** Boton con un icono vectorial (deshacer, rehacer, borrar...). */
class IconButton : public juce::Button
{
public:
    enum class Icon { Undo, Redo, Trash, Gear, Help };

    IconButton (const juce::String& name, Icon icon);

    void paintButton (juce::Graphics&, bool isMouseOver, bool isButtonDown) override;

private:
    Icon icon;
};

} // namespace bs
