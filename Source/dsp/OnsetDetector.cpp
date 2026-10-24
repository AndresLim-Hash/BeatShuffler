#include "dsp/OnsetDetector.h"
#include <juce_dsp/juce_dsp.h>

namespace bs
{

std::vector<juce::int64> OnsetDetector::detect (const std::vector<float>& mono, double sampleRate, float sensitivity)
{
    const int numSamples = (int) mono.size();

    if (numSamples < 256)
        return {};

    sensitivity = juce::jlimit (0.0f, 1.0f, sensitivity);

    // --- 1. Flujo espectral ---------------------------------------------------
    const int order = sampleRate > 60000.0 ? 11 : 10;
    const int fftSize = 1 << order;
    const int hop = fftSize / 8;
    const int numBins = fftSize / 2 + 1;
    const int maxBin = juce::jmin (numBins - 1, (int) (16000.0 * fftSize / sampleRate));

    juce::dsp::FFT fft (order);
    std::vector<float> window ((size_t) fftSize);
    for (int i = 0; i < fftSize; ++i)
        window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) fftSize);

    std::vector<float> frame ((size_t) fftSize * 2);
    std::vector<float> prev ((size_t) numBins, 0.0f), cur ((size_t) numBins, 0.0f);

    const int numFrames = numSamples / hop + 1;
    const float magScale = 2.0f / (float) fftSize;

    // Flujo por bandas: graves (kick), medios (caja, toms, congas), agudos y
    // brillos (hats, shakers). Cada banda se normaliza por separado, asi un
    // golpe que suena sobre la cola de un crash o de un hat abierto destaca en
    // su banda aunque en el total parezca pequeno.
    const float bandEdgesHz[] = { 30.0f, 200.0f, 2000.0f, 7000.0f, 16000.0f };
    constexpr int numBands = 4;
    int bandEdge[numBands + 1];
    for (int b = 0; b <= numBands; ++b)
        bandEdge[b] = juce::jlimit (1, maxBin + 1, (int) (bandEdgesHz[b] * fftSize / sampleRate));

    std::array<std::vector<float>, numBands> bandFlux;
    for (auto& v : bandFlux)
        v.assign ((size_t) numFrames, 0.0f);

    for (int f = 0; f < numFrames; ++f)
    {
        const int begin = f * hop - fftSize / 2;
        std::fill (frame.begin(), frame.end(), 0.0f);

        for (int i = 0; i < fftSize; ++i)
        {
            const int idx = begin + i;
            if (idx >= 0 && idx < numSamples)
                frame[(size_t) i] = mono[(size_t) idx] * window[(size_t) i];
        }

        fft.performFrequencyOnlyForwardTransform (frame.data(), true);

        for (int k = 0; k < numBins; ++k)
            cur[(size_t) k] = std::log1p (100.0f * frame[(size_t) k] * magScale);

        // Flujo positivo contra el maximo vecino del frame anterior (reduce falsos
        // positivos por vibrato o barridos de tono).
        for (int b = 0; b < numBands; ++b)
        {
            float sum = 0.0f;
            for (int k = bandEdge[b]; k < bandEdge[b + 1]; ++k)
            {
                const float p = juce::jmax (prev[(size_t) k - 1], prev[(size_t) k], prev[(size_t) juce::jmin (k + 1, numBins - 1)]);
                sum += juce::jmax (0.0f, cur[(size_t) k] - p);
            }
            bandFlux[(size_t) b][(size_t) f] = sum;
        }

        std::swap (prev, cur);
    }

    // Normalizar cada banda por su maximo; una banda casi vacia (solo ruido)
    // no se amplifica: su referencia minima es una fraccion del maximo global.
    std::array<float, numBands> bandMax {};
    float globalMax = 0.0f;
    for (int b = 0; b < numBands; ++b)
    {
        bandMax[(size_t) b] = *std::max_element (bandFlux[(size_t) b].begin(), bandFlux[(size_t) b].end());
        globalMax = juce::jmax (globalMax, bandMax[(size_t) b]);
    }

    if (globalMax <= 0.0f)
        return {};

    std::vector<float> flux ((size_t) numFrames, 0.0f);
    for (int b = 0; b < numBands; ++b)
    {
        const float ref = juce::jmax (bandMax[(size_t) b], 0.15f * globalMax);
        for (int f = 0; f < numFrames; ++f)
            flux[(size_t) f] = juce::jmax (flux[(size_t) f], bandFlux[(size_t) b][(size_t) f] / ref);
    }

    // --- 2. Envolvente RMS en bloques cortos ---------------------------------
    const int envBlock = juce::jmax (16, (int) std::round (sampleRate / 1500.0));
    const int numEnv = numSamples / envBlock + 1;
    std::vector<float> env ((size_t) numEnv, 0.0f);
    // Envolvente de la derivada: atenua mucho los graves sostenidos (colas de
    // kick o de bajo) y marca con precision donde empieza cada transitorio.
    std::vector<float> diffEnv ((size_t) numEnv, 0.0f);

    for (int b = 0; b < numEnv; ++b)
    {
        const int s0 = b * envBlock;
        const int s1 = juce::jmin (numSamples, s0 + envBlock);
        double acc = 0.0, dacc = 0.0;
        for (int i = s0; i < s1; ++i)
        {
            const float s = mono[(size_t) i];
            const float d = s - (i > 0 ? mono[(size_t) i - 1] : 0.0f);
            acc += (double) s * s;
            dacc += (double) d * d;
        }
        env[(size_t) b] = s1 > s0 ? (float) std::sqrt (acc / (s1 - s0)) : 0.0f;
        diffEnv[(size_t) b] = s1 > s0 ? (float) std::sqrt (dacc / (s1 - s0)) : 0.0f;
    }

    const float silenceGate = juce::Decibels::decibelsToGain (-60.0f);

    // --- 3. Umbral adaptativo y seleccion de picos ---------------------------
    const float delta = 0.02f + (1.0f - sensitivity) * 0.13f;
    const float mult  = 1.2f + (1.0f - sensitivity) * 0.6f;
    const int meanRadius = juce::jmax (2, (int) std::round (0.06 * sampleRate / hop));
    // Separacion minima entre candidatos (las rafagas de palmas se unen despues).
    const double minGapSec = 0.03 - 0.01 * sensitivity;
    const int minGapFrames = juce::jmax (1, (int) std::round (minGapSec * sampleRate / hop));
    const int minGapSamples = (int) (minGapSec * sampleRate);

    struct Candidate { juce::int64 position; float peak; };
    std::vector<Candidate> candidates;
    int lastPeakFrame = -minGapFrames - 1;

    for (int f = 0; f < numFrames; ++f)
    {
        const float v = flux[(size_t) f];

        bool isPeak = true;
        for (int j = juce::jmax (0, f - 2); j <= juce::jmin (numFrames - 1, f + 2) && isPeak; ++j)
            if (j != f && (j < f ? flux[(size_t) j] >= v : flux[(size_t) j] > v))
                isPeak = false;

        if (! isPeak || f - lastPeakFrame < minGapFrames)
            continue;

        double mean = 0.0;
        const int m0 = juce::jmax (0, f - meanRadius), m1 = juce::jmin (numFrames - 1, f + meanRadius);
        for (int j = m0; j <= m1; ++j)
            mean += flux[(size_t) j];
        mean /= (m1 - m0 + 1);

        if (v < delta + mult * (float) mean)
            continue;

        // --- 4. Afinado en el tiempo -----------------------------------------
        const int centre = f * hop;
        const int lowerLimit = candidates.empty() ? 0 : (int) candidates.back().position + minGapSamples;
        const int searchStart = juce::jmax (lowerLimit, centre - fftSize / 2);
        const int searchEnd   = juce::jmin (numSamples - 1, centre + fftSize / 2);

        if (searchEnd <= searchStart)
            continue;

        const int b0 = searchStart / envBlock;
        const int b1 = juce::jmin (numEnv - 1, searchEnd / envBlock);

        float maxEnv = 0.0f;
        for (int b = b0; b <= b1; ++b)
            maxEnv = juce::jmax (maxEnv, env[(size_t) b]);

        if (maxEnv < silenceGate)
            continue;

        // Afinado: pico del transitorio y vuelta atras hasta donde empieza a
        // subir, medido sobre el "valle" previo para no confundir la cola del
        // golpe anterior con el ataque. Se usa la envolvente donde el golpe
        // destaca mas: la de la derivada para sonidos brillantes sobre una cola
        // grave (hat tras kick) y la normal para graves sobre una cola
        // brillante (kick tras hat).
        struct Refinement { int startBlock; float rise; };

        auto refine = [&] (const std::vector<float>& e)
        {
            float maxE = 0.0f;
            for (int b = b0; b <= b1; ++b)
                maxE = juce::jmax (maxE, e[(size_t) b]);

            int peakBlock = b0;
            while (peakBlock < b1 && e[(size_t) peakBlock] < 0.7f * maxE)
                ++peakBlock;

            float valley = e[(size_t) peakBlock];
            for (int b = b0; b <= peakBlock; ++b)
                valley = juce::jmin (valley, e[(size_t) b]);

            const float startThreshold = valley + 0.15f * (e[(size_t) peakBlock] - valley);

            int startBlock = peakBlock;
            while (startBlock > b0 && e[(size_t) startBlock - 1] > startThreshold
                                   && e[(size_t) startBlock - 1] <= e[(size_t) startBlock])
                --startBlock;

            return Refinement { startBlock, e[(size_t) peakBlock] / juce::jmax (1.0e-9f, valley) };
        };

        const auto byLevel = refine (env);
        const auto byDiff = refine (diffEnv);
        const int startBlock = byDiff.rise >= byLevel.rise ? byDiff.startBlock : byLevel.startBlock;

        // 1 ms antes del ataque: ahi cae el fundido de entrada anti-clic.
        const int preRoll = (int) (0.001 * sampleRate);
        const auto onset = (juce::int64) juce::jmax (lowerLimit, startBlock * envBlock - preRoll);

        if (! candidates.empty() && onset - candidates.back().position < minGapSamples)
            continue;

        candidates.push_back ({ onset, maxEnv });
        lastPeakFrame = f;
    }

    // --- 5. Unir rafagas de un mismo golpe -----------------------------------
    // Palmas y flams: una repeticion muy cercana (35 ms con sensibilidad media)
    // pertenece al golpe anterior, salvo que suene muchisimo mas fuerte (un
    // acento tras una nota fantasma). La ultima rafaga de una palma suele ser
    // la mas fuerte, por eso el margen es amplio.
    std::vector<juce::int64> onsets;
    float lastPeak = 0.0f;
    const auto mergeWindow = (juce::int64) ((0.045 - 0.02 * sensitivity) * sampleRate);

    for (const auto& c : candidates)
    {
        if (! onsets.empty() && c.position - onsets.back() < mergeWindow && c.peak < lastPeak * 2.5f)
        {
            lastPeak = juce::jmax (lastPeak, c.peak);
            continue;
        }

        onsets.push_back (c.position);
        lastPeak = c.peak;
    }

    return onsets;
}

} // namespace bs
