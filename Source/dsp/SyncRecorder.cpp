#include "dsp/SyncRecorder.h"

namespace bs
{

bool SyncRecorder::arm (int bars, double sampleRate, int numChannels, double bpmHint)
{
    auto expected = state.load();

    if (expected == State::Armed || expected == State::Recording)
        return false;

    // El tempo real se lee al empezar; reservamos para la mitad de tempo
    // (el doble de duracion) para no quedarnos cortos. Maximo 10 minutos.
    const double bpmForSizing = juce::jmax (20.0, juce::jmin (bpmHint, 300.0) * 0.5);
    const double maxQuartersPerBar = 7.0;   // hasta 7/4 o 14/8
    const double seconds = juce::jmin (600.0, bars * maxQuartersPerBar * 60.0 / bpmForSizing);
    const int capacity = (int) std::ceil (seconds * sampleRate) + 1;

    buffer = std::make_shared<juce::AudioBuffer<float>> (juce::jlimit (1, 2, numChannels), capacity);
    buffer->clear();

    armedBars = bars;
    armedSampleRate = sampleRate;
    numRecorded.store (0, std::memory_order_release);
    targetLength.store (0, std::memory_order_release);
    cancelRequested = false;
    lastError = Error::None;

    state.store (State::Armed, std::memory_order_release);
    return true;
}

void SyncRecorder::cancel()
{
    auto armed = State::Armed;

    if (state.compare_exchange_strong (armed, State::Idle))
        return;

    auto finished = State::Finished;

    if (state.compare_exchange_strong (finished, State::Idle))
        return;

    if (state.load() == State::Recording)
        cancelRequested = true;   // el hilo de audio lo atiende en el proximo bloque
}

bool SyncRecorder::takeResult (Recording& dest)
{
    if (state.load (std::memory_order_acquire) != State::Finished || buffer == nullptr)
        return false;

    const auto length = (int) numRecorded.load (std::memory_order_acquire);
    buffer->setSize (buffer->getNumChannels(), length, true, false, true);   // sin realojar

    dest.audio = std::move (buffer);
    dest.sampleRate = armedSampleRate;
    dest.bpm = recBpm;
    dest.numerator = recNumerator;
    dest.denominator = recDenominator;
    dest.bars = armedBars;
    dest.startPpq = recStartPpq;

    buffer = nullptr;
    state.store (State::Idle, std::memory_order_release);
    return true;
}

void SyncRecorder::process (const juce::AudioBuffer<float>& input, int numSamples,
                            const juce::Optional<juce::AudioPlayHead::PositionInfo>& position,
                            double currentSampleRate) noexcept
{
    auto current = state.load (std::memory_order_acquire);

    if (current == State::Armed)
    {
        if (! position.hasValue() || ! position->getIsPlaying())
            return;

        const auto ppqOpt = position->getPpqPosition();
        const auto bpmOpt = position->getBpm();

        if (! ppqOpt.hasValue() || ! bpmOpt.hasValue() || *bpmOpt <= 0.0)
            return;

        const auto sig = position->getTimeSignature().orFallback (juce::AudioPlayHead::TimeSignature{});
        const int num = juce::jmax (1, sig.numerator);
        const int den = juce::jmax (1, sig.denominator);
        const double quartersPerBar = num * 4.0 / den;
        const double ppq = *ppqOpt;
        const double samplesPerQuarter = currentSampleRate * 60.0 / *bpmOpt;

        const double lastBar = position->getPpqPositionOfLastBarStart()
                                   .orFallback (std::floor (ppq / quartersPerBar + 1.0e-9) * quartersPerBar);

        // Si estamos justo en el inicio del compas (menos de media muestra), empezamos ya.
        const double halfSampleInQuarters = 0.5 / samplesPerQuarter;
        double nextBar = lastBar;

        if (ppq - lastBar > halfSampleInQuarters)
            nextBar = lastBar + quartersPerBar;

        const double offset = (nextBar - ppq) * samplesPerQuarter;

        if (offset >= (double) numSamples)
            return;

        const int startInBlock = juce::jlimit (0, numSamples - 1, (int) std::llround (juce::jmax (0.0, offset)));

        // Primero reclamamos el estado: a partir de aqui la interfaz no toca
        // el buffer ni los parametros de arm().
        auto armed = State::Armed;

        if (! state.compare_exchange_strong (armed, State::Recording, std::memory_order_acq_rel))
            return;   // cancelado justo ahora desde la interfaz

        if (std::abs (currentSampleRate - armedSampleRate) > 0.5)
        {
            lastError = Error::SampleRateChanged;
            state.store (State::Idle, std::memory_order_release);
            return;
        }

        const auto target = (juce::int64) std::llround (armedBars * quartersPerBar * samplesPerQuarter);

        if (buffer == nullptr || target > buffer->getNumSamples())
        {
            lastError = Error::TooLong;
            state.store (State::Idle, std::memory_order_release);
            return;
        }

        recBpm = *bpmOpt;
        recNumerator = num;
        recDenominator = den;
        recStartPpq = nextBar;
        targetLength.store (target, std::memory_order_release);

        write (input, startInBlock, numSamples - startInBlock);
        return;
    }

    if (current == State::Recording)
    {
        if (cancelRequested.exchange (false))
        {
            state.store (State::Idle, std::memory_order_release);
            return;
        }

        if (position.hasValue() && ! position->getIsPlaying())
        {
            lastError = Error::TransportStopped;
            state.store (State::Idle, std::memory_order_release);
            return;
        }

        write (input, 0, numSamples);
    }
}

void SyncRecorder::write (const juce::AudioBuffer<float>& input, int startInBlock, int count) noexcept
{
    const auto written = numRecorded.load (std::memory_order_relaxed);
    const auto target = targetLength.load (std::memory_order_relaxed);
    const int toWrite = (int) juce::jmin ((juce::int64) count, target - written);

    if (toWrite > 0 && input.getNumChannels() > 0)
    {
        for (int ch = 0; ch < buffer->getNumChannels(); ++ch)
        {
            const int srcCh = juce::jmin (ch, input.getNumChannels() - 1);
            buffer->copyFrom (ch, (int) written, input, srcCh, startInBlock, toWrite);
        }
    }

    const auto total = written + juce::jmax (0, toWrite);
    numRecorded.store (total, std::memory_order_release);

    if (total >= target)
        state.store (State::Finished, std::memory_order_release);
}

} // namespace bs
