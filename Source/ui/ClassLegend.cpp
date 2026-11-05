#include "ui/ClassLegend.h"
#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

namespace
{
    const juce::Font& chipFont()
    {
        static const juce::Font font (juce::FontOptions (12.0f, juce::Font::bold));
        return font;
    }

    juce::String chipLabel (DrumClass c, int count, bool compact)
    {
        return (compact ? juce::String (getInfo (c).shortName) : getClassName (c)) + "  " + juce::String (count);
    }
}

ClassLegend::ClassLegend()
{
    setTooltip ("Clic en un instrumento: bloquearlo (el dado no lo cambia). Otro clic: desbloquear");
}

void ClassLegend::update (const std::vector<Slice>& slices, const Pattern& pattern, juce::uint32 lockedClasses)
{
    std::array<int, numDrumClasses> fresh {};
    std::array<bool, numDrumClasses> freshPresent {};

    for (const auto& s : slices)
        if (! s.generated)
            freshPresent[(size_t) s.cls] = true;

    for (const auto& h : pattern.hits)
        if (juce::isPositiveAndBelow (h.sliceIndex, (int) slices.size()))
            ++fresh[(size_t) slices[(size_t) h.sliceIndex].cls];

    if (fresh != counts || freshPresent != present || lockedClasses != locked)
    {
        counts = fresh;
        present = freshPresent;
        locked = lockedClasses;
        repaint();
    }
}

std::vector<ClassLegend::Chip> ClassLegend::layoutChips() const
{
    std::vector<Chip> chips;
    float x = 0.0f;
    const float h = (float) getHeight();

    // Con muchos sonidos distintos, los nombres cortos (KICK, SNR, TAMB...) para que quepan todos.
    float full = 0.0f;
    for (int c = 0; c < numDrumClasses; ++c)
        if (present[(size_t) c])
            full += juce::GlyphArrangement::getStringWidth (chipFont(), chipLabel ((DrumClass) c, counts[(size_t) c], false)) + 52.0f;
    compact = full > (float) getWidth();

    for (int c = 0; c < numDrumClasses; ++c)
    {
        if (! present[(size_t) c])
            continue;

        const float w = juce::GlyphArrangement::getStringWidth (chipFont(), chipLabel ((DrumClass) c, counts[(size_t) c], compact)) + 44.0f;

        if (x + w > (float) getWidth())
            break;

        chips.push_back ({ (DrumClass) c, { x, 2.0f, w, h - 4.0f } });
        x += w + 8.0f;
    }

    return chips;
}

void ClassLegend::paint (juce::Graphics& g)
{
    g.setFont (chipFont());

    for (const auto& chip : layoutChips())
    {
        const auto cls = chip.cls;
        const auto r = chip.bounds;
        const bool isLocked = (locked >> (int) cls) & 1u;
        const auto colour = classColour (cls);

        g.setColour (colour.withAlpha (isLocked ? 0.05f : 0.12f));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
        g.setColour (colour.withAlpha (isLocked ? 0.25f : 0.5f));
        g.drawRoundedRectangle (r.reduced (0.5f), r.getHeight() * 0.5f, 1.0f);

        const auto dot = juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ r.getX() + 13.0f, r.getCentreY() });
        g.setColour (colour.withAlpha (isLocked ? 0.15f : 0.3f));
        g.fillEllipse (dot.expanded (3.0f));
        g.setColour (colour.withAlpha (isLocked ? 0.5f : 1.0f));
        g.fillEllipse (dot);

        g.setColour (Palette::text.withAlpha (isLocked ? 0.5f : 1.0f));
        g.drawText (chipLabel (cls, counts[(size_t) cls], compact), r.withTrimmedLeft (22.0f).withTrimmedRight (20.0f),
                    juce::Justification::centredLeft, false);

        drawLock (g, juce::Rectangle<float> (r.getRight() - 20.0f, r.getY() + 5.0f, 12.0f, r.getHeight() - 10.0f),
                  isLocked, isLocked ? Palette::text : Palette::textDim.withAlpha (0.45f));
    }
}

void ClassLegend::mouseUp (const juce::MouseEvent& e)
{
    for (const auto& chip : layoutChips())
        if (chip.bounds.contains (e.position) && onToggleLock)
            onToggleLock (chip.cls);
}

} // namespace bs
