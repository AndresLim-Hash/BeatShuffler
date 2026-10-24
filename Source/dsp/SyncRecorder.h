#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include "model/SessionState.h"

namespace bs
{

/**
    Graba N compases exactos de la entrada, empezando en el siguiente inicio
    de compas del DAW.

    Hilos: arm/cancel/takeResult se llaman desde el hilo de mensajes; process()
    desde el hilo de audio. El buffer solo se (re)asigna con el estado en Idle,
    y el hilo de audio solo escribe en Armed/Recording, asi que nunca se tocan
    a la vez. No hay asignaciones de memoria en el hilo de audio.
*/
class SyncRecorder
{
public:
    enum class State : int { Idle, Armed, Recording, Finished };
    enum class Error : int { None, TooLong, TransportStopped, SampleRateChanged };

    // --- Hilo de mensajes ----------------------------------------------------
    /** Reserva memoria y queda esperando al proximo compas. */
    bool arm (int bars, double sampleRate, int numChannels, double bpmHint);
    void cancel();

    /** Con el estado en Finished: entrega la grabacion y vuelve a Idle. */
    bool takeResult (Recording& dest);

    State getState() const noexcept                { return state.load (std::memory_order_acquire); }
    Error getLastError() const noexcept            { return lastError.load(); }
    void clearError() noexcept                     { lastError = Error::None; }

    /** Muestras ya escritas. Leer solo indices menores que esto es seguro. */
    juce::int64 getNumRecorded() const noexcept    { return numRecorded.load (std::memory_order_acquire); }
    juce::int64 getTargetLength() const noexcept   { return targetLength.load (std::memory_order_acquire); }
    int getArmedBars() const noexcept              { return armedBars; }
    /** Valido cuando getTargetLength() > 0 (ya empezo a grabar). */
    double getRecordingQuartersPerBar() const noexcept { return recNumerator * 4.0 / recDenominator; }

    /** Buffer que se esta grabando (para dibujar la onda en directo). */
    const juce::AudioBuffer<float>* getLiveBuffer() const noexcept { return buffer.get(); }

    // --- Hilo de audio -------------------------------------------------------
    void process (const juce::AudioBuffer<float>& input, int numSamples,
                  const juce::Optional<juce::AudioPlayHead::PositionInfo>& position,
                  double currentSampleRate) noexcept;

private:
    void write (const juce::AudioBuffer<float>& input, int startInBlock, int numSamples) noexcept;

    std::atomic<State> state { State::Idle };
    std::atomic<Error> lastError { Error::None };
    std::atomic<bool> cancelRequested { false };
    std::atomic<juce::int64> numRecorded { 0 };
    std::atomic<juce::int64> targetLength { 0 };

    std::shared_ptr<juce::AudioBuffer<float>> buffer;
    int armedBars = 4;
    double armedSampleRate = 44100.0;

    // Escritos por el hilo de audio al empezar; leidos tras Finished (acquire).
    double recBpm = 120.0;
    int recNumerator = 4, recDenominator = 4;
    double recStartPpq = 0.0;
};

} // namespace bs
