#include "ui/WaveformView.h"
#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

namespace
{
    constexpr float rulerHeight = 18.0f;
}

WaveformView::WaveformView()
{
    setInterceptsMouseClicks (false, false);
}

void WaveformView::showLive (const juce::AudioBuffer<float>* buffer, juce::int64 recorded, juce::int64 target,
                             double spq, double qpb, int numBars)
{
    live = true;
    samplesPerQuarter = spq;
    quartersPerBar = qpb;
    bars = numBars;
    available = recorded;
    totalSamples = (double) juce::jmax ((juce::int64) 1, target > 0 ? target : recorded);

    if (buffer != nullptr)
        peaks.update (*buffer, recorded);

    repaint();
}

void WaveformView::showEmpty (const juce::String& message)
{
    if (live || emptyMessage != message)
    {
        live = false;
        emptyMessage = message;
        repaint();
    }
}

juce::Rectangle<float> WaveformView::getWaveArea() const
{
    return getLocalBounds().toFloat().reduced (10.0f, 8.0f).withTrimmedTop (rulerHeight);
}

void WaveformView::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();

    g.setColour (Palette::well);
    g.fillRoundedRectangle (bounds, 4.0f);
    g.setColour (Palette::panelEdge);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 4.0f, 1.0f);

    const auto area = getWaveArea();

    if (! live)
    {
        // La primera linea, el que hacer; debajo, en pequeño, el como
        const auto title = emptyMessage.upToFirstOccurrenceOf ("\n", false, false);
        const auto rest = emptyMessage.fromFirstOccurrenceOf ("\n", false, false);
        const auto middle = area.withSizeKeepingCentre (area.getWidth(), 100.0f);
        g.setColour (Palette::text);
        g.setFont (uiFont (22.0f, true));
        g.drawFittedText (title, middle.withHeight (36.0f).toNearestInt(), juce::Justification::centred, 1);
        g.setColour (Palette::dim);
        g.setFont (uiFont (15.0f));
        g.drawFittedText (rest, middle.withTrimmedTop (40.0f).toNearestInt(), juce::Justification::centredTop, 3);
        return;
    }

    auto sampleToX = [&] (double s) { return area.getX() + (float) (s / totalSamples) * area.getWidth(); };

    // Rejilla
    if (samplesPerQuarter > 0.0)
    {
        const int totalQuarters = (int) std::round (bars * quartersPerBar);
        g.setFont (uiFont (12.0f, true));

        for (int q = 0; q <= totalQuarters; ++q)
        {
            const float x = sampleToX (q * samplesPerQuarter);
            const bool isBar = std::fmod ((double) q, quartersPerBar) < 1.0e-6;

            g.setColour (isBar ? Palette::lift (Palette::panelEdge, 0.35f) : Palette::panelEdge.withAlpha (0.6f));
            g.drawVerticalLine ((int) x, area.getY(), area.getBottom());

            if (isBar && q < totalQuarters)
            {
                g.setColour (Palette::dim);
                g.drawText (juce::String (q / (int) std::round (quartersPerBar) + 1),
                            juce::Rectangle<float> (x + 3.0f, area.getY() - rulerHeight, 40.0f, rulerHeight),
                            juce::Justification::centredLeft, false);
            }
        }
    }

    const float midY = area.getCentreY();
    const float displayGain = 1.0f / juce::jlimit (0.05f, 1.0f, peaks.getMaxAbs() * 1.05f);
    const float halfH = (area.getHeight() * 0.5f - 2.0f) * displayGain;
    const auto colour = Palette::danger.interpolatedWith (Palette::text, 0.15f);
    const int width = (int) area.getWidth();

    for (int px = 0; px < width; ++px)
    {
        const double s0 = (double) px / width * totalSamples;
        if (s0 >= (double) available)
            break;

        const auto r = peaks.getRange (s0, (double) (px + 1) / width * totalSamples);
        const float x = area.getX() + (float) px;
        const float yTop = midY - r.getEnd() * halfH;
        const float yBot = midY - r.getStart() * halfH;

        g.setColour (colour);
        g.drawVerticalLine ((int) x, yTop, juce::jmax (yTop + 1.0f, yBot));
    }

    // Zona aun no grabada
    if ((double) available < totalSamples)
    {
        const float xr = sampleToX ((double) available);
        g.setColour (Palette::panel.withAlpha (0.45f));
        g.fillRect (juce::Rectangle<float> (xr, area.getY(), area.getRight() - xr, area.getHeight()));

        juce::Path head;
        head.startNewSubPath (xr, area.getY());
        head.lineTo (xr, area.getBottom());
        strokeWithGlow (g, head, Palette::danger, 1.5f, 4.0f);
    }
}

} // namespace bs
