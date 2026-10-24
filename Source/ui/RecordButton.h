#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace bs
{

/** Boton de grabar: reposo, armado (anillo que late) y grabando (progreso). */
class RecordButton : public juce::Component,
                     public juce::SettableTooltipClient
{
public:
    enum class Mode { Idle, Armed, Recording };

    RecordButton();

    void setMode (Mode newMode, float progress01);

    std::function<void()> onClick;

    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override  { repaint(); }
    void mouseExit (const juce::MouseEvent&) override   { repaint(); }

private:
    Mode mode = Mode::Idle;
    float progress = 0.0f;
    float pulse = 0.0f;
};

} // namespace bs
