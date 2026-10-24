#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "ui/PeakCache.h"

namespace bs
{

/** Onda de la grabacion en curso (o un mensaje si no hay nada). La edicion
    del patron grabado la hace PatternView. */
class WaveformView : public juce::Component
{
public:
    WaveformView();

    /** Grabacion en curso: solo se leen las muestras ya escritas. */
    void showLive (const juce::AudioBuffer<float>* buffer, juce::int64 recorded, juce::int64 target,
                   double samplesPerQuarter, double quartersPerBar, int bars);

    void showEmpty (const juce::String& message);

    void paint (juce::Graphics&) override;

private:
    juce::Rectangle<float> getWaveArea() const;

    bool live = false;
    juce::String emptyMessage;
    PeakCache peaks;

    juce::int64 available = 0;
    double totalSamples = 1.0;
    double samplesPerQuarter = 0.0;
    double quartersPerBar = 4.0;
    int bars = 4;
};

} // namespace bs
