#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "model/DrumTypes.h"

namespace bs
{

/** Colores del tema activo. Cambian con applyTheme() (los usa toda la interfaz). */
namespace Palette
{
    inline juce::Colour bgTop      { 0xff141722 };
    inline juce::Colour bgBottom   { 0xff08090e };
    inline juce::Colour panel      { 0xff161a26 };
    inline juce::Colour panelEdge  { 0xff262c3d };
    inline juce::Colour accent     { 0xff33d6ff };
    inline juce::Colour accent2    { 0xffb05cff };
    inline juce::Colour record     { 0xffff3d6e };
    inline juce::Colour text       { 0xffe8ecf5 };
    inline juce::Colour textDim    { 0xff8a93a6 };
    inline juce::Colour pointer    { 0xffffffff };   // raya de los pomos
    inline juce::Colour success    { 0xff4dffb8 };   // avisos de "hecho"
    inline bool light = false;
}

enum class ThemeId : int { Neon, Graphite, Sunset, Light, Count };

juce::String getThemeName (ThemeId);
void applyTheme (ThemeId);
ThemeId getCurrentTheme();

/** Color de un tipo de sonido ajustado al tema (mas oscuro sobre fondo claro). */
juce::Colour classColour (DrumClass c);

/** Dibuja un trazo con halo de luz (varias pasadas con alfa decreciente). */
void strokeWithGlow (juce::Graphics& g, const juce::Path& path, juce::Colour colour, float thickness, float glow = 6.0f);

/** Candado (cerrado o abierto) dentro de un rectangulo. */
void drawLock (juce::Graphics& g, juce::Rectangle<float> area, bool closed, juce::Colour colour);

class BeatShufflerLookAndFeel : public juce::LookAndFeel_V4
{
public:
    BeatShufflerLookAndFeel();

    /** Vuelve a leer los colores del tema activo. */
    void refreshColours();

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool isMouseOverButton, bool isButtonDown) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool isMouseOverButton, bool isButtonDown) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPosProportional,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;

    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
};

} // namespace bs
