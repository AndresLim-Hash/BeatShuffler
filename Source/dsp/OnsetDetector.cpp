#include "dsp/OnsetDetector.h"
#include "dsp/Cancellation.h"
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
        Cancellation::check();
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

    // Banda aguda por separado (hats, shakers): el umbral general usa la media local
    // del flujo y, en una linea de hats a semicorcheas, los golpes fuertes vecinos la
    // suben tanto que los suaves quedan por debajo. Aqui se compara con la mediana
    // local (que no se deja arrastrar por los vecinos fuertes), con su propia escala.
    // Medido con BeatShufflerAudit ("hats"): el detector solo veia el 35 % de los hats
    // de -18 a -27 dB y el 6 % de los de -27 a -36 dB.
    const auto& high = bandFlux[(size_t) numBands - 1];
    // Escala: un pico tipico de la banda (percentil 80 de sus picos), no el mayor: el
    // agudo de una caja o un crash muy fuerte aplastaria los hats suaves.
    float highRef = 0.15f * globalMax;
    {
        std::vector<float> peaks;
        for (int f = 1; f + 1 < numFrames; ++f)
            if (high[(size_t) f] > high[(size_t) f - 1] && high[(size_t) f] >= high[(size_t) f + 1] && high[(size_t) f] > 0.0f)
                peaks.push_back (high[(size_t) f]);
        if (peaks.size() >= 4)
        {
            const auto q = peaks.begin() + (std::ptrdiff_t) (0.8 * (double) (peaks.size() - 1));
            std::nth_element (peaks.begin(), q, peaks.end());
            highRef = juce::jmax (highRef, *q);
        }
    }
    const float highDelta = 0.03f + (1.0f - sensitivity) * 0.12f;
    const float highMult = 1.4f + (1.0f - sensitivity) * 0.6f;
    std::vector<float> around;

    // Senal por encima de 6 kHz (para comprobar que un golpe agudo trae energia nueva).
    std::vector<float> highPassed = mono;
    for (int pass = 0; pass < 2; ++pass)
    {
        juce::IIRFilter hp;
        hp.setCoefficients (juce::IIRCoefficients::makeHighPass (sampleRate, 6000.0, 0.7071));
        hp.processSamples (highPassed.data(), numSamples);
    }
    const double highContrast = 2.0 - 0.8 * sensitivity;   // de +3 dB a +0,8 dB (con la red y la perilla en el centro, +1,6 dB)

    auto peakIn = [&] (const std::vector<float>& x, int f)
    {
        for (int j = juce::jmax (0, f - 2); j <= juce::jmin (numFrames - 1, f + 2); ++j)
            if (j != f && (j < f ? x[(size_t) j] >= x[(size_t) f] : x[(size_t) j] > x[(size_t) f]))
                return false;
        return true;
    };

    // Picos que pasan el umbral general (con todas las bandas).
    std::vector<bool> general ((size_t) numFrames, false);
    for (int f = 0; f < numFrames; ++f)
        if (peakIn (flux, f))
        {
            double mean = 0.0;
            const int m0 = juce::jmax (0, f - meanRadius), m1 = juce::jmin (numFrames - 1, f + meanRadius);
            for (int j = m0; j <= m1; ++j)
                mean += flux[(size_t) j];
            mean /= (m1 - m0 + 1);
            general[(size_t) f] = flux[(size_t) f] >= delta + mult * (float) mean;
        }

    for (int f = 0; f < numFrames; ++f)
    {
        if (f - lastPeakFrame < minGapFrames)
            continue;

        bool accepted = general[(size_t) f], onlyHigh = false;
        int nextGeneral = -1;   // golpe claro poco despues de un pico solo agudo
        if (! accepted && peakIn (high, f))
        {
            around.clear();
            for (int j = juce::jmax (0, f - meanRadius); j <= juce::jmin (numFrames - 1, f + meanRadius); ++j)
                if (std::abs (j - f) > 2)
                    around.push_back (high[(size_t) j] / highRef);
            if (! around.empty())
            {
                std::nth_element (around.begin(), around.begin() + (std::ptrdiff_t) (around.size() / 2), around.end());
                accepted = high[(size_t) f] / highRef >= highDelta + highMult * around[around.size() / 2];
                onlyHigh = accepted;
            }
            for (int j = f + 1; onlyHigh && nextGeneral < 0 && j <= juce::jmin (numFrames - 1, f + minGapFrames); ++j)
                if (general[(size_t) j])
                    nextGeneral = j;
        }

        if (! accepted)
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

        // Un golpe que solo se ve en la banda aguda tiene que traer agudos nuevos: el
        // chisporroteo de un plato o el bordon de una caja que se apagan tambien mueven
        // el flujo agudo, pero sin sumar energia (despues <= antes).
        if (onlyHigh)
        {
            const auto win = (juce::int64) (0.008 * sampleRate);
            double after = 0.0, before = 0.0;
            for (auto j = onset; j < juce::jmin ((juce::int64) numSamples, onset + win); ++j)
                after += (double) highPassed[(size_t) j] * highPassed[(size_t) j];
            for (auto j = juce::jmax ((juce::int64) 0, onset - win - (juce::int64) preRoll); j < onset - preRoll; ++j)
                before += (double) highPassed[(size_t) j] * highPassed[(size_t) j];
            if (after < highContrast * before)
                continue;

            // Con un golpe claro justo despues, el pico agudo solo vale si es su principio
            // (el clic de un kick, a pocos ms). Mas lejos ocuparia la separacion minima y el
            // golpe de verdad se perderia (BeatShufflerBench: cajas recortadas 23 ms antes).
            if (nextGeneral >= 0 && (juce::int64) nextGeneral * hop - onset > (juce::int64) (0.010 * sampleRate))
                continue;
        }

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
