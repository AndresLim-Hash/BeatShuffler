#include "dsp/PatternPlayer.h"

namespace bs
{

namespace
{
    /** Funcion de Bessel modificada de orden cero (ventana de Kaiser). */
    double besselI0 (double x)
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 40; ++k)
        {
            term *= (x / (2.0 * k)) * (x / (2.0 * k));
            sum += term;
        }
        return sum;
    }
}

SincKernel::SincKernel (double sourceSamplesPerOutputSample)
{
    constexpr double beta = 9.0, passband = 0.97;
    const double stretch = juce::jmax (1.0, sourceSamplesPerOutputSample);
    const double cutoff = 0.5 * passband / stretch;   // ciclos por muestra de origen
    const double pi = juce::MathConstants<double>::pi;
    taps = 2 * (int) std::ceil (32.0 * stretch);
    table.resize ((size_t) (phases + 1) * (size_t) taps);

    for (int p = 0; p <= phases; ++p)
    {
        float* row = table.data() + (size_t) p * (size_t) taps;
        double sum = 0.0;
        std::vector<double> values ((size_t) taps);
        for (int j = 0; j < taps; ++j)
        {
            const double x = (double) (j - (taps / 2 - 1)) - (double) p / phases;
            const double w = x / (taps / 2);
            const double window = std::abs (w) < 1.0 ? besselI0 (beta * std::sqrt (1.0 - w * w)) / besselI0 (beta) : 0.0;
            const double sinc = std::abs (x) < 1.0e-12 ? 2.0 * cutoff : std::sin (2.0 * pi * cutoff * x) / (pi * x);
            values[(size_t) j] = sinc * window;
            sum += values[(size_t) j];
        }
        for (int j = 0; j < taps; ++j)
            row[j] = (float) (values[(size_t) j] / sum);
    }
}

float SincKernel::sample (const float* data, int length, double position) const noexcept
{
    const auto index = (int) std::floor (position);
    const double phase = (position - index) * phases;
    const auto row = (int) phase;
    const auto mix = (float) (phase - row);
    const float* a = table.data() + (size_t) row * (size_t) taps;
    const float* b = a + taps;
    const int first = index - (taps / 2 - 1);
    const int from = juce::jmax (0, -first), to = juce::jmin (taps, length - first);

    float sum = 0.0f;
    for (int j = from; j < to; ++j)
        sum += data[first + j] * (a[j] + mix * (b[j] - a[j]));
    return sum;
}

//==============================================================================
PatternPlayer::PatternPlayer()
{
    keepAlive.reserve (64);
}

//==============================================================================
void PatternPlayer::setSnapshot (std::shared_ptr<const PlaybackSnapshot> snapshot, bool cutVoices)
{
    if (snapshot != nullptr)
    {
        keepAlive.push_back (snapshot);
        chooseKernel (snapshot->sourceSampleRate);
    }

    hasSnapshot = snapshot != nullptr;

    {
        const juce::SpinLock::ScopedLockType lock (pendingLock);
        pending = std::move (snapshot);
        pendingValid = true;
        pendingCut = pendingCut || cutVoices;
        pendingQueued = nullptr;        // un cambio inmediato anula el que estaba en cola
        pendingQueuedValid = true;
    }

    collectGarbage();
}

void PatternPlayer::queueSnapshot (std::shared_ptr<const PlaybackSnapshot> snapshot, double atHostPpq)
{
    if (snapshot != nullptr)
        keepAlive.push_back (snapshot);

    {
        const juce::SpinLock::ScopedLockType lock (pendingLock);
        pendingQueued = std::move (snapshot);
        pendingQueuedPpq = atHostPpq;
        pendingQueuedValid = true;
    }

    collectGarbage();
}

void PatternPlayer::setFills (std::shared_ptr<const FillPlan> plan)
{
    if (plan != nullptr)
        keepFills.push_back (plan);

    {
        const juce::SpinLock::ScopedLockType lock (pendingLock);
        pendingFills = std::move (plan);
        pendingFillsValid = true;
    }

    collectGarbage();
}

void PatternPlayer::chooseKernel (double sourceSampleRate)
{
    const juce::ScopedLock lock (kernelLock);
    lastSourceRate = sourceSampleRate;

    if (sourceSampleRate <= 0.0 || hostSampleRate <= 0.0 || juce::exactlyEqual (sourceSampleRate, hostSampleRate))
    {
        kernel = nullptr;
        return;
    }

    const double ratio = sourceSampleRate / hostSampleRate;
    auto& made = kernels[(juce::int64) std::llround (ratio * 1.0e6)];
    if (made == nullptr)
        made = std::make_unique<SincKernel> (ratio);
    kernel = made.get();
}

void PatternPlayer::collectGarbage()
{
    // Un patron que solo sigue en keepAlive ya no lo usa nadie: se libera aqui,
    // nunca en el hilo de audio.
    keepAlive.erase (std::remove_if (keepAlive.begin(), keepAlive.end(),
                                     [] (const auto& s) { return s.use_count() == 1; }),
                     keepAlive.end());
    keepFills.erase (std::remove_if (keepFills.begin(), keepFills.end(),
                                     [] (const auto& p) { return p.use_count() == 1; }),
                     keepFills.end());
}

void PatternPlayer::audition (juce::int64 srcStart, juce::int64 srcLength, int source)
{
    auditionStart = srcStart;
    auditionLength = srcLength;
    auditionSource = source;
    ++auditionSeq;
}

//==============================================================================
void PatternPlayer::prepare (double sampleRate)
{
    hostSampleRate = sampleRate;
    chooseKernel (lastSourceRate);
    expectedPpq = -1.0e9;
    wasPlaying = false;

    for (auto& v : voices)
        v.active = false;
}

void PatternPlayer::process (juce::AudioBuffer<float>& output,
                             const juce::Optional<juce::AudioPlayHead::PositionInfo>& position,
                             bool playPattern) noexcept
{
    // 1. Recoger un patron nuevo si lo hay (sin esperar si la interfaz tiene el lock).
    {
        const juce::SpinLock::ScopedTryLockType lock (pendingLock);

        if (lock.isLocked() && pendingValid)
        {
            const bool sameAudio = current != nullptr && pending != nullptr
                                && current->audio == pending->audio && current->layers == pending->layers;

            if (! sameAudio && current != nullptr)
            {
                // Cambia el audio de origen: las voces viejas terminan con fundido
                // usando el patron anterior, que mantenemos vivo mientras suenen.
                if (previous != nullptr)
                    for (auto& v : voices)
                        if (v.src == previous->audio.get() || (previous->layers != nullptr && v.src == previous->layers.get()))
                            v.active = false;

                previous = std::move (current);
                killAllVoices();
            }

            current = std::move (pending);
            pending = nullptr;
            pendingValid = false;
            needsRechase = needsRechase || pendingCut || ! sameAudio;   // recolocar las voces segun el patron nuevo
            pendingCut = false;
        }

        if (lock.isLocked() && pendingQueuedValid)
        {
            queued = std::move (pendingQueued);
            queuedAt = pendingQueuedPpq;
            pendingQueued = nullptr;
            pendingQueuedValid = false;
        }

        if (lock.isLocked() && pendingFillsValid)
        {
            fills = std::move (pendingFills);
            pendingFills = nullptr;
            pendingFillsValid = false;
        }
    }

    const int numSamples = output.getNumSamples();

    // 2. Escucha de un golpe suelto.
    const int seq = auditionSeq.load();

    if (seq != lastAuditionSeq)
    {
        lastAuditionSeq = seq;

        if (current != nullptr)
            startVoice (auditionStart.load(), auditionLength.load(), 0.0, 0, 1.0f, 0, -1, auditionSource.load());
    }

    if (current == nullptr)
    {
        loopPosition = -1.0;
        renderVoices (output);
        return;
    }

    srcStep = current->sourceSampleRate / hostSampleRate;

    const bool playing = playPattern && position.hasValue() && position->getIsPlaying()
                         && position->getPpqPosition().hasValue() && position->getBpm().hasValue()
                         && *position->getBpm() > 0.0;

    if (! playing)
    {
        if (wasPlaying)
            killAllVoices();

        wasPlaying = false;
        loopPosition = -1.0;
        hostPpq = -1.0;
        renderVoices (output);
        return;
    }

    const double ppq = *position->getPpqPosition();
    const double hostSamplesPerQuarter = hostSampleRate * 60.0 / *position->getBpm();
    const double blockQuarters = numSamples / hostSamplesPerQuarter;
    hostPpq = ppq;

    // Cambio en cola: entra en el bloque que alcanza su compas. Comparte el audio
    // con el patron actual, asi que las voces siguen sonando sin cortes.
    if (queued != nullptr && ppq + blockQuarters > queuedAt + 1.0e-9)
    {
        if (current == nullptr || (queued->audio == current->audio && queued->layers == current->layers))
        {
            current = std::move (queued);
            ++queuedSwitches;
        }

        queued = nullptr;
    }
    const double loopLength = current->loopLengthQuarters;

    double loopPos = std::fmod (ppq - current->startPpq, loopLength);
    if (loopPos < 0.0)
        loopPos += loopLength;

    // Salto en la linea de tiempo (loop del DAW, clic en otra posicion...) o arranque.
    const bool jumped = ! wasPlaying || std::abs (ppq - expectedPpq) > 0.01;

    if (jumped || needsRechase)
    {
        if (wasPlaying || needsRechase)
            killAllVoices();

        needsRechase = false;
        const auto* fill = nextFill (ppq);
        chase (fill != nullptr && fill->from <= ppq ? *fill->snapshot : *current, loopPos, hostSamplesPerQuarter);
        nextLoopPos = -1.0;
    }

    // En reproduccion continua cada bloque empieza exactamente donde acabo el
    // anterior: ningun golpe se dispara dos veces ni se pierde por redondeo.
    double from = loopPos;

    if (nextLoopPos >= 0.0)
    {
        double diff = loopPos - nextLoopPos;
        if (diff > loopLength * 0.5)  diff -= loopLength;
        if (diff < -loopLength * 0.5) diff += loopLength;

        if (std::abs (diff) < 1.0e-3)
            from = nextLoopPos;
    }

    triggerBlock (from, blockQuarters, ppq, hostSamplesPerQuarter);
    nextLoopPos = std::fmod (from + blockQuarters, loopLength);

    expectedPpq = ppq + blockQuarters;
    wasPlaying = true;
    loopPosition = loopPos;

    renderVoices (output);
}

//==============================================================================
const FillPlan::Fill* PatternPlayer::nextFill (double ppq) const noexcept
{
    if (fills == nullptr || current == nullptr)
        return nullptr;

    const auto& list = fills->fills;
    auto it = std::upper_bound (list.begin(), list.end(), ppq, [] (double v, const FillPlan::Fill& f) { return v < f.to; });

    // Los de otra grabacion se saltan: las voces leen el audio del patron actual
    while (it != list.end() && (it->snapshot->audio != current->audio || it->snapshot->layers != current->layers))
        ++it;
    return it != list.end() ? &*it : nullptr;
}

void PatternPlayer::triggerBlock (double from, double quarters, double ppq, double hostSamplesPerQuarter) noexcept
{
    const double loopLength = current->loopLengthQuarters;

    for (double done = 0.0; done < quarters;)
    {
        const auto* fill = nextFill (ppq + done);
        const bool inside = fill != nullptr && fill->from <= ppq + done;
        const double end = fill == nullptr ? quarters : juce::jmin (quarters, (inside ? fill->to : fill->from) - ppq);

        const double start = done > 0.0 ? std::fmod (from + done, loopLength) : from;
        triggerRange (inside ? *fill->snapshot : *current, start, start + (end - done), hostSamplesPerQuarter, done * hostSamplesPerQuarter);

        if (end <= done)      // redondeo: nunca se queda dando vueltas
            break;
        done = end;
    }
}

void PatternPlayer::triggerRange (const PlaybackSnapshot& pattern, double from, double to, double hostSamplesPerQuarter, double firstDelay) noexcept
{
    const auto& events = pattern.events;
    const double loopLength = pattern.loopLengthQuarters;

    auto triggerSegment = [&] (double a, double b, double delayBase)
    {
        auto it = std::lower_bound (events.begin(), events.end(), a,
                                    [] (const PatternEvent& e, double v) { return e.ppq < v; });

        for (; it != events.end() && it->ppq < b; ++it)
        {
            // A otra frecuencia un golpe cae entre dos muestras: se empieza en la siguiente y se lee el audio
            // desde donde toca. Si no, cada golpe se movia media muestra y sus cruces dejaban de sumar.
            const double exact = delayBase + (it->ppq - a) * hostSamplesPerQuarter;
            const bool resampling = kernel.load() != nullptr;
            const int delay = (int) (resampling ? std::ceil (exact) : (double) std::llround (exact));
            const double between = resampling ? ((double) delay - exact) * srcStep : 0.0;
            startVoice (it->srcStart, it->srcLength, 0.0, juce::jmax (0, delay), it->gain, it->chokeGroup, it->tag, it->source, it->fadeIn, it->fadeOut, it->attack, between);
        }
    };

    if (to <= loopLength)
    {
        triggerSegment (from, to, firstDelay);
    }
    else
    {
        triggerSegment (from, loopLength, firstDelay);
        triggerSegment (0.0, to - loopLength, firstDelay + (loopLength - from) * hostSamplesPerQuarter);
    }
}

void PatternPlayer::chase (const PlaybackSnapshot& pattern, double loopPos, double hostSamplesPerQuarter) noexcept
{
    // Al arrancar a mitad de un golpe, lo hacemos sonar desde donde toca.
    const double loopLength = pattern.loopLengthQuarters;

    for (const auto& e : pattern.events)
    {
        for (const double eventPos : { e.ppq, e.ppq - loopLength })
        {
            if (eventPos >= loopPos)
                continue;

            const double elapsedSrc = (loopPos - eventPos) * hostSamplesPerQuarter * srcStep;

            if (elapsedSrc < (double) e.srcLength)
            {
                startVoice (e.srcStart, e.srcLength, elapsedSrc, 0, e.gain, e.chokeGroup, e.tag, e.source, e.fadeIn, e.fadeOut, e.attack);
                break;
            }
        }
    }
}

void PatternPlayer::startVoice (juce::int64 srcStart, juce::int64 srcLength, double offsetIntoSlice, int delay, float gain,
                                int chokeGroup, int tag, int source, int fadeIn, int fadeOut, int attack, double between) noexcept
{
    if (current == nullptr || srcLength <= 0)
        return;

    const auto* audio = source == 1 ? current->layers.get() : current->audio.get();
    if (audio == nullptr)
        return;
    const double srcEnd = (double) juce::jmin ((juce::int64) audio->getNumSamples(), srcStart + srcLength);
    // A la misma frecuencia se lee siempre en muestras enteras: el audio sale tal cual, sin interpolar
    const double exactStart = (double) srcStart + offsetIntoSlice + between;
    const double startPos = kernel.load() == nullptr ? std::round (exactStart) : exactStart;

    if (srcStart < 0 || startPos >= srcEnd)
        return;

    // Corte por instrumento: las voces del mismo grupo que ya suenan se apagan
    // (con un fundido corto) justo cuando empieza esta.
    if (chokeGroup > 0)
        for (auto& v : voices)
            if (v.active && v.chokeGroup == chokeGroup && v.delay <= delay)
                v.chokeAt = v.chokeAt >= 0 ? juce::jmin (v.chokeAt, delay) : delay;

    Voice* target = nullptr;

    for (auto& v : voices)
    {
        if (! v.active)
        {
            target = &v;
            break;
        }
    }

    if (target == nullptr)
    {
        // Sin voces libres: robamos la que menos le queda.
        target = &voices[0];
        for (auto& v : voices)
            if (v.end - v.pos < target->end - target->pos)
                target = &v;
    }

    target->active = true;
    target->src = audio;
    target->pos = startPos;
    target->end = srcEnd;
    target->delay = delay;
    target->gain = gain;
    const double srcRate = current->sourceSampleRate;
    if (fadeIn > 0)
    {
        // Fundido cruzado: la entrada ocupa el margen antes del ataque y la salida las
        // fadeOut muestras de mas tras el final (el margen del recorte siguiente), con
        // curvas que suman 1. Al empezar a mitad de un golpe: si aun no ha llegado el
        // ataque, la entrada acaba en el ataque; si ya sono, 3 ms.
        const double toAttack = (double) attack - offsetIntoSlice;
        const double fadeInSrc = offsetIntoSlice <= 0.0 ? (double) fadeIn
                               : toAttack > 0.0 ? juce::jlimit (0.0001 * srcRate, 0.003 * srcRate, toAttack)
                                                : 0.003 * srcRate;
        target->fadeInTotal = juce::jmax (1, (int) std::lround (fadeInSrc * hostSampleRate / srcRate));
        target->fadeLength = juce::jlimit (1.0, juce::jmax (1.0, (double) srcLength * 0.5), (double) juce::jmax (1, fadeOut));
    }
    else
    {
        // Versiones anteriores. Entrada: 1 ms, que cae en el pre-roll antes del ataque;
        // al empezar a mitad de un golpe, 3 ms. Salida: hasta 6 ms, sin pasar de
        // una cuarta parte del recorte, para que la cola no se corte en seco.
        target->fadeInTotal = juce::jmax (1, (int) ((offsetIntoSlice > 0.0 ? 0.003 : 0.001) * hostSampleRate));
        target->fadeLength = juce::jlimit (1.0, juce::jmax (1.0, 0.006 * srcRate), (double) srcLength * 0.25);
    }
    target->fadeIn = target->fadeInTotal;
    target->release = -1;
    target->chokeGroup = chokeGroup;
    target->chokeAt = -1;
    target->tag = tag;
}

void PatternPlayer::killAllVoices() noexcept
{
    const int killSamples = (int) (0.004 * hostSampleRate);

    for (auto& v : voices)
    {
        if (! v.active)
            continue;

        if (v.delay > 0)
            v.active = false;
        else
            v.startRelease (killSamples);
    }
}

namespace
{
    /** Curva de fundido suave (medio coseno): 0 -> 0, 1 -> 1. */
    inline float fadeCurve (double x) noexcept
    {
        return (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * juce::jlimit (0.0, 1.0, x)));
    }
}

void PatternPlayer::renderVoice (Voice& v, juce::AudioBuffer<float>& output) noexcept
{
    const int numSamples = output.getNumSamples();
    const int numOut = output.getNumChannels();
    const int srcChannels = v.src->getNumChannels();
    const int srcLength = v.src->getNumSamples();
    const int chokeSamples = (int) (0.005 * hostSampleRate);
    const bool audible = soloTag < 0 || v.tag == soloTag;
    const auto* resampler = kernel.load();

    // Un proyecto estereo en una pista mono suena como la mezcla de sus dos canales
    const bool downmix = numOut == 1 && srcChannels > 1;
    const float channelGain = downmix ? 1.0f / (float) srcChannels : 1.0f;
    const int reads = downmix ? srcChannels : 1;

    int i = v.delay;
    while (i < numSamples)
    {
        if (i == v.chokeAt)
            v.startRelease (chokeSamples);

        if (v.pos >= v.end || v.release == 0)
        {
            v.active = false;
            break;
        }

        // Tramo sin fundidos a la misma frecuencia: una suma directa del audio, sin mirar muestra a muestra
        if (resampler == nullptr && v.fadeIn == 0 && v.release < 0 && v.end - v.pos >= v.fadeLength)
        {
            int run = juce::jmin (numSamples - i, (int) std::floor (v.end - v.pos - v.fadeLength) + 1);
            if (v.chokeAt > i)
                run = juce::jmin (run, v.chokeAt - i);

            if (audible)
            {
                const auto at = (int) v.pos;
                for (int ch = 0; ch < numOut; ++ch)
                    for (int read = 0; read < reads; ++read)
                        juce::FloatVectorOperations::addWithMultiply (output.getWritePointer (ch, i),
                                                                      v.src->getReadPointer (juce::jmin (ch + read, srcChannels - 1), at),
                                                                      v.gain * channelGain, run);
            }

            v.pos += run;
            i += run;
            continue;
        }

        const double remaining = v.end - v.pos;
        float g = v.gain * channelGain;

        if (remaining < v.fadeLength)
            g *= fadeCurve (remaining / v.fadeLength);

        if (v.fadeIn > 0)
        {
            g *= fadeCurve (1.0 - (double) v.fadeIn / (double) v.fadeInTotal);
            --v.fadeIn;
        }

        if (v.release > 0)
        {
            g *= fadeCurve ((double) v.release / (double) v.releaseTotal);
            --v.release;
        }

        if (audible)
        {
            for (int ch = 0; ch < numOut; ++ch)
                for (int read = 0; read < reads; ++read)
                {
                    const float* d = v.src->getReadPointer (juce::jmin (ch + read, srcChannels - 1));
                    output.addSample (ch, i, g * (resampler != nullptr ? resampler->sample (d, srcLength, v.pos) : d[(int) v.pos]));
                }
        }

        v.pos += srcStep;
        ++i;
    }

    // Un corte previsto mas alla del final del bloque (voz que aun no habia
    // empezado) se aplica al principio del siguiente.
    if (v.active && v.chokeAt >= numSamples)
        v.startRelease (chokeSamples);

    v.delay = 0;
    v.chokeAt = -1;
}

void PatternPlayer::renderVoices (juce::AudioBuffer<float>& output) noexcept
{
    bool previousInUse = false;

    for (auto& v : voices)
    {
        if (! v.active || v.src == nullptr)
            continue;

        renderVoice (v, output);

        if (v.active && previous != nullptr && (v.src == previous->audio.get() || (previous->layers != nullptr && v.src == previous->layers.get())))
            previousInUse = true;
    }

    // Soltar el patron anterior cuando ya no suena nada suyo. No se libera
    // aqui: keepAlive en el hilo de mensajes conserva la ultima referencia.
    if (previous != nullptr && ! previousInUse)
        previous = nullptr;
}

} // namespace bs
