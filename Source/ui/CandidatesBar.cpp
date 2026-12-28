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
        b.setTooltip (u8 ("Escucha la propuesta ") + b.getButtonText() + u8 (" sin quedarte con ella todavía."));
        b.onClick = [this, i] { if (onAudition) onAudition (i); };
        addAndMakeVisible (b);
    }

    accept.setTooltip (u8 ("Te quedas con la propuesta que suena. Se puede deshacer."));
    accept.setToggleState (true, juce::dontSendNotification);
    accept.onClick = [this] { if (onAccept) onAccept(); };
    cancel.setTooltip (u8 ("Descarta las cuatro y vuelve al patrón que tenías."));
    cancel.onClick = [this] { if (onCancel) onCancel(); };
    live.setTooltip (u8 ("Crea en Ableton Live un clip MIDI con cada propuesta, para compararlas allí. Van a la pista MIDI seleccionada, o a una nueva, en la vista Session."));
    live.setComponentID ("propuestas-a-live");
    live.onClick = [this] { if (onSendToLive) onSendToLive(); };
    addChildComponent (live);
    addAndMakeVisible (accept);
    addAndMakeVisible (cancel);
    recolour();
}

void CandidatesBar::setState (int numCandidates, int active)
{
    for (int i = 0; i < (int) letters.size(); ++i)
    {
        letters[(size_t) i].setVisible (i < numCandidates);
        letters[(size_t) i].setToggleState (i == active, juce::dontSendNotification);
    }
}

void CandidatesBar::setLive (bool connected, bool canSend)
{
    live.setEnabled (canSend);
    if (live.isVisible() == connected)
        return;

    live.setVisible (connected);
    setBounds (getBounds().withLeft (getRight() - width - (connected ? liveWidth : 0)));
    resized();      // la barra puede tener ya ese ancho
}

void CandidatesBar::recolour()
{
    for (auto& b : letters)
    {
        b.setColour (juce::TextButton::buttonOnColourId, Palette::violet.withAlpha (0.22f));
        b.setColour (juce::TextButton::textColourOnId, Palette::violet);
    }
    accept.setColour (juce::TextButton::buttonOnColourId, Palette::good.withAlpha (0.22f));
    accept.setColour (juce::TextButton::textColourOnId, Palette::good);
}

void CandidatesBar::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (Palette::panelTop);
    g.fillRoundedRectangle (r, 7.0f);
    g.setColour (Palette::violet.withAlpha (0.8f));
    g.drawRoundedRectangle (r, 7.0f, 1.2f);

    g.setColour (Palette::text);
    g.setFont (capsFont (11.5f));
    g.drawFittedText ("PROPUESTAS", getLocalBounds().withWidth (92).withTrimmedLeft (11), juce::Justification::centredLeft, 1, 0.7f);
}

void CandidatesBar::resized()
{
    auto r = getLocalBounds().reduced (6, 5).withTrimmedLeft (90);

    for (auto& b : letters)
        b.setBounds (r.removeFromLeft (38).reduced (2, 0));

    r.removeFromLeft (8);
    if (live.isVisible())
        live.setBounds (r.removeFromLeft (liveWidth).reduced (2, 0));
    accept.setBounds (r.removeFromLeft (46).reduced (2, 0));
    cancel.setBounds (r.removeFromLeft (38).reduced (2, 0));
}

} // namespace bs
