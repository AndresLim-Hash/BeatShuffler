#include "dsp/CoincidenceRepair.h"
#include "dsp/Cancellation.h"
#include <cmath>

namespace bs
{
namespace CoincidenceRepair
{

namespace
{
    using Buffer = juce::AudioBuffer<float>;
    constexpr double frameSeconds = 0.002;

    /** Envolvente en una banda, cada 2 ms. */
    struct Envelope
    {
        std::vector<float> value;
        int hop = 1;
        float peak = 0.0f;

        float at (juce::int64 sample) const
        {
            const auto f = sample / hop;
            return f >= 0 && f < (juce::int64) value.size() ? value[(size_t) f] : 0.0f;
        }

        float maxIn (juce::int64 from, juce::int64 to) const
        {
            float best = 0.0f;
            for (auto s = from; s < to; s += hop)
                best = juce::jmax (best, at (s));
            return best;
        }
    };

    Envelope envelopeOf (const std::vector<const Buffer*>& sources, double sr, double lowHz, double highHz)
    {
        Cancellation::check();
        Envelope e;
        e.hop = juce::jmax (1, (int) (frameSeconds * sr));
        const int n = sources.front()->getNumSamples();
        e.value.assign ((size_t) (n / e.hop + 1), 0.0f);

        const float hp = (float) std::exp (-juce::MathConstants<double>::twoPi * lowHz / sr);
        const float lp = 1.0f - (float) std::exp (-juce::MathConstants<double>::twoPi * highHz / sr);
        float low1 = 0.0f, low2 = 0.0f, top = 0.0f;
        const int numChannels = sources.front()->getNumChannels();

        for (int i = 0; i < n; ++i)
        {
            float x = 0.0f;
            for (const auto* b : sources)
                for (int ch = 0; ch < numChannels; ++ch)
                    x += b->getSample (juce::jmin (ch, b->getNumChannels() - 1), i);
            x /= (float) numChannels;

            low1 = hp * low1 + (1.0f - hp) * x;
            const float a = x - low1;
            low2 = hp * low2 + (1.0f - hp) * a;
            const float b = a - low2;
            top += lp * (b - top);

            auto& v = e.value[(size_t) (i / e.hop)];
            v = juce::jmax (v, std::abs (top));
        }

        for (float v : e.value)
            e.peak = juce::jmax (e.peak, v);
        return e;
    }

    /** Ataques: sube 8 dB y llega a -30 dB del golpe mas fuerte. En graves hay que mirar un ciclo entero
        (holdSeconds): cada semiciclo del kick pareceria un golpe. */
    std::vector<juce::int64> onsetsOf (const Envelope& e, double holdSeconds = 0.006)
    {
        const int hold = juce::jmax (1, (int) (holdSeconds / frameSeconds));
        std::vector<float> held (e.value.size(), 0.0f);
        for (int f = 0; f < (int) e.value.size(); ++f)
            for (int k = juce::jmax (0, f - hold + 1); k <= f; ++k)
                held[(size_t) f] = juce::jmax (held[(size_t) f], e.value[(size_t) k]);

        std::vector<juce::int64> out;
        const int gap = juce::jmax ((int) (0.03 / frameSeconds), 3 * hold);
        int last = -gap;
        for (int f = hold; f < (int) held.size(); ++f)
            if (held[(size_t) f] > 0.03f * e.peak && held[(size_t) f] > 2.5f * held[(size_t) f - hold] && f - last > gap)
            {
                out.push_back ((juce::int64) f * e.hop);
                last = f;
            }
        return out;
    }

    bool anyNear (const std::vector<juce::int64>& list, juce::int64 at, juce::int64 distance)
    {
        const auto it = std::lower_bound (list.begin(), list.end(), at - distance);
        return it != list.end() && *it <= at + distance;
    }

    struct Clean { juce::int64 at; juce::int64 length; float level; };

    const Clean* cleanNear (const std::vector<Clean>& list, juce::int64 at, juce::int64 distance)
    {
        for (const auto& c : list)
            if (std::abs (c.at - at) <= distance)
                return &c;
        return nullptr;
    }

    /** Sustituye el golpe por el limpio si es el mismo sonido (una caja de ritmos repite su sample): en la
        suma de las dos pistas se encuentra entero, y sobre 'host' se resta sin dejar rastro. Con golpes
        distintos (bateria tocada) restar anadiria ruido en vez de quitarlo: no se toca el audio.
        Lo que se suma a una pista se resta de la otra. Devuelve si lo ha sustituido. */
    bool replaceHit (Buffer& target, Buffer& host, juce::int64 at, juce::int64 length, const Buffer& source, const Clean& clean, double sr)
    {
        const auto lead = (juce::int64) (0.002 * sr);
        const int n = target.getNumSamples();
        const int span = (int) (length + lead);
        const int reach = (int) (0.002 * sr);
        const int numChannels = target.getNumChannels();

        const auto mixAt = [&] (int ch, juce::int64 i)
        {
            return i >= 0 && i < n ? target.getSample (ch, (int) i) + host.getSample (juce::jmin (ch, host.getNumChannels() - 1), (int) i) : 0.0f;
        };
        const auto hitAt = [&] (int ch, juce::int64 i)
        {
            return i >= 0 && i < source.getNumSamples() ? source.getSample (juce::jmin (ch, source.getNumChannels() - 1), (int) i) : 0.0f;
        };

        // Primera diferencia: quita casi todo lo grave, que aqui es el otro instrumento
        double bestCorrelation = 0.0, bestGain = 0.0;
        int bestLag = 0;
        for (int lag = -reach; lag <= reach; ++lag)
        {
            Cancellation::check();
            double cross = 0.0, hitEnergy = 0.0, mixEnergy = 0.0;
            for (int ch = 0; ch < numChannels; ++ch)
                for (int i = 1; i < span; ++i)
                {
                    const auto p = at - lead + i + lag;
                    const auto q = clean.at - lead + i;
                    const double x = (double) mixAt (ch, p) - mixAt (ch, p - 1);
                    const double y = (double) hitAt (ch, q) - hitAt (ch, q - 1);
                    cross += x * y;
                    hitEnergy += y * y;
                    mixEnergy += x * x;
                }
            const double correlation = cross / std::sqrt (hitEnergy * mixEnergy + 1.0e-20);
            if (correlation > bestCorrelation)
            {
                bestCorrelation = correlation;
                bestLag = lag;
                bestGain = cross / (hitEnergy + 1.0e-20);
            }
        }

        // Con otro sonido encima la correlacion nunca es 1: lo que manda es que el golpe explique lo suyo
        if (bestCorrelation < 0.35 || bestGain < 0.3 || bestGain > 2.0)
            return false;

        const int fadeIn = juce::jmax (1, (int) (0.001 * sr)), fadeOut = juce::jmax (1, (int) (0.01 * sr));
        for (int ch = 0; ch < numChannels; ++ch)
        {
            float* tw = target.getWritePointer (ch);
            float* hw = host.getWritePointer (juce::jmin (ch, host.getNumChannels() - 1));
            for (int i = 0; i < span; ++i)
            {
                const auto p = at - lead + i + bestLag;
                if (p < 0 || p >= n)
                    continue;
                const float edge = juce::jmin (1.0f, (float) (i + 1) / (float) fadeIn, (float) (span - i) / (float) fadeOut);
                const float delta = edge * ((float) bestGain * hitAt (ch, clean.at - lead + i) - tw[p]);
                tw[p] += delta;
                hw[p] -= delta;
            }
        }
        return true;
    }

    /** Busca y arregla los golpes de 'target' escondidos en 'host'. */
    void repairPair (Buffer& target, Buffer& host, int targetStem, double lowHz, double highHz, double hostLow, double hostHigh,
                     const std::vector<juce::int64>& busy, const std::vector<juce::int64>* heard, double sr, double barSamples, std::vector<Hit>* found)
    {
        const auto samples = [sr] (double ms) { return (juce::int64) (ms * 0.001 * sr); };
        const auto targetEnv = envelopeOf ({ &target }, sr, lowHz, highHz);
        if (targetEnv.peak <= 0.0f)
            return;

        const auto targetHits = onsetsOf (targetEnv);
        const auto hostHits = onsetsOf (envelopeOf ({ &host }, sr, hostLow, hostHigh), hostLow < 100.0 ? 0.024 : 0.006);
        const auto mixedEnv = envelopeOf ({ &target, &host }, sr, lowHz, highHz);

        // Golpes limpios: nada mas suena cerca
        std::vector<Clean> clean;
        for (size_t i = 0; i < targetHits.size(); ++i)
        {
            const auto at = targetHits[i];
            if (anyNear (busy, at, samples (40.0)))
                continue;
            const auto next = i + 1 < targetHits.size() ? targetHits[i + 1] : at + samples (150.0);
            clean.push_back ({ at, juce::jmin (next - at - samples (3.0), samples (150.0)), targetEnv.maxIn (at, at + samples (15.0)) });
        }
        if (clean.size() < 3)
            return;

        // El pulso de ese instrumento
        std::vector<juce::int64> gaps;
        for (size_t i = 1; i < targetHits.size(); ++i)
            gaps.push_back (targetHits[i] - targetHits[i - 1]);
        std::nth_element (gaps.begin(), gaps.begin() + (std::ptrdiff_t) (gaps.size() / 2), gaps.end());
        const auto pulse = gaps[gaps.size() / 2];
        const auto near = samples (15.0);

        // El de fuerza media
        const auto typical = [&]
        {
            auto sorted = clean;
            std::nth_element (sorted.begin(), sorted.begin() + (std::ptrdiff_t) (sorted.size() / 2), sorted.end(),
                              [] (const Clean& a, const Clean& b) { return a.level < b.level; });
            return sorted[sorted.size() / 2];
        }();

        const Buffer source (target);    // los golpes limpios, sin lo que se va moviendo

        for (const auto at : hostHits)
        {
            const float already = targetEnv.maxIn (at - samples (5.0), at + samples (15.0));

            // Lo que deberia sonar ahi: primero ese sitio en otros compases, luego los vecinos del
            // mismo lado del pulso (el acento de las corcheas no es el de las negras)
            std::vector<const Clean*> sameSpot;
            if (barSamples > 0.0)
                for (int k = -4; k <= 4; ++k)
                    if (k != 0)
                        if (const auto* c = cleanNear (clean, at + (juce::int64) std::llround (k * barSamples), near))
                            sameSpot.push_back (c);

            const auto* twoBefore = cleanNear (clean, at - 2 * pulse, near);
            const auto* twoAfter = cleanNear (clean, at + 2 * pulse, near);
            const auto* oneBefore = cleanNear (clean, at - pulse, near);
            const auto* oneAfter = cleanNear (clean, at + pulse, near);

            std::vector<const Clean*> context = sameSpot;
            if (context.empty())
                for (const auto* c : { twoBefore, twoAfter })
                    if (c != nullptr) context.push_back (c);
            if (context.empty())
                for (const auto* c : { oneBefore, oneAfter })
                    if (c != nullptr) context.push_back (c);

            // El ritmo tiene que pedirlo (el pulso sigue a los dos lados o ese sitio suena en otros compases)
            // o el segundo oido tiene que oirlo. Si el ritmo no dice con que fuerza, la habitual en la grabacion
            const bool isHeard = heard != nullptr && anyNear (*heard, at, samples (30.0));
            const bool expected = isHeard || ! sameSpot.empty() || ((oneBefore != nullptr || twoBefore != nullptr) && (oneAfter != nullptr || twoAfter != nullptr));
            if (isHeard && context.empty())
                context.push_back (&typical);
            if (! expected || context.empty())
                continue;

            float wanted = 0.0f;
            for (const auto* c : context)
                wanted += c->level / (float) context.size();

            // En esa banda no suena nada: ahi no hay golpe
            if (mixedEnv.maxIn (at, at + samples (20.0)) < 0.6f * wanted)
                continue;

            // La pista ya lo tiene casi entero: solo falta que el analisis cree el golpe
            if (already >= 0.95f * wanted)
            {
                if (found != nullptr)
                    found->push_back ({ at, targetStem, wanted });
                continue;
            }

            // El golpe limpio con ese acento; a igualdad, el mismo sitio del compas
            const Clean* best = nullptr;
            float bestCost = 1.0e9f;
            for (const auto& c : clean)
            {
                float cost = std::abs (std::log ((c.level + 1.0e-9f) / (wanted + 1.0e-9f)));
                if (std::find (sameSpot.begin(), sameSpot.end(), &c) != sameSpot.end())
                    cost -= 0.25f;
                if (c.length < samples (30.0))
                    cost += 1.0f;
                if (cost < bestCost)
                {
                    bestCost = cost;
                    best = &c;
                }
            }
            if (best == nullptr)
                continue;

            auto length = juce::jmin (best->length, samples (150.0));
            if (const auto next = std::upper_bound (targetHits.begin(), targetHits.end(), at + samples (15.0)); next != targetHits.end())
                length = juce::jmin (length, *next - at - samples (2.0));
            if (length < samples (15.0))
                continue;

            const bool replaced = replaceHit (target, host, at, length, source, *best, sr);
            if (found != nullptr)
            {
                // Sin sustituir y con la pista floja, el golpe del carril suena con el limpio
                const bool weak = ! replaced && already < 0.7f * wanted;
                found->push_back ({ at, targetStem, wanted, weak ? best->at : -1, weak ? best->length : 0 });
            }
        }
    }
}

StemSeparator::Stems repaired (const StemSeparator::Stems& in, double sr, double bpm, double quartersPerBar, std::vector<Hit>* found, const Heard* heard)
{
    auto out = in;
    using S = StemSeparator;

    if (in[S::Kick] == nullptr || in[S::Snare] == nullptr || in[S::HiHat] == nullptr)
        return out;

    for (const int s : { (int) S::Kick, (int) S::Snare, (int) S::HiHat })
        out[(size_t) s] = std::make_shared<Buffer> (*in[(size_t) s]);

    auto& kick = *out[S::Kick];
    auto& snare = *out[S::Snare];
    auto& hat = *out[S::HiHat];
    const double barSamples = bpm > 0.0 ? 60.0 / bpm * quartersPerBar * sr : 0.0;

    const auto kicks = onsetsOf (envelopeOf ({ &kick }, sr, 20.0, 200.0), 0.024);
    const auto snares = onsetsOf (envelopeOf ({ &snare }, sr, 150.0, 5000.0));
    std::vector<juce::int64> kickAndSnare = kicks;
    kickAndSnare.insert (kickAndSnare.end(), snares.begin(), snares.end());
    std::sort (kickAndSnare.begin(), kickAndSnare.end());

    const auto* snaresHeard = heard != nullptr ? &heard->snares : nullptr;
    const auto* hatsHeard = heard != nullptr ? &heard->hats : nullptr;
    repairPair (snare, kick, S::Snare, 1200.0, 5000.0, 20.0, 200.0, kicks, snaresHeard, sr, barSamples, found);
    repairPair (hat, snare, S::HiHat, 6000.0, 16000.0, 150.0, 5000.0, kickAndSnare, hatsHeard, sr, barSamples, found);
    repairPair (hat, kick, S::HiHat, 6000.0, 16000.0, 20.0, 200.0, kickAndSnare, hatsHeard, sr, barSamples, found);
    return out;
}

} // namespace CoincidenceRepair
} // namespace bs
