#pragma once

#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

/** En que esta el plugin: una palabra en su color y, al lado, que significa. */
class StatusDisplay : public juce::Component,
                      public juce::SettableTooltipClient
{
public:
    void set (const juce::String& newCode, const juce::String& newMeaning, juce::Colour newColour)
    {
        if (newCode != code || newMeaning != meaning || newColour != colour)
        {
            code = newCode;
            meaning = newMeaning;
            colour = newColour;
            repaint();
        }
    }

    const juce::String& getCode() const noexcept       { return code; }
    const juce::String& getMeaning() const noexcept    { return meaning; }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (Palette::well);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (Palette::panelEdge);
        g.drawRoundedRectangle (r, 6.0f, 1.0f);

        g.setColour (colour);
        g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ 17.0f, r.getCentreY() }));

        const auto font = capsFont (13.0f);
        const float w = juce::GlyphArrangement::getStringWidth (font, code) + 4.0f;
        g.setFont (font);
        g.drawText (code, juce::Rectangle<float> (30.0f, 0.0f, w, r.getHeight()), juce::Justification::centredLeft, false);

        g.setColour (Palette::dim);
        g.setFont (uiFont (13.0f));
        g.drawFittedText (meaning, juce::Rectangle<float> (30.0f + w + 10.0f, 0.0f, r.getWidth() - w - 48.0f, r.getHeight()).toNearestInt(),
                          juce::Justification::centredLeft, 1, 0.72f);
    }

private:
    juce::String code, meaning;
    juce::Colour colour;
};

} // namespace bs
