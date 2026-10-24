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
    const auto r = getLocalBounds().toFloat().reduced (2.0f);
    const bool hot = isMouseOver() || dragging;
    const float alpha = isEnabled() ? 1.0f : 0.35f;

    if (hot && isEnabled())
        for (int i = 3; i > 0; --i)
        {
            g.setColour (colour.withAlpha (0.07f));
            g.fillRoundedRectangle (r.expanded ((float) i), 9.0f + (float) i);
        }

    g.setGradientFill (juce::ColourGradient (colour.withAlpha ((hot ? 0.32f : 0.18f) * alpha), r.getX(), r.getY(),
                                             colour.withAlpha ((hot ? 0.16f : 0.07f) * alpha), r.getX(), r.getBottom(), false));
    g.fillRoundedRectangle (r, 9.0f);
    g.setColour (colour.withAlpha ((hot ? 0.95f : 0.55f) * alpha));
    g.drawRoundedRectangle (r, 9.0f, 1.2f);

    // Icono
    const auto iconArea = r.withWidth (r.getHeight()).reduced (r.getHeight() * 0.22f);
    g.setColour (colour.withAlpha (alpha));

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
    auto text = r.withTrimmedLeft (r.getHeight() * 0.9f).reduced (2.0f, 4.0f);
    g.setColour (Palette::text.withAlpha (alpha));
    g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    g.drawText (title, text.removeFromTop (text.getHeight() * 0.55f), juce::Justification::bottomLeft, false);
    g.setColour (Palette::textDim.withAlpha (alpha));
    g.setFont (juce::FontOptions (10.0f));
    g.drawText (dragging ? juce::String ("Suelta en el DAW") : subtitle, text, juce::Justification::topLeft, false);
}

} // namespace bs
