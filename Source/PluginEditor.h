#pragma once

#include "PluginProcessor.h"
#include "ui/MainView.h"

/**
    Ventana del plugin. Contiene la vista principal a tamano fijo y la escala
    entera: al estirar la ventana (o elegir 75-150 % en ajustes) todo crece en
    proporcion, sin descolocarse.
*/
class BeatShufflerEditor : public juce::AudioProcessorEditor
{
public:
    explicit BeatShufflerEditor (BeatShufflerProcessor&);

    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    BeatShufflerMainView& getMainView() noexcept   { return view; }

private:
    void setScale (float);

    BeatShufflerMainView view;
    float scale = 1.0f;
    bool constructed = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BeatShufflerEditor)
};
