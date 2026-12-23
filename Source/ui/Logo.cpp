#include "ui/Logo.h"
#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

void drawLogo (juce::Graphics& g, juce::Rectangle<float> area)
{
    // Como los demas de la familia: el nombre en dos colores y debajo, pequeño, la marca y la version.
    // Lo suyo es el "ff": dos golpes que han cambiado de sitio, uno sube y el otro baja.
    const auto font = uiFont (28.0f, true).withExtraKerningFactor (-0.01f);
    const float base = area.getY() + 27.0f;
    float x = area.getX();

    const auto write = [&] (const char* text, juce::Colour colour, float up)
    {
        juce::GlyphArrangement line;
        line.addLineOfText (font, text, x, base - up);
        g.setColour (colour);
        line.draw (g);
        x += juce::GlyphArrangement::getStringWidth (font, text);
    };

    write ("Beat", Palette::text, 0.0f);
    write ("Shu", Palette::accent, 0.0f);
    write ("f", Palette::accent, 2.5f);
    write ("f", Palette::accent, -2.5f);
    write ("ler", Palette::accent, 0.0f);

    g.setColour (Palette::dim);
    g.setFont (capsFont (10.5f));
    g.drawText (u8 ("BLACKPANDA  ·  v" BEATSHUFFLER_VERSION), area.withTrimmedTop (33.0f).withHeight (14.0f).withTrimmedLeft (1.0f),
                juce::Justification::centredLeft, false);
}

} // namespace bs
