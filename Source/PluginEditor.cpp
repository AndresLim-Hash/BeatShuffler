#include "PluginEditor.h"
#include "ui/StandaloneText.h"
#include "ui/UserSettings.h"

BeatShufflerEditor::BeatShufflerEditor (BeatShufflerProcessor& p)
    : AudioProcessorEditor (&p), view (p)
{
    setWantsKeyboardFocus (true);
    setOpaque (true);   // la vista lo cubre todo
    addAndMakeVisible (view);

    if (auto* transport = p.getStandaloneTransport())
    {
        bs::useSpanishStandaloneText();
        bar = std::make_unique<bs::StandaloneBar> (*transport);
        addAndMakeVisible (*bar);
    }

    view.onScaleRequest = [this] (float s) { setScale (s); };
    view.getScale = [this] { return scale; };

    // Leer el tamano guardado antes de nada: poner los limites dispara resized()
    // con el tamano minimo y no debe pisar la preferencia del usuario.
    const float savedScale = bs::UserSettings::get().getScale();

    const double w = BeatShufflerMainView::baseWidth, h = fullHeight();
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
    setSize (juce::roundToInt (BeatShufflerMainView::baseWidth * s), juce::roundToInt ((float) fullHeight() * s));
}

void BeatShufflerEditor::resized()
{
    scale = (float) getWidth() / (float) BeatShufflerMainView::baseWidth;
    view.setBounds (0, 0, BeatShufflerMainView::baseWidth, BeatShufflerMainView::baseHeight);
    const float top = bar != nullptr ? (float) bs::StandaloneBar::height : 0.0f;
    view.setTransform (juce::AffineTransform::translation (0.0f, top).scaled (scale));
    if (bar != nullptr)
    {
        bar->setBounds (0, 0, BeatShufflerMainView::baseWidth, bs::StandaloneBar::height);
        bar->setTransform (juce::AffineTransform::scale (scale));
    }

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
    if (bar != nullptr && key == juce::KeyPress::spaceKey)
    {
        bar->toggle();
        return true;
    }
    return view.keyPressed (key);
}

void BeatShufflerEditor::parentHierarchyChanged()
{
    AudioProcessorEditor::parentHierarchyChanged();

    if (bar != nullptr)
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<juce::Component> (this)]
        {
            if (safe != nullptr && safe->getTopLevelComponent() != safe.getComponent())
                bs::translateStandaloneWindow (*safe->getTopLevelComponent());
        });
}
