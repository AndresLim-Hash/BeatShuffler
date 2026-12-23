#include "ui/LevelMeter.h"
#include "ui/BeatShufflerLookAndFeel.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <tuple>

namespace bs
{

namespace
{
    constexpr float minDb = -60.0f, maxDb = 3.0f;
    constexpr int holdFor = 45;              // fotogramas que se queda el numero (1,5 s)

    float toMeter (float db)    { return juce::jlimit (0.0f, 1.0f, (db - minDb) / (maxDb - minDb)); }
    float toDb (float level)    { return minDb + level * (maxDb - minDb); }

    // Los mismos avisos que en el resto de la familia: amarillo desde -6 dB, rojo al llegar a 0
    juce::Colour colourFor (float db)
    {
        return db > -0.1f ? Palette::danger : db > -6.0f ? Palette::warning : Palette::good;
    }
}

void LevelMeter::Channel::push (float peak)
{
    const float db = juce::Decibels::gainToDecibels (peak, -100.0f);

    // Sube al instante y baja con suavidad (unos 26 dB por segundo a 30 fotogramas)
    level = juce::jmax (toMeter (db), level - 0.014f);

    if (db >= peakDb)            { peakDb = db; holdFrames = holdFor; }
    else if (--holdFrames < 0)   { peakDb = db; holdFrames = 0; }
}

void LevelMeter::setLevels (float inputPeak, float outputPeak)
{
    const auto shown = [this] { return std::make_tuple (in.level, juce::roundToInt (in.peakDb * 10.0f), out.level, juce::roundToInt (out.peakDb * 10.0f)); };
    const auto before = shown();
    in.push (inputPeak);
    out.push (outputPeak);

    if (before != shown())
        repaint();
}

void LevelMeter::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const float rowHeight = bounds.getHeight() * 0.5f;
    int row = 0;

    for (const auto* c : { &in, &out })
    {
        auto r = bounds.withHeight (rowHeight).translated (0.0f, rowHeight * (float) row);

        g.setColour (Palette::dim);
        g.setFont (capsFont (10.0f));
        g.drawFittedText (row == 0 ? "ENTRADA" : "SALIDA", r.removeFromLeft (56.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.7f);

        const auto readout = r.removeFromRight (56.0f);
        const auto bar = r.withSizeKeepingCentre (r.getWidth(), 7.0f);
        g.setColour (Palette::well);
        g.fillRoundedRectangle (bar, 3.5f);

        if (c->level > 0.0f)
        {
            g.setColour (colourFor (toDb (c->level)));
            g.fillRoundedRectangle (bar.withWidth (juce::jmax (7.0f, bar.getWidth() * c->level)), 3.5f);
        }

        g.setColour (c->peakDb > -0.1f ? Palette::danger : Palette::text);
        g.setFont (uiFont (11.5f, true));
        g.drawFittedText (c->peakDb <= minDb ? u8 ("−∞ dB") : juce::String (c->peakDb, 1) + " dB", readout.toNearestInt(),
                          juce::Justification::centredRight, 1, 0.7f);
        ++row;
    }
}

} // namespace bs
