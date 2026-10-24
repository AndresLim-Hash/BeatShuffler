#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>

namespace bs
{

/** Minimos y maximos por bloques de 128 muestras, para dibujar ondas rapido.
    Se actualiza de forma incremental mientras se graba. */
class PeakCache
{
public:
    static constexpr int samplesPerPeak = 128;

    void update (const juce::AudioBuffer<float>& buffer, juce::int64 available);

    /** Rango (min, max) entre dos posiciones en muestras. */
    juce::Range<float> getRange (double startSample, double endSample) const;

    /** Pico absoluto de todo lo leido (para normalizar la vista). */
    float getMaxAbs() const noexcept         { return maxAbs; }
    juce::int64 getNumSamples() const noexcept { return covered; }

private:
    const void* source = nullptr;
    juce::int64 completePeaks = 0;
    juce::int64 covered = 0;
    std::vector<float> peakMin, peakMax;
    float maxAbs = 0.0f;
};

} // namespace bs
