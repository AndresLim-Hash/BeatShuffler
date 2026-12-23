#include "ui/BeatShufflerLookAndFeel.h"
#include <array>

namespace bs
{

//==============================================================================
namespace Palette
{
    namespace
    {
        bool dayFlag = false;
        int changes = 0;

        std::array<juce::Colour*, 20> inUse()
        {
            return { &bg, &panelTop, &panel, &panelEdge, &well, &text, &dim, &accent, &accent2, &good, &violet, &teal, &pink, &silver,
                     &warning, &danger, &knobTop, &knobTopHot, &knobBottom, &knobEdge };
        }

        std::array<juce::Colour, 20> listOf (const Colours& p)
        {
            return { p.bg, p.panelTop, p.panel, p.panelEdge, p.well, p.text, p.dim, p.accent, p.accent2, p.good, p.violet, p.teal,
                     p.pink, p.silver, p.warning, p.danger, p.knobTop, p.knobTopHot, p.knobBottom, p.knobEdge };
        }
    }

    const Colours& night()
    {
        using C = juce::Colour;
        static const Colours p { C (0xff0c0e12), C (0xff1c2029), C (0xff151820), C (0xff2b313d), C (0xff08090c), C (0xffe6eaf1), C (0xff8b94a6),
                                 C (0xff3fc8ff), C (0xffff9a3c), C (0xff7be08a), C (0xffb79bff), C (0xff4fd8c4), C (0xffff86b4), C (0xffc3cddd),
                                 C (0xffffd257), C (0xffff4d4d), C (0xff303744), C (0xff3a4252), C (0xff171a21), C (0x8c000000) };
        return p;
    }

    const Colours& day()
    {
        using C = juce::Colour;
        static const Colours p { C (0xffe6e9ef), C (0xfffbfcfd), C (0xfff2f4f7), C (0xffc3cad5), C (0xffdbe0e8), C (0xff161a22), C (0xff586274),
                                 C (0xff0a8ed4), C (0xffe06c12), C (0xff2c9a45), C (0xff7552d6), C (0xff0e9a87), C (0xffd63f7c), C (0xff687287),
                                 C (0xffbf8a00), C (0xffd62828), C (0xfffdfdfe), C (0xffffffff), C (0xffcfd5de), C (0x59000000) };
        return p;
    }

    bool isDayMode() noexcept     { return dayFlag; }
    int generation() noexcept     { return changes; }

    void setDayMode (bool isDay)
    {
        dayFlag = isDay;
        const auto from = listOf (isDay ? day() : night());
        const auto to = inUse();
        for (size_t i = 0; i < to.size(); ++i)
            *to[i] = from[i];
        ++changes;
    }

    juce::Colour live (juce::Colour c) noexcept
    {
        const auto rgb = c.getARGB() & 0x00ffffffu;
        const auto now = listOf (dayFlag ? day() : night());

        for (const auto* p : { &night(), &day() })
        {
            const auto list = listOf (*p);
            for (size_t i = 0; i < 16; ++i)          // la tapa del pomo no se guarda en ningun control
                if ((list[i].getARGB() & 0x00ffffffu) == rgb)
                    return now[i].withAlpha (c.getFloatAlpha());
        }
        return c;
    }

    juce::Colour lift (juce::Colour c, float amount) noexcept
    {
        return dayFlag ? c.darker (amount * 0.5f) : c.brighter (amount);
    }
}

//==============================================================================
float& uiScale() noexcept
{
    static float scale = 1.0f;
    return scale;
}

namespace
{
    constexpr float minTextPx = 9.5f;

    float onScreen (float size) noexcept
    {
        return juce::jmax (size, minTextPx / juce::jmax (0.1f, uiScale()));
    }

    /** Luminancia relativa (WCAG), para medir si algo se lee sobre su fondo. */
    float luminance (juce::Colour c) noexcept
    {
        const auto channel = [] (float v) { return v <= 0.03928f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); };
        return 0.2126f * channel (c.getFloatRed()) + 0.7152f * channel (c.getFloatGreen()) + 0.0722f * channel (c.getFloatBlue());
    }

    float contrast (juce::Colour a, juce::Colour b) noexcept
    {
        const float la = luminance (a), lb = luminance (b);
        return (juce::jmax (la, lb) + 0.05f) / (juce::jmin (la, lb) + 0.05f);
    }

    juce::Path arrowDown (float x, float y)
    {
        juce::Path p;
        p.startNewSubPath (x - 3.5f, y - 1.5f);
        p.lineTo (x, y + 2.0f);
        p.lineTo (x + 3.5f, y - 1.5f);
        return p;
    }

    juce::TextLayout tooltipLayout (const juce::String& text)
    {
        juce::AttributedString s;
        s.append (text, uiFont (13.5f), Palette::text);
        juce::TextLayout layout;
        layout.createLayoutWithBalancedLineLengths (s, 320.0f);
        return layout;
    }
}

juce::String& fontFamily()
{
   #if JUCE_WINDOWS
    static juce::String family ("Segoe UI");
   #else
    static juce::String family (juce::Font::getDefaultSansSerifFontName());
   #endif
    return family;
}

juce::Font uiFont (float size, bool bold)
{
    return labelFont (onScreen (size), bold);
}

juce::Font labelFont (float size, bool bold)
{
    return juce::FontOptions (fontFamily(), size, bold ? juce::Font::bold : juce::Font::plain);
}

juce::Font capsFont (float size)
{
    return uiFont (size, true).withExtraKerningFactor (0.08f);
}

juce::Colour textOn (juce::Colour background) noexcept
{
    const juce::Colour dark (0xff0b0d12);
    return contrast (dark, background) >= contrast (juce::Colours::white, background) ? dark : juce::Colours::white;
}

juce::Colour classColour (DrumClass c)
{
    static std::array<juce::Colour, numDrumClasses> table;
    static int made = -1;

    if (made != Palette::generation())
    {
        made = Palette::generation();
        for (int i = 0; i < numDrumClasses; ++i)
        {
            // Los colores de cada instrumento son suyos; se bajan un poco para que convivan con los de la familia
            auto colour = getColour ((DrumClass) i).withMultipliedSaturation (0.85f);

            // De dia, cada uno se oscurece hasta leerse sobre el hueco claro (3:1, lo que pide un dibujo)
            if (Palette::isDayMode())
            {
                colour = getColour ((DrumClass) i).withMultipliedSaturation (1.1f);
                for (int n = 0; n < 40 && contrast (colour, Palette::well) < 3.0f; ++n)
                    colour = colour.withMultipliedBrightness (0.96f);
            }
            table[(size_t) i] = colour;
        }
    }
    return table[(size_t) juce::jlimit (0, numDrumClasses - 1, (int) c)];
}

//==============================================================================
void strokeWithGlow (juce::Graphics& g, const juce::Path& path, juce::Colour colour, float thickness, float glow)
{
    using Stroke = juce::PathStrokeType;
    g.setColour (colour.withMultipliedAlpha (0.16f));
    g.strokePath (path, Stroke (thickness + glow, Stroke::curved, Stroke::rounded));
    g.setColour (colour);
    g.strokePath (path, Stroke (thickness, Stroke::curved, Stroke::rounded));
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

float panelTitleWidth (const juce::String& title)
{
    return juce::GlyphArrangement::getStringWidth (capsFont (11.5f), title);
}

void drawPanel (juce::Graphics& g, juce::Rectangle<float> area, const juce::String& title, juce::Colour colour, float titleY)
{
    const auto r = area.reduced (0.5f);
    g.setGradientFill (juce::ColourGradient (Palette::panelTop, 0.0f, r.getY(), Palette::panel, 0.0f, r.getY() + 120.0f, false));
    g.fillRoundedRectangle (r, 7.0f);
    g.setColour (Palette::panelEdge);
    g.drawRoundedRectangle (r, 7.0f, 1.0f);

    g.setColour (colour);
    g.fillRoundedRectangle (area.getX() + 11.0f, area.getY() + titleY + 3.0f, 3.0f, 12.0f, 1.5f);
    g.setColour (Palette::text);
    g.setFont (capsFont (11.5f));
    g.drawText (title, juce::Rectangle<float> (area.getX() + 20.0f, area.getY() + titleY, area.getWidth() - 28.0f, 18.0f),
                juce::Justification::centredLeft, false);
}

//==============================================================================
BeatShufflerLookAndFeel::BeatShufflerLookAndFeel()
{
    refreshColours();
}

void BeatShufflerLookAndFeel::refreshColours()
{
    using namespace juce;
    const auto on = [] (Colour c) { return c.withAlpha (0.16f); };

    setColour (ResizableWindow::backgroundColourId, Palette::bg);
    setColour (Label::textColourId, Palette::text);
    setColour (TextButton::buttonColourId, Palette::well);
    setColour (TextButton::buttonOnColourId, on (Palette::accent));
    setColour (TextButton::textColourOffId, Palette::dim);
    setColour (TextButton::textColourOnId, Palette::accent);
    setColour (ToggleButton::textColourId, Palette::dim);
    setColour (ToggleButton::tickColourId, Palette::accent);
    setColour (Slider::rotarySliderFillColourId, Palette::accent);
    setColour (Slider::textBoxTextColourId, Palette::text);
    setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    setColour (ComboBox::backgroundColourId, Palette::well);
    setColour (ComboBox::textColourId, Palette::text);
    setColour (ComboBox::outlineColourId, Palette::panelEdge);
    setColour (ComboBox::arrowColourId, Palette::dim);
    setColour (ComboBox::focusedOutlineColourId, Palette::accent);
    setColour (PopupMenu::backgroundColourId, Palette::panel);
    setColour (PopupMenu::textColourId, Palette::text);
    setColour (PopupMenu::headerTextColourId, Palette::dim);
    setColour (PopupMenu::highlightedBackgroundColourId, Palette::accent.withAlpha (0.25f));
    setColour (PopupMenu::highlightedTextColourId, Palette::isDayMode() ? Palette::text : Colours::white);
    setColour (TextEditor::backgroundColourId, Palette::well);
    setColour (TextEditor::textColourId, Palette::text);
    setColour (TextEditor::outlineColourId, Palette::panelEdge);
    setColour (TextEditor::highlightColourId, Palette::accent.withAlpha (0.4f));
    setColour (CaretComponent::caretColourId, Palette::accent);
    setColour (AlertWindow::backgroundColourId, Palette::panel);
    setColour (AlertWindow::textColourId, Palette::text);
    setColour (AlertWindow::outlineColourId, Palette::panelEdge);
    setColour (TooltipWindow::textColourId, Palette::text);
}

//==============================================================================
void BeatShufflerLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const bool on = b.getToggleState();
    const bool enabled = b.isEnabled();
    over = over && enabled;

    auto c = b.findColour (on ? juce::TextButton::buttonOnColourId : juce::TextButton::buttonColourId);
    if (on)
        c = c.withMultipliedAlpha (down ? 2.0f : over ? 1.5f : 1.0f);
    else
        c = Palette::lift (c, down && enabled ? 0.3f : over ? 0.15f : 0.0f);

    g.setColour (c.withMultipliedAlpha (enabled ? 1.0f : 0.5f));
    g.fillRoundedRectangle (r, 4.0f);

    const auto edge = on ? b.findColour (juce::TextButton::textColourOnId).withAlpha (0.7f) : over ? Palette::dim : Palette::panelEdge;
    g.setColour (edge.withMultipliedAlpha (enabled ? 1.0f : 0.5f));
    g.drawRoundedRectangle (r, 4.0f, 1.0f);
}

juce::Font BeatShufflerLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return uiFont (juce::jmin (13.0f, (float) buttonHeight * 0.6f), true);
}

void BeatShufflerLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    const auto colour = b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId);
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (colour.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.4f));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (4, 0), juce::Justification::centred, 1, 0.75f);
}

void BeatShufflerLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    auto r = b.getLocalBounds().toFloat();
    const auto box = r.removeFromLeft (16.0f).withSizeKeepingCentre (15.0f, 15.0f);
    const auto tick = b.findColour (juce::ToggleButton::tickColourId);
    const bool on = b.getToggleState();

    g.setColour (on ? tick.withAlpha (0.25f) : Palette::well);
    g.fillRoundedRectangle (box, 3.0f);
    g.setColour (on ? tick : over ? Palette::dim : Palette::panelEdge);
    g.drawRoundedRectangle (box, 3.0f, 1.2f);

    if (on)
    {
        juce::Path p;
        p.startNewSubPath (box.getX() + 3.5f, box.getCentreY() + 0.5f);
        p.lineTo (box.getX() + 6.5f, box.getBottom() - 4.0f);
        p.lineTo (box.getRight() - 3.5f, box.getY() + 4.0f);
        g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    g.setColour (b.findColour (juce::ToggleButton::textColourId));
    g.setFont (uiFont (12.5f));
    g.drawFittedText (b.getButtonText(), r.withTrimmedLeft (7.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
}

//==============================================================================
void BeatShufflerLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                                 float startAngle, float endAngle, juce::Slider& slider)
{
    using Stroke = juce::PathStrokeType;
    const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (2.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto centre = bounds.getCentre();
    const float angle = startAngle + juce::jlimit (0.0f, 1.0f, pos) * (endAngle - startAngle);
    const float track = juce::jmax (2.5f, radius * 0.11f), arcRadius = radius - track * 0.5f;
    const auto stroke = [] (float width) { return Stroke (width, Stroke::curved, Stroke::rounded); };

    juce::Path background;
    background.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, startAngle, endAngle, true);
    g.setColour (Palette::well);
    g.strokePath (background, stroke (track));

    // Un mando con ceros en medio (la salida, en dB) crece desde su cero, no desde el principio
    const bool bipolar = slider.getMinimum() < 0.0 && slider.getMaximum() > 0.0;
    const float from = bipolar ? startAngle + (float) slider.valueToProportionOfLength (0.0) * (endAngle - startAngle) : startAngle;
    const auto colour = slider.findColour (juce::Slider::rotarySliderFillColourId).withMultipliedAlpha (slider.isEnabled() ? 1.0f : 0.35f);

    if (std::abs (angle - from) > 0.01f)
    {
        juce::Path value;
        value.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
        g.setColour (colour.withMultipliedAlpha (0.16f));
        g.strokePath (value, stroke (track * 2.6f));
        g.setColour (colour);
        g.strokePath (value, stroke (track));
    }

    const float body = radius - track * 2.4f;
    const auto cap = juce::Rectangle<float> (body * 2.0f, body * 2.0f).withCentre (centre);
    g.setGradientFill (juce::ColourGradient (slider.isMouseOverOrDragging() ? Palette::knobTopHot : Palette::knobTop, centre.x, cap.getY(),
                                             Palette::knobBottom, centre.x, cap.getBottom(), false));
    g.fillEllipse (cap);
    g.setColour (Palette::knobEdge);
    g.drawEllipse (cap, 1.0f);
    g.setColour (Palette::text.withMultipliedAlpha (slider.isEnabled() ? 1.0f : 0.4f));
    g.drawLine ({ centre.getPointOnCircumference (body * 0.42f, angle), centre.getPointOnCircumference (body * 0.92f, angle) },
                juce::jmax (1.8f, radius * 0.06f));
}

//==============================================================================
void BeatShufflerLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) w, (float) h).reduced (0.5f);
    const float alpha = box.isEnabled() ? 1.0f : 0.5f;
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour ((box.isEnabled() && box.isMouseOver (true) ? Palette::dim : box.findColour (juce::ComboBox::outlineColourId)).withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (r, 4.0f, 1.0f);
    g.setColour (box.findColour (juce::ComboBox::arrowColourId).withMultipliedAlpha (box.isEnabled() ? 1.0f : 0.4f));
    g.strokePath (arrowDown ((float) w - 12.0f, (float) h * 0.5f),
                  juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void BeatShufflerLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (4, 1, box.getWidth() - 23, box.getHeight() - 2);
    label.setFont (labelFont (13.0f));
    label.setMinimumHorizontalScale (0.75f);
}

juce::Font BeatShufflerLookAndFeel::getComboBoxFont (juce::ComboBox&)    { return uiFont (13.0f); }

juce::Font BeatShufflerLookAndFeel::getLabelFont (juce::Label& label)
{
    // La letra que se le puso, pero nunca por debajo del minimo legible a esta escala
    auto f = label.getFont();
    return f.withHeight (onScreen (f.getHeight()));
}

//==============================================================================
juce::Font BeatShufflerLookAndFeel::getPopupMenuFont()           { return uiFont (14.0f); }
juce::Font BeatShufflerLookAndFeel::getAlertWindowMessageFont()  { return uiFont (14.0f); }
juce::Font BeatShufflerLookAndFeel::getAlertWindowTitleFont()    { return uiFont (16.0f, true); }

void BeatShufflerLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    g.fillAll (Palette::panel);
    g.setColour (Palette::panelEdge);
    g.drawRect (0, 0, width, height);
}

void BeatShufflerLookAndFeel::drawPopupMenuSectionHeader (juce::Graphics& g, const juce::Rectangle<int>& area, const juce::String& name)
{
    g.setFont (capsFont (11.0f));
    g.setColour (Palette::dim);
    g.drawFittedText (upper (name), area.getX() + 12, area.getY(), area.getWidth() - 16, (int) ((float) area.getHeight() * 0.85f),
                      juce::Justification::bottomLeft, 1);
}

juce::Rectangle<int> BeatShufflerLookAndFeel::getTooltipBounds (const juce::String& tip, juce::Point<int> pos, juce::Rectangle<int> parent)
{
    const auto layout = tooltipLayout (tip);
    const int w = (int) std::ceil (layout.getWidth()) + 16, h = (int) std::ceil (layout.getHeight()) + 16;
    return juce::Rectangle<int> (pos.x > parent.getCentreX() ? pos.x - (w + 12) : pos.x + 24,
                                 pos.y > parent.getCentreY() ? pos.y - (h + 6) : pos.y + 6, w, h).constrainedWithin (parent);
}

void BeatShufflerLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    const auto r = juce::Rectangle<float> ((float) width, (float) height);
    g.setColour (Palette::panelTop);
    g.fillRect (r);
    g.setColour (Palette::accent.withAlpha (0.6f));
    g.drawRect (r, 1.0f);
    tooltipLayout (text).draw (g, r.reduced (8.0f));
}

} // namespace bs
