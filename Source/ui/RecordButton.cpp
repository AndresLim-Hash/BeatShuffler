#include "ui/RecordButton.h"
#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

RecordButton::RecordButton()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void RecordButton::setMode (Mode newMode, float progress01)
{
    if (newMode == Mode::Armed)
        pulse = std::fmod (pulse + 0.05f, 1.0f);

    if (newMode != mode || std::abs (progress01 - progress) > 0.001f || newMode == Mode::Armed)
    {
        mode = newMode;
        progress = progress01;
        repaint();
    }
}

void RecordButton::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (4.0f);
    const float size = juce::jmin (bounds.getWidth(), bounds.getHeight());
    const auto circle = juce::Rectangle<float> (size, size).withCentre (bounds.getCentre());
    const auto centre = circle.getCentre();
    const float r = size * 0.5f;
    const auto red = Palette::danger;
    const bool hover = isMouseOver();

    g.setColour (Palette::lift (Palette::well, hover ? 0.15f : 0.0f));
    g.fillEllipse (circle);
    g.setColour (hover ? Palette::dim : Palette::panelEdge);
    g.drawEllipse (circle.reduced (0.5f), 1.0f);

    if (mode == Mode::Armed)
    {
        const float a = 0.5f + 0.5f * std::sin (pulse * juce::MathConstants<float>::twoPi);
        juce::Path ring;
        ring.addEllipse (circle.reduced (2.0f));
        strokeWithGlow (g, ring, red.withAlpha (0.35f + 0.65f * a), 2.5f, 4.0f * a);
    }
    else if (mode == Mode::Recording)
    {
        juce::Path arc;
        arc.addCentredArc (centre.x, centre.y, r - 2.5f, r - 2.5f, 0.0f, 0.0f,
                           juce::MathConstants<float>::twoPi * juce::jlimit (0.001f, 1.0f, progress), true);
        strokeWithGlow (g, arc, red, 3.0f, 4.0f);
    }

    // Centro: circulo (grabar) o cuadrado (parar)
    const float inner = r * 0.42f;
    g.setColour (red.withMultipliedBrightness (hover && ! Palette::isDayMode() ? 1.0f : 0.95f));

    if (mode == Mode::Idle)
        g.fillEllipse (juce::Rectangle<float> (inner * 2.0f, inner * 2.0f).withCentre (centre));
    else
        g.fillRoundedRectangle (juce::Rectangle<float> (inner * 1.6f, inner * 1.6f).withCentre (centre), 3.0f);
}

void RecordButton::mouseUp (const juce::MouseEvent& e)
{
    if (getLocalBounds().contains (e.getPosition()) && onClick)
        onClick();
}

} // namespace bs
