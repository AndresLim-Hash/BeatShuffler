#pragma once

#include "PluginProcessor.h"
#include "ui/MainView.h"
#include "ui/StandaloneBar.h"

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
    void parentHierarchyChanged() override;

    BeatShufflerMainView& getMainView() noexcept   { return view; }

private:
    void setScale (float);
    int fullHeight() const noexcept   { return BeatShufflerMainView::baseHeight + (bar != nullptr ? bs::StandaloneBar::height : 0); }

    BeatShufflerMainView view;
    std::unique_ptr<bs::StandaloneBar> bar;     // solo en el programa suelto
    float scale = 1.0f;
    bool constructed = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BeatShufflerEditor)
};
