#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace bs
{

/** Guia rapida: oscurece la ventana, ilumina una zona y explica el paso. */
class QuickGuide : public juce::Component,
                   private juce::Timer
{
public:
    struct Step
    {
        juce::String title, text;
        juce::Rectangle<int> target;   // zona que se senala (coordenadas del padre)
    };

    QuickGuide();

    void setSteps (std::vector<Step>);
    void start();

    std::function<void()> onFinished;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    void goTo (int index);
    void finish();
    juce::Rectangle<float> bubbleBounds() const;

    std::vector<Step> steps;
    int current = 0;
    float fade = 0.0f;              // aparicion suave
    juce::TextButton next { "SIGUIENTE" }, skip { "SALTAR" };
};

} // namespace bs
