#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace bs
{

/** Medidores de entrada y salida: una barra cada uno, con su pico en dB al lado. */
class LevelMeter : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    /** Picos lineales (0..1+) desde la ultima llamada; se llama en cada fotograma. */
    void setLevels (float inputPeak, float outputPeak);

    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override   { in = {}; out = {}; repaint(); }   // pone los picos a cero

private:
    struct Channel
    {
        float level = 0.0f;       // 0..1 en la escala del medidor
        float peakDb = -100.0f;   // el pico de los ultimos segundos
        int holdFrames = 0;
        void push (float peak);
    };

    Channel in, out;
};

} // namespace bs
