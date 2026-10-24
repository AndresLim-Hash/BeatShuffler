#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace bs
{

/** Medidor vertical de entrada (IN) y salida (OUT) con caida suave y pico retenido. */
class LevelMeter : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    /** Picos lineales (0..1+) desde la ultima llamada; se llama a ~60 Hz. */
    void setLevels (float inputPeak, float outputPeak);

    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override   { in.clipped = out.clipped = false; repaint(); }   // borra el aviso de saturacion

private:
    struct Channel
    {
        float level = 0.0f;   // 0..1 en la escala del medidor
        float hold = 0.0f;
        int holdFrames = 0;
        bool clipped = false;
        void push (float peak);
    };

    Channel in, out;
};

} // namespace bs
