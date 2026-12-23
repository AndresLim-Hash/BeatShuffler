#include "ui/DragChip.h"
#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

DragChip::DragChip (const juce::String& t, const juce::String& s, Icon i, juce::Colour c)
    : title (t), subtitle (s), icon (i), colour (c)
{
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
}

void DragChip::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging || e.getDistanceFromDragStart() < 6 || ! isEnabled() || ! createFiles)
        return;

    dragging = true;
    repaint();

    const auto files = createFiles();

    if (! files.isEmpty())
    {
        juce::Component::SafePointer<DragChip> safe (this);
        juce::DragAndDropContainer::performExternalDragDropOfFiles (files, false, this, [safe, files]
        {
            if (safe != nullptr)
            {
                safe->dragging = false;
                safe->repaint();
                if (safe->onDragged)
                    safe->onDragged (files);
            }
        });
    }
    else
    {
        dragging = false;
    }
}

void DragChip::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (1.0f);
    const bool hot = (isMouseOver() || dragging) && isEnabled();
    const float alpha = isEnabled() ? 1.0f : 0.35f;
    const auto tint = Palette::live (colour);

    g.setColour (tint.withAlpha ((hot ? 0.30f : 0.14f) * alpha));
    g.fillRoundedRectangle (r, 7.0f);
    g.setColour (tint.withAlpha ((hot ? 0.95f : 0.6f) * alpha));
    g.drawRoundedRectangle (r, 7.0f, 1.0f);

    // El agarre: se arrastra
    for (int row = 0; row < 4; ++row)
        g.fillEllipse (r.getX() + 6.0f, r.getCentreY() - 7.5f + 4.4f * (float) row, 2.2f, 2.2f);

    // Icono
    const auto iconArea = r.withTrimmedLeft (10.0f).withWidth (r.getHeight()).reduced (r.getHeight() * 0.25f);
    g.setColour (tint.withAlpha (alpha));

    switch (icon)
    {
        case Icon::Wave:
        {
            juce::Path p;
            const int n = 9;
            for (int i = 0; i < n; ++i)
            {
                const float x = iconArea.getX() + iconArea.getWidth() * (float) i / (float) (n - 1);
                const float h = iconArea.getHeight() * (0.25f + 0.75f * std::abs (std::sin ((float) i * 1.3f)));
                p.addRoundedRectangle (x - 1.0f, iconArea.getCentreY() - h * 0.5f, 2.0f, h, 1.0f);
            }
            g.fillPath (p);
            break;
        }

        case Icon::Midi:
        {
            // Teclas de piano rollo
            for (int i = 0; i < 4; ++i)
            {
                const float y = iconArea.getY() + iconArea.getHeight() * (float) i / 4.0f;
                const float x = iconArea.getX() + iconArea.getWidth() * (i % 2 == 0 ? 0.0f : 0.35f);
                g.fillRoundedRectangle (x, y + 1.0f, iconArea.getWidth() * 0.6f, iconArea.getHeight() / 4.0f - 2.0f, 1.5f);
            }
            break;
        }

        case Icon::Stems:
        {
            for (int i = 0; i < 3; ++i)
            {
                const float y = iconArea.getY() + iconArea.getHeight() * (0.1f + 0.3f * (float) i);
                g.fillRoundedRectangle (iconArea.getX(), y, iconArea.getWidth() * (1.0f - 0.18f * (float) i), iconArea.getHeight() * 0.2f, 1.5f);
            }
            break;
        }
    }

    // Texto
    auto text = r.withTrimmedLeft (r.getHeight() + 9.0f).withTrimmedRight (4.0f).reduced (0.0f, 3.0f);
    g.setColour (Palette::text.withAlpha (alpha));
    g.setFont (uiFont (13.0f, true));
    g.drawFittedText (title, text.removeFromTop (text.getHeight() * 0.54f).toNearestInt(), juce::Justification::bottomLeft, 1, 0.8f);
    g.setColour (Palette::dim.withAlpha (alpha));
    g.setFont (uiFont (11.0f));
    g.drawFittedText (dragging ? juce::String ("Suelta en el DAW") : subtitle, text.toNearestInt(), juce::Justification::topLeft, 1, 0.7f);
}

} // namespace bs
