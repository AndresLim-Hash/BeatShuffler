#include "ui/CandidatesBar.h"
#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

CandidatesBar::CandidatesBar()
{
    for (int i = 0; i < (int) letters.size(); ++i)
    {
        auto& b = letters[(size_t) i];
        b.setButtonText (juce::String::charToString ((juce::juce_wchar) ('A' + i)));
        b.setTooltip ("Escuchar la propuesta " + b.getButtonText());
        b.onClick = [this, i] { if (onAudition) onAudition (i); };
        addAndMakeVisible (b);
    }

    accept.setTooltip ("Quedarse con la propuesta que suena");
    accept.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff4dffb8));
    accept.setToggleState (true, juce::dontSendNotification);
    accept.onClick = [this] { if (onAccept) onAccept(); };
    cancel.setTooltip ("Descartar las propuestas y volver al patron anterior");
    cancel.onClick = [this] { if (onCancel) onCancel(); };
    addAndMakeVisible (accept);
    addAndMakeVisible (cancel);
}

void CandidatesBar::setState (int numCandidates, int active)
{
    for (int i = 0; i < (int) letters.size(); ++i)
    {
        letters[(size_t) i].setVisible (i < numCandidates);
        letters[(size_t) i].setToggleState (i == active, juce::dontSendNotification);
    }
}

void CandidatesBar::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (1.0f);

    for (int i = 3; i > 0; --i)
    {
        g.setColour (Palette::accent2.withAlpha (0.06f));
        g.fillRoundedRectangle (r.expanded ((float) i), 9.0f + (float) i);
    }

    g.setColour (Palette::bgTop.withAlpha (0.96f));
    g.fillRoundedRectangle (r, 9.0f);
    g.setColour (Palette::accent2.withAlpha (0.8f));
    g.drawRoundedRectangle (r, 9.0f, 1.2f);

    g.setColour (Palette::textDim);
    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    g.drawText ("PROPUESTAS", getLocalBounds().withWidth (96).withTrimmedLeft (12), juce::Justification::centredLeft, false);
}

void CandidatesBar::resized()
{
    auto r = getLocalBounds().reduced (6, 5).withTrimmedLeft (90);

    for (auto& b : letters)
        b.setBounds (r.removeFromLeft (38).reduced (2, 0));

    r.removeFromLeft (8);
    accept.setBounds (r.removeFromLeft (46).reduced (2, 0));
    cancel.setBounds (r.removeFromLeft (38).reduced (2, 0));
}

} // namespace bs
