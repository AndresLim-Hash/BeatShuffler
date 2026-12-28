#pragma once

#include "dsp/StandaloneTransport.h"
#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

/** Barra de arriba del programa suelto: tocar, parar, el tempo y por que compas va. En un DAW no sale. */
class StandaloneBar : public juce::Component,
                      private juce::Timer
{
public:
    static constexpr int height = 40;

    explicit StandaloneBar (StandaloneTransport& t) : transport (t)
    {
        setLookAndFeel (&look);
        setOpaque (true);

        playButton.setTooltip (u8 ("Toca desde el principio o para (barra espaciadora). Para grabar, el transporte también tiene que estar en marcha."));
        playButton.setWantsKeyboardFocus (false);
        playButton.onClick = [this] { toggle(); };
        addAndMakeVisible (playButton);

        tempo.setSliderStyle (juce::Slider::IncDecButtons);
        tempo.setIncDecButtonsMode (juce::Slider::incDecButtonsDraggable_Vertical);
        tempo.setRange (StandaloneTransport::minBpm, StandaloneTransport::maxBpm, 0.01);
        tempo.setNumDecimalPlacesToDisplay (2);
        tempo.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 70, 26);
        tempo.setTextValueSuffix (" BPM");
        tempo.setTooltip (u8 ("El tempo. Ponlo antes de grabar o de soltar un clip."));
        tempo.setValue (transport.getBpm(), juce::dontSendNotification);
        tempo.onValueChange = [this] { transport.setBpm (tempo.getValue()); };
        addAndMakeVisible (tempo);

        refresh();
        startTimerHz (15);
    }

    ~StandaloneBar() override   { setLookAndFeel (nullptr); }

    void toggle()
    {
        if (transport.isPlaying()) transport.stop();
        else transport.play();
        refresh();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (Palette::panel);
        g.setColour (Palette::panelEdge);
        g.fillRect (getLocalBounds().removeFromBottom (1));

        const double ppq = transport.getPpq();
        const int bar = (int) (ppq / 4.0), beat = (int) ppq - bar * 4;
        g.setColour (transport.isPlaying() ? Palette::good : Palette::dim);
        g.setFont (uiFont (15.0f, true));
        g.drawText (juce::String (bar + 1) + " . " + juce::String (beat + 1), 330, 0, 90, getHeight(), juce::Justification::centredLeft);
    }

    void resized() override
    {
        playButton.setBounds (12, 6, 100, getHeight() - 12);
        tempo.setBounds (126, 6, 190, getHeight() - 12);
    }

private:
    void timerCallback() override   { refresh(); }

    void refresh()
    {
        const bool on = transport.isPlaying();
        playButton.setButtonText (on ? "Parar" : "Tocar");
        playButton.setToggleState (on, juce::dontSendNotification);
        if (! tempo.isMouseButtonDown (true) && std::abs (tempo.getValue() - transport.getBpm()) > 0.001)
            tempo.setValue (transport.getBpm(), juce::dontSendNotification);
        if (paletteSeen != Palette::generation())
        {
            paletteSeen = Palette::generation();
            look.refreshColours();
            sendLookAndFeelChange();
        }
        repaint();
    }

    StandaloneTransport& transport;
    BeatShufflerLookAndFeel look;
    juce::TextButton playButton;
    juce::Slider tempo;
    int paletteSeen = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StandaloneBar)
};

} // namespace bs
