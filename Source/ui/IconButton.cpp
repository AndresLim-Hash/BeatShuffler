#include "ui/IconButton.h"
#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

IconButton::IconButton (const juce::String& name, Icon i) : juce::Button (name), icon (i)
{
    setTooltip (name);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void IconButton::paintButton (juce::Graphics& g, bool isMouseOver, bool isButtonDown)
{
    auto bounds = getLocalBounds().toFloat().reduced (1.5f);
    const bool enabled = isEnabled();

    getLookAndFeel().drawButtonBackground (g, *this, Palette::well, isMouseOver && enabled, isButtonDown && enabled);

    const auto colour = ! enabled ? Palette::dim.withAlpha (0.4f)
                      : isMouseOver ? Palette::text
                                    : Palette::dim;

    const float s = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto c = bounds.getCentre();
    juce::Path p;

    switch (icon)
    {
        case Icon::Undo:
        case Icon::Redo:
        {
            // Arco con punta de flecha
            const float r = s * 0.55f;
            p.addCentredArc (c.x, c.y + r * 0.15f, r, r * 0.85f, 0.0f,
                             -juce::MathConstants<float>::halfPi * 1.2f, juce::MathConstants<float>::halfPi * 1.1f, true);

            juce::Path head;
            const float hx = c.x - r * 0.93f, hy = c.y - r * 0.55f;
            head.addTriangle (hx - s * 0.22f, hy + s * 0.02f, hx + s * 0.16f, hy - s * 0.2f, hx + s * 0.1f, hy + s * 0.22f);

            // Rehacer es el mismo icono en espejo.
            if (icon == Icon::Redo)
            {
                const auto mirror = juce::AffineTransform::scale (-1.0f, 1.0f, c.x, c.y);
                p.applyTransform (mirror);
                head.applyTransform (mirror);
            }

            g.setColour (colour);
            g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.fillPath (head);
            break;
        }

        case Icon::Gear:
        {
            // Engranaje de 8 dientes
            const float outer = s * 0.62f, inner = s * 0.46f, hole = s * 0.2f;
            juce::Path gear;
            for (int i = 0; i < 16; ++i)
            {
                const float a0 = juce::MathConstants<float>::twoPi * (float) i / 16.0f;
                const float a1 = juce::MathConstants<float>::twoPi * (float) (i + 1) / 16.0f;
                const float r = i % 2 == 0 ? outer : inner;
                const auto p0 = juce::Point<float> (c.x + r * std::sin (a0), c.y - r * std::cos (a0));
                const auto p1 = juce::Point<float> (c.x + r * std::sin (a1), c.y - r * std::cos (a1));
                if (i == 0) gear.startNewSubPath (p0); else gear.lineTo (p0);
                gear.lineTo (p1);
            }
            gear.closeSubPath();
            gear.addEllipse (c.x - hole, c.y - hole, hole * 2.0f, hole * 2.0f);
            gear.setUsingNonZeroWinding (false);
            g.setColour (colour);
            g.fillPath (gear);
            break;
        }

        case Icon::Help:
        {
            // El "?" de la cabecera, encendido en azul como en toda la familia
            g.setColour (Palette::accent.withAlpha (isMouseOver ? 0.42f : 0.30f));
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 4.0f);
            g.setColour (Palette::accent.withAlpha (isMouseOver ? 1.0f : 0.7f));
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 4.0f, 1.0f);
            g.setColour (Palette::text);
            g.setFont (uiFont (15.0f, true));
            g.drawText ("?", getLocalBounds(), juce::Justification::centred, false);
            break;
        }

        case Icon::Trash:
        {
            const float w = s * 0.9f, h = s * 1.0f;
            const auto body = juce::Rectangle<float> (w, h).withCentre ({ c.x, c.y + s * 0.12f });
            p.addRoundedRectangle (body.getX(), body.getY(), body.getWidth(), body.getHeight(), 2.0f, 2.0f, false, false, true, true);
            p.startNewSubPath (c.x - w * 0.7f, body.getY() - 1.5f);
            p.lineTo (c.x + w * 0.7f, body.getY() - 1.5f);
            p.startNewSubPath (c.x - w * 0.22f, body.getY() - 1.5f);
            p.lineTo (c.x - w * 0.22f, body.getY() - s * 0.32f);
            p.lineTo (c.x + w * 0.22f, body.getY() - s * 0.32f);
            p.lineTo (c.x + w * 0.22f, body.getY() - 1.5f);
            for (float fx : { -0.2f, 0.2f })
            {
                p.startNewSubPath (c.x + w * fx, body.getY() + h * 0.22f);
                p.lineTo (c.x + w * fx, body.getBottom() - h * 0.2f);
            }
            g.setColour (colour);
            g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
            break;
        }
    }
}

} // namespace bs
