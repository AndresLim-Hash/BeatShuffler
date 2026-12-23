#include "PluginEditor.h"
#include "ui/UserSettings.h"

BeatShufflerEditor::BeatShufflerEditor (BeatShufflerProcessor& p)
    : AudioProcessorEditor (&p), view (p)
{
    setWantsKeyboardFocus (true);
    setOpaque (true);   // la vista lo cubre todo
    addAndMakeVisible (view);

    view.onScaleRequest = [this] (float s) { setScale (s); };
    view.getScale = [this] { return scale; };

    // Leer el tamano guardado antes de nada: poner los limites dispara resized()
    // con el tamano minimo y no debe pisar la preferencia del usuario.
    const float savedScale = bs::UserSettings::get().getScale();

    constexpr double w = BeatShufflerMainView::baseWidth, h = BeatShufflerMainView::baseHeight;
    setResizable (true, true);
    setResizeLimits ((int) (w * 0.6), (int) (h * 0.6), (int) (w * 2.0), (int) (h * 2.0));
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio (w / h);

    setScale (savedScale);
    constructed = true;
}

void BeatShufflerEditor::setScale (float s)
{
    s = juce::jlimit (0.6f, 2.0f, s);
    setSize (juce::roundToInt (BeatShufflerMainView::baseWidth * s), juce::roundToInt (BeatShufflerMainView::baseHeight * s));
}

void BeatShufflerEditor::resized()
{
    scale = (float) getWidth() / (float) BeatShufflerMainView::baseWidth;
    view.setBounds (0, 0, BeatShufflerMainView::baseWidth, BeatShufflerMainView::baseHeight);
    view.setTransform (juce::AffineTransform::scale (scale));

    if (std::abs (bs::uiScale() - scale) > 0.001f || ! constructed)
    {
        bs::uiScale() = scale;
        view.scaleChanged();
    }

    if (constructed)
        bs::UserSettings::get().setScale (scale);
}

bool BeatShufflerEditor::keyPressed (const juce::KeyPress& key)
{
    return view.keyPressed (key);
}
