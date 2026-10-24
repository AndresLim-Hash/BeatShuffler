#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

void strokeWithGlow (juce::Graphics& g, const juce::Path& path, juce::Colour colour, float thickness, float glow)
{
    const int passes = 4;

    for (int i = passes; i > 0; --i)
    {
        const float t = (float) i / (float) passes;
        g.setColour (colour.withMultipliedAlpha (0.08f + 0.06f * (1.0f - t)));
        g.strokePath (path, juce::PathStrokeType (thickness + glow * t, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    g.setColour (colour);
    g.strokePath (path, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void drawLock (juce::Graphics& g, juce::Rectangle<float> area, bool closed, juce::Colour colour)
{
    const float s = juce::jmin (area.getWidth(), area.getHeight());
    const auto r = juce::Rectangle<float> (s, s).withCentre (area.getCentre());
    const auto body = r.withTrimmedTop (s * 0.45f).reduced (s * 0.12f, 0.0f);

    juce::Path shackle;
    const float w = body.getWidth() * 0.62f;
    const float x0 = body.getCentreX() - w * 0.5f + (closed ? 0.0f : w * 0.45f);
    shackle.startNewSubPath (x0, body.getY());
    shackle.lineTo (x0, r.getY() + s * 0.28f);
    shackle.quadraticTo (x0, r.getY() + s * 0.05f, x0 + w * 0.5f, r.getY() + s * 0.05f);
    shackle.quadraticTo (x0 + w, r.getY() + s * 0.05f, x0 + w, r.getY() + s * 0.28f);
    if (closed)
        shackle.lineTo (x0 + w, body.getY());

    g.setColour (colour);
    g.strokePath (shackle, juce::PathStrokeType (juce::jmax (1.2f, s * 0.11f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.fillRoundedRectangle (body, s * 0.08f);
}

//==============================================================================
namespace
{
    ThemeId currentTheme = ThemeId::Neon;
}

juce::String getThemeName (ThemeId t)
{
    switch (t)
    {
        case ThemeId::Neon:     return "Neon";
        case ThemeId::Graphite: return "Grafito";
        case ThemeId::Sunset:   return "Ocaso";
        case ThemeId::Light:    return "Claro";
        case ThemeId::Count:    break;
    }
    return {};
}

ThemeId getCurrentTheme() { return currentTheme; }

void applyTheme (ThemeId t)
{
    using namespace Palette;
    currentTheme = t;
    light = false;
    pointer = juce::Colours::white;

    switch (t)
    {
        case ThemeId::Graphite:   // gris sobrio, como un DAW
            bgTop = juce::Colour (0xff3b3d40); bgBottom = juce::Colour (0xff262729);
            panel = juce::Colour (0xff323336); panelEdge = juce::Colour (0xff4a4c50);
            accent = juce::Colour (0xffffa62b); accent2 = juce::Colour (0xff6fb6e8);
            record = juce::Colour (0xffff5a4e); text = juce::Colour (0xffe8e8e8); textDim = juce::Colour (0xffa3a5a8);
            success = juce::Colour (0xff9be36b);
            break;

        case ThemeId::Sunset:     // calido: naranjas y rosas
            bgTop = juce::Colour (0xff24161a); bgBottom = juce::Colour (0xff110a0c);
            panel = juce::Colour (0xff2b1b20); panelEdge = juce::Colour (0xff4a2c33);
            accent = juce::Colour (0xffff8f3d); accent2 = juce::Colour (0xffff4f8b);
            record = juce::Colour (0xffff3d3d); text = juce::Colour (0xfff7ebe6); textDim = juce::Colour (0xffb59a92);
            success = juce::Colour (0xffffd166);
            break;

        case ThemeId::Light:      // claro, para estudios con mucha luz
            bgTop = juce::Colour (0xfff4f6fa); bgBottom = juce::Colour (0xffdde2ea);
            panel = juce::Colour (0xffffffff); panelEdge = juce::Colour (0xffc6cdd8);
            accent = juce::Colour (0xff0a7cf0); accent2 = juce::Colour (0xff8a3fd4);
            record = juce::Colour (0xffe22d4b); text = juce::Colour (0xff1b2130); textDim = juce::Colour (0xff626c80);
            pointer = juce::Colour (0xff1b2130); success = juce::Colour (0xff12a36b);
            light = true;
            break;

        case ThemeId::Neon:
        case ThemeId::Count:
        default:                  // el original: oscuro con brillos cian y violeta
            bgTop = juce::Colour (0xff141722); bgBottom = juce::Colour (0xff08090e);
            panel = juce::Colour (0xff161a26); panelEdge = juce::Colour (0xff262c3d);
            accent = juce::Colour (0xff33d6ff); accent2 = juce::Colour (0xffb05cff);
            record = juce::Colour (0xffff3d6e); text = juce::Colour (0xffe8ecf5); textDim = juce::Colour (0xff8a93a6);
            success = juce::Colour (0xff4dffb8);
            currentTheme = ThemeId::Neon;
            break;
    }
}

juce::Colour classColour (DrumClass c)
{
    const auto base = getColour (c);

    if (Palette::light)
        return base.withMultipliedBrightness (0.78f).withMultipliedSaturation (1.15f);

    if (currentTheme == ThemeId::Graphite)
        return base.withMultipliedSaturation (0.8f);

    return base;
}

//==============================================================================
BeatShufflerLookAndFeel::BeatShufflerLookAndFeel()
{
    refreshColours();
}

void BeatShufflerLookAndFeel::refreshColours()
{
    setColour (juce::ResizableWindow::backgroundColourId, Palette::bgBottom);
    setColour (juce::TextButton::buttonColourId, Palette::panel);
    setColour (juce::TextButton::buttonOnColourId, Palette::accent);
    setColour (juce::TextButton::textColourOffId, Palette::textDim);
    setColour (juce::TextButton::textColourOnId, Palette::text);
    setColour (juce::Label::textColourId, Palette::text);
    setColour (juce::Slider::rotarySliderFillColourId, Palette::accent);
    setColour (juce::Slider::textBoxTextColourId, Palette::text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::PopupMenu::backgroundColourId, Palette::panel);
    setColour (juce::PopupMenu::textColourId, Palette::text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, Palette::accent.withAlpha (0.25f));
    setColour (juce::PopupMenu::highlightedTextColourId, Palette::text);
    setColour (juce::TooltipWindow::backgroundColourId, Palette::panel);
    setColour (juce::TooltipWindow::textColourId, Palette::text);
    setColour (juce::TooltipWindow::outlineColourId, Palette::panelEdge);
    setColour (juce::ComboBox::backgroundColourId, Palette::panel.brighter (0.06f));
    setColour (juce::ComboBox::textColourId, Palette::text);
    setColour (juce::ComboBox::outlineColourId, Palette::panelEdge);
    setColour (juce::ComboBox::arrowColourId, Palette::textDim);
    setColour (juce::ComboBox::focusedOutlineColourId, Palette::accent);
}

void BeatShufflerLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour&,
                                                     bool isMouseOverButton, bool isButtonDown)
{
    auto bounds = button.getLocalBounds().toFloat().reduced (1.5f);
    const float corner = 7.0f;
    const bool on = button.getToggleState();
    const auto accent = button.findColour (juce::TextButton::buttonOnColourId);

    if (on)
    {
        // Halo exterior
        for (int i = 3; i > 0; --i)
        {
            g.setColour (accent.withAlpha (0.07f * (float) (4 - i)));
            g.fillRoundedRectangle (bounds.expanded ((float) i * 1.5f), corner + (float) i);
        }

        g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.55f), bounds.getX(), bounds.getY(),
                                                 accent.withAlpha (0.25f), bounds.getX(), bounds.getBottom(), false));
    }
    else
    {
        const auto base = Palette::panel.brighter (isMouseOverButton ? 0.25f : 0.0f).darker (isButtonDown ? 0.2f : 0.0f);
        g.setGradientFill (juce::ColourGradient (base.brighter (0.12f), bounds.getX(), bounds.getY(),
                                                 base, bounds.getX(), bounds.getBottom(), false));
    }

    g.fillRoundedRectangle (bounds, corner);

    g.setColour (on ? accent.withAlpha (0.9f) : Palette::panelEdge.brighter (isMouseOverButton ? 0.3f : 0.0f));
    g.drawRoundedRectangle (bounds, corner, 1.0f);
}

juce::Font BeatShufflerLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return juce::Font (juce::FontOptions (juce::jmin (15.0f, (float) buttonHeight * 0.45f), juce::Font::bold));
}

void BeatShufflerLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    g.setFont (getTextButtonFont (button, button.getHeight()));
    g.setColour (button.getToggleState() ? Palette::text : Palette::textDim.brighter (button.isMouseOver() ? 0.4f : 0.0f));
    g.drawText (button.getButtonText(), button.getLocalBounds(), juce::Justification::centred, false);
}

void BeatShufflerLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                                                 float startAngle, float endAngle, juce::Slider& slider)
{
    // Todo proporcional al tamaño: el mismo dibujo vale para un pomo de 30 px o
    // de 90 px. El arco y la raya usan exactamente el mismo angulo.
    const auto area = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height);
    const float size = juce::jmax (8.0f, juce::jmin (area.getWidth(), area.getHeight()) - 2.0f);
    const auto centre = area.getCentre();
    const float radius = size * 0.5f;
    const float track = juce::jmax (2.0f, radius * 0.15f);
    const float glow = track * 1.6f;
    const float arcRadius = radius - track * 0.5f - glow * 0.5f;
    const float knobRadius = juce::jmax (2.0f, arcRadius - track * 0.5f - juce::jmax (1.5f, radius * 0.12f));
    const float proportion = juce::jlimit (0.0f, 1.0f, pos);
    const float angle = startAngle + proportion * (endAngle - startAngle);
    const auto accent = slider.findColour (juce::Slider::rotarySliderFillColourId)
                            .withMultipliedAlpha (slider.isEnabled() ? 1.0f : 0.35f);

    auto pointOnCircle = [&centre] (float r, float a)
    {
        // Convencion de JUCE: 0 rad = las 12, sentido horario (igual que addCentredArc).
        return juce::Point<float> (centre.x + r * std::sin (a), centre.y - r * std::cos (a));
    };

    juce::Path background;
    background.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, startAngle, endAngle, true);
    g.setColour (Palette::panelEdge);
    g.strokePath (background, juce::PathStrokeType (track, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (proportion > 0.001f)
    {
        juce::Path value;
        value.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, startAngle, angle, true);
        strokeWithGlow (g, value, accent, track, glow);
    }

    // Pomo
    const auto knob = juce::Rectangle<float> (knobRadius * 2.0f, knobRadius * 2.0f).withCentre (centre);
    g.setGradientFill (juce::ColourGradient (Palette::panel.brighter (0.4f), centre.x, knob.getY(),
                                             Palette::panel.darker (0.35f), centre.x, knob.getBottom(), false));
    g.fillEllipse (knob);
    g.setColour (Palette::panelEdge.brighter (0.25f));
    g.drawEllipse (knob.reduced (0.5f), 1.0f);

    // Raya del pomo, alineada con el final del arco
    juce::Path pointer;
    pointer.startNewSubPath (pointOnCircle (knobRadius * 0.2f, angle));
    pointer.lineTo (pointOnCircle (knobRadius * 0.82f, angle));
    strokeWithGlow (g, pointer, slider.isEnabled() ? Palette::pointer : Palette::textDim,
                    juce::jmax (1.5f, radius * 0.1f), juce::jmax (1.0f, radius * 0.1f));

    // Punto en el extremo del arco: marca el valor exacto
    const auto tipDot = juce::Rectangle<float> (track * 1.3f, track * 1.3f).withCentre (pointOnCircle (arcRadius, angle));
    g.setColour (Palette::pointer.withAlpha (slider.isEnabled() ? 0.95f : 0.3f));
    g.fillEllipse (tipDot);
}

void BeatShufflerLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    g.fillAll (Palette::panel);
    g.setColour (Palette::panelEdge);
    g.drawRect (0, 0, width, height);
}

} // namespace bs
