#include "ui/Logo.h"
#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

void drawLogo (juce::Graphics& g, juce::Rectangle<float> area)
{
    const auto accent = Palette::accent, accent2 = Palette::accent2;

    // --- Emblema: una onda cortada en cuatro trozos y descolocada -------------
    const float size = juce::jmin (area.getHeight() - 4.0f, 44.0f);
    const auto badge = juce::Rectangle<float> (size, size).withCentre ({ area.getX() + size * 0.5f + 2.0f, area.getCentreY() });

    for (int i = 4; i > 0; --i)
    {
        g.setColour (accent.withAlpha (0.06f));
        g.fillRoundedRectangle (badge.expanded ((float) i * 1.5f), size * 0.26f + (float) i);
    }

    g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.22f), badge.getX(), badge.getY(),
                                             accent2.withAlpha (0.22f), badge.getRight(), badge.getBottom(), false));
    g.fillRoundedRectangle (badge, size * 0.26f);
    g.setGradientFill (juce::ColourGradient (accent, badge.getX(), badge.getY(), accent2, badge.getRight(), badge.getBottom(), false));
    g.drawRoundedRectangle (badge.reduced (0.75f), size * 0.26f, 1.5f);

    // Cuatro rebanadas de forma de onda, cada una desplazada (el "shuffle").
    const auto inner = badge.reduced (size * 0.2f);
    const float sliceW = inner.getWidth() / 4.0f;
    const float offsets[] = { -0.12f, 0.18f, -0.22f, 0.08f };
    const float heights[] = { 0.95f, 0.55f, 0.8f, 0.4f };

    for (int s = 0; s < 4; ++s)
    {
        const float x0 = inner.getX() + sliceW * (float) s + 1.0f;
        const float cy = inner.getCentreY() + offsets[s] * inner.getHeight() * 0.5f;
        juce::Path wave;

        for (int i = 0; i <= 8; ++i)
        {
            const float t = (float) i / 8.0f;
            const float x = x0 + t * (sliceW - 2.0f);
            const float env = heights[s] * (1.0f - 0.6f * t);
            const float y = cy - std::sin (t * juce::MathConstants<float>::twoPi * 1.5f + (float) s) * env * inner.getHeight() * 0.42f;
            if (i == 0) wave.startNewSubPath (x, y);
            else        wave.lineTo (x, y);
        }

        const auto colour = accent.interpolatedWith (accent2, (float) s / 3.0f);
        strokeWithGlow (g, wave, colour, 1.6f, 3.0f);
    }

    // --- Nombre ----------------------------------------------------------------
    auto text = area.withTrimmedLeft (size + 14.0f);
    const auto nameArea = text.removeFromTop (text.getHeight() * 0.66f);
    const juce::Font bold (juce::FontOptions (27.0f, juce::Font::bold).withKerningFactor (-0.01f));
    const juce::Font light (juce::FontOptions (27.0f).withKerningFactor (0.01f));
    const float beatWidth = juce::GlyphArrangement::getStringWidth (bold, "Beat");

    g.setFont (bold);
    g.setColour (Palette::text);
    g.drawText ("Beat", nameArea, juce::Justification::bottomLeft, false);

    const auto shufflerArea = nameArea.withTrimmedLeft (beatWidth + 1.0f);
    for (int i = 3; i > 0; --i)
    {
        g.setColour (accent.withAlpha (0.06f));
        g.setFont (light);
        g.drawText ("Shuffler", shufflerArea.expanded ((float) i), juce::Justification::bottomLeft, false);
    }

    g.setGradientFill (juce::ColourGradient (accent, shufflerArea.getX(), 0.0f, accent2, shufflerArea.getX() + 110.0f, 0.0f, false));
    g.setFont (light);
    g.drawText ("Shuffler", shufflerArea, juce::Justification::bottomLeft, false);

    g.setColour (Palette::textDim);
    g.setFont (juce::FontOptions (9.5f, juce::Font::bold).withKerningFactor (0.18f));
    g.drawText ("DRUM SLICER  /  PATTERN GENERATOR", text.withTrimmedLeft (1.0f), juce::Justification::topLeft, false);
}

} // namespace bs
