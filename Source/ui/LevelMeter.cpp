#include "ui/LevelMeter.h"
#include "ui/BeatShufflerLookAndFeel.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <tuple>

namespace bs
{

namespace
{
    constexpr float minDb = -48.0f;

    float toMeter (float gain)
    {
        const float db = juce::Decibels::gainToDecibels (gain, minDb);
        return juce::jlimit (0.0f, 1.0f, (db - minDb) / -minDb);
    }
}

void LevelMeter::Channel::push (float peak)
{
    const float target = toMeter (peak);

    // Sube al instante, baja con suavidad (~20 dB por segundo a 30 fps).
    level = target > level ? target : juce::jmax (target, level - 0.014f);

    if (target >= hold) { hold = target; holdFrames = 23; }
    else if (--holdFrames < 0) hold = juce::jmax (level, hold - 0.02f);

    if (peak >= 0.999f) clipped = true;
}

void LevelMeter::setLevels (float inputPeak, float outputPeak)
{
    const auto before = std::make_tuple (in.level, in.hold, out.level, out.hold, in.clipped, out.clipped);
    in.push (inputPeak);
    out.push (outputPeak);

    if (before != std::make_tuple (in.level, in.hold, out.level, out.hold, in.clipped, out.clipped))
        repaint();
}

void LevelMeter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    const auto labels = r.removeFromBottom (11.0f);
    const float barWidth = (r.getWidth() - 3.0f) * 0.5f;

    auto drawBar = [&] (juce::Rectangle<float> bar, const Channel& c)
    {
        g.setColour (Palette::panel.darker (0.3f));
        g.fillRoundedRectangle (bar, 2.0f);

        // Degradado: verde-cian abajo, ambar a -6 dB, rojo arriba.
        const auto fill = bar.withTop (bar.getBottom() - bar.getHeight() * c.level);
        juce::ColourGradient grad (Palette::accent, bar.getX(), bar.getBottom(), Palette::record, bar.getX(), bar.getY(), false);
        grad.addColour (0.75, juce::Colour (0xffffc24d));
        g.setGradientFill (grad);
        g.fillRoundedRectangle (fill, 2.0f);

        if (c.hold > 0.01f)
        {
            const float y = bar.getBottom() - bar.getHeight() * c.hold;
            g.setColour (Palette::text.withAlpha (0.85f));
            g.fillRect (bar.getX(), y - 1.0f, bar.getWidth(), 1.5f);
        }

        if (c.clipped)
        {
            g.setColour (Palette::record);
            g.fillRoundedRectangle (bar.withHeight (3.0f), 1.0f);
        }
    };

    drawBar (r.withWidth (barWidth), in);
    drawBar (r.withTrimmedLeft (barWidth + 3.0f), out);

    g.setColour (Palette::textDim);
    g.setFont (juce::FontOptions (8.0f, juce::Font::bold));
    g.drawText ("IN", labels.withWidth (barWidth + 1.5f), juce::Justification::centred, false);
    g.drawText ("OUT", labels.withTrimmedLeft (barWidth + 1.5f), juce::Justification::centred, false);
}

} // namespace bs
