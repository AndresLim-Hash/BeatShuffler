#include "ui/QuickGuide.h"
#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

QuickGuide::QuickGuide()
{
    next.onClick = [this] { goTo (current + 1); };
    skip.onClick = [this] { finish(); };
    next.setToggleState (true, juce::dontSendNotification);   // boton principal resaltado
    addAndMakeVisible (next);
    addAndMakeVisible (skip);
}

void QuickGuide::setSteps (std::vector<Step> s)
{
    steps = std::move (s);
}

void QuickGuide::start()
{
    if (steps.empty())
        return;

    setVisible (true);
    toFront (true);
    fade = 0.0f;
    goTo (0);
    startTimerHz (60);
}

void QuickGuide::goTo (int index)
{
    if (index >= (int) steps.size())
    {
        finish();
        return;
    }

    current = index;
    next.setButtonText (current == (int) steps.size() - 1 ? "EMPEZAR" : "SIGUIENTE");
    resized();
    repaint();
}

void QuickGuide::finish()
{
    stopTimer();
    setVisible (false);
    if (onFinished)
        onFinished();
}

void QuickGuide::timerCallback()
{
    fade = juce::jmin (1.0f, fade + 0.08f);
    repaint();
    if (fade >= 1.0f)
        stopTimer();
}

juce::Rectangle<float> QuickGuide::bubbleBounds() const
{
    if (steps.empty())
        return {};

    const auto target = steps[(size_t) current].target.toFloat();
    const float w = 380.0f, h = 150.0f;
    float x = juce::jlimit (16.0f, (float) getWidth() - w - 16.0f, target.getCentreX() - w * 0.5f);

    // Debajo de la zona si cabe; si no, encima.
    const bool below = target.getBottom() + h + 24.0f < (float) getHeight();
    const float y = below ? target.getBottom() + 18.0f : target.getY() - h - 18.0f;
    return { x, y, w, h };
}

void QuickGuide::resized()
{
    const auto b = bubbleBounds().toNearestInt();
    next.setBounds (b.getRight() - 124, b.getBottom() - 44, 108, 30);
    skip.setBounds (b.getRight() - 214, b.getBottom() - 44, 84, 30);
}

void QuickGuide::paint (juce::Graphics& g)
{
    if (steps.empty())
        return;

    const auto& step = steps[(size_t) current];
    const auto target = step.target.toFloat();

    // Velo oscuro con un hueco sobre la zona senalada.
    juce::Path veil;
    veil.addRectangle (getLocalBounds().toFloat());
    veil.addRoundedRectangle (target, 10.0f);
    veil.setUsingNonZeroWinding (false);
    g.setColour (juce::Colours::black.withAlpha (0.62f * fade));
    g.fillPath (veil);

    juce::Path ring;
    ring.addRoundedRectangle (target, 10.0f);
    strokeWithGlow (g, ring, Palette::accent.withAlpha (fade), 2.0f, 10.0f);

    // Burbuja con el texto
    const auto bubble = bubbleBounds();
    for (int i = 4; i > 0; --i)
    {
        g.setColour (Palette::accent.withAlpha (0.05f * fade));
        g.fillRoundedRectangle (bubble.expanded ((float) i * 2.0f), 14.0f);
    }
    g.setColour (Palette::bgTop.withAlpha (fade));
    g.fillRoundedRectangle (bubble, 12.0f);
    g.setColour (Palette::accent.withAlpha (0.7f * fade));
    g.drawRoundedRectangle (bubble.reduced (0.5f), 12.0f, 1.2f);

    auto content = bubble.reduced (18.0f, 14.0f);
    g.setColour (Palette::text.withAlpha (fade));
    g.setFont (juce::FontOptions (16.0f, juce::Font::bold));
    g.drawText (step.title, content.removeFromTop (22.0f), juce::Justification::centredLeft, false);

    g.setColour (Palette::textDim.brighter (0.3f).withAlpha (fade));
    g.setFont (juce::FontOptions (12.5f));
    g.drawFittedText (step.text, content.removeFromTop (60.0f).toNearestInt(), juce::Justification::topLeft, 4);

    g.setColour (Palette::textDim.withAlpha (fade));
    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    g.drawText (juce::String (current + 1) + " / " + juce::String ((int) steps.size()),
                juce::Rectangle<float> (bubble.getX() + 18.0f, bubble.getBottom() - 42.0f, 60.0f, 28.0f),
                juce::Justification::centredLeft, false);
}

void QuickGuide::mouseUp (const juce::MouseEvent& e)
{
    // Clic fuera de la burbuja: siguiente paso.
    if (! bubbleBounds().contains (e.position))
        goTo (current + 1);
}

} // namespace bs
