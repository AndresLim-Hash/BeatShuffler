#include "ui/PeakCache.h"

namespace bs
{

void PeakCache::update (const juce::AudioBuffer<float>& buffer, juce::int64 available)
{
    available = juce::jmin (available, (juce::int64) buffer.getNumSamples());

    if (source != &buffer || available < completePeaks * samplesPerPeak)
    {
        source = &buffer;
        completePeaks = 0;
        peakMin.clear();
        peakMax.clear();
        maxAbs = 0.0f;
    }

    const auto numPeaks = (available + samplesPerPeak - 1) / samplesPerPeak;
    peakMin.resize ((size_t) numPeaks, 0.0f);
    peakMax.resize ((size_t) numPeaks, 0.0f);

    for (auto p = completePeaks; p < numPeaks; ++p)
    {
        const int s0 = (int) (p * samplesPerPeak);
        const int s1 = (int) juce::jmin (available, (p + 1) * samplesPerPeak);
        float lo = 0.0f, hi = 0.0f;

        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            const auto range = juce::FloatVectorOperations::findMinAndMax (buffer.getReadPointer (ch, s0), s1 - s0);
            lo = juce::jmin (lo, range.getStart());
            hi = juce::jmax (hi, range.getEnd());
        }

        peakMin[(size_t) p] = lo;
        peakMax[(size_t) p] = hi;
        maxAbs = juce::jmax (maxAbs, hi, -lo);
    }

    completePeaks = available / samplesPerPeak;   // el ultimo bloque parcial se recalcula
    covered = available;
}

juce::Range<float> PeakCache::getRange (double startSample, double endSample) const
{
    const auto numPeaks = (juce::int64) peakMax.size();
    auto p0 = juce::jmax ((juce::int64) 0, (juce::int64) (startSample / samplesPerPeak));
    auto p1 = juce::jmin (numPeaks, juce::jmax (p0 + 1, (juce::int64) std::ceil (endSample / samplesPerPeak)));

    float lo = 0.0f, hi = 0.0f;
    for (auto p = p0; p < p1; ++p)
    {
        lo = juce::jmin (lo, peakMin[(size_t) p]);
        hi = juce::jmax (hi, peakMax[(size_t) p]);
    }

    return { lo, hi };
}

} // namespace bs
