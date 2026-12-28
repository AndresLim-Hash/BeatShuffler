#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>

namespace bs
{

/**
    El transporte del programa suelto (standalone): sin DAW no hay quien diga si suena, por que compas
    va ni a que tempo, y sin eso el plugin ni graba ni toca. Compas de 4/4.

    play(), stop() y setBpm() se llaman desde la ventana; advance(), una vez por bloque de audio.
*/
class StandaloneTransport
{
public:
    static constexpr double minBpm = 40.0, maxBpm = 240.0;

    void play() noexcept                       { fromStart = true; playing = true; }
    void stop() noexcept                       { playing = false; }
    bool isPlaying() const noexcept            { return playing; }

    void setBpm (double b) noexcept            { bpm = juce::jlimit (minBpm, maxBpm, b); }
    double getBpm() const noexcept             { return bpm; }

    /** Negras desde el principio, para el contador. */
    double getPpq() const noexcept             { return shown; }

    /** La posicion al empezar este bloque, y avanza hasta el siguiente. */
    juce::AudioPlayHead::PositionInfo advance (int numSamples, double sampleRate) noexcept
    {
        if (fromStart.exchange (false))
            ppq = 0.0;

        const double tempo = bpm;
        const bool on = playing;
        juce::AudioPlayHead::PositionInfo info;
        info.setIsPlaying (on);
        info.setBpm (tempo);
        info.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
        info.setPpqPosition (ppq);
        info.setPpqPositionOfLastBarStart (std::floor (ppq / 4.0 + 1.0e-9) * 4.0);
        shown = ppq;
        if (on && sampleRate > 0.0)
            ppq += numSamples * tempo / (60.0 * sampleRate);
        return info;
    }

private:
    std::atomic<bool> playing { false }, fromStart { false };
    std::atomic<double> bpm { 120.0 }, shown { 0.0 };
    double ppq = 0.0;    // solo el hilo de audio
};

} // namespace bs
