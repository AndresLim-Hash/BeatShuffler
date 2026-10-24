#include "dsp/DrumAnalyzer.h"
#include "dsp/OnsetDetector.h"
#include "dsp/HitClassifier.h"
#include "dsp/UserLearning.h"
#include "dsp/StemSeparator.h"
#include "dsp/LayerSeparator.h"
#include "dsp/ReferenceLibrary.h"
#include <numeric>
#include <set>

namespace bs
{

juce::String getSeparationName (SeparationMode m)
{
    switch (m)
    {
        case SeparationMode::Off:   return "NO";
        case SeparationMode::Fast:  return "FAST";
        case SeparationMode::HQ:    return "HQ";
        case SeparationMode::Count: break;
    }
    return {};
}

namespace
{
    /** Distancia entre dos golpes: diferencia media de su perfil espectral (dB)
        y de su caida. Dos golpes del mismo sample quedan muy cerca. */
    float timbreDistance (const HitFeatures& a, const HitFeatures& b)
    {
        double sum = 0.0;
        int count = 0;

        for (int i = 0; i < HitFeatures::numProfileBands; ++i)
        {
            const float pa = juce::jmax (-40.0f, a.profile[(size_t) i]);
            const float pb = juce::jmax (-40.0f, b.profile[(size_t) i]);

            if (pa > -40.0f || pb > -40.0f)
            {
                sum += std::abs (pa - pb);
                ++count;
            }
        }

        const float spectral = count > 0 ? (float) (sum / count) : 0.0f;
        const float decay = 6.0f * std::abs (std::log2 (juce::jmax (0.01f, a.decaySec) / juce::jmax (0.01f, b.decaySec)));
        return spectral + decay;
    }

    struct Cluster
    {
        std::vector<int> members;
        HitFeatures centroid;   // rasgos del primer golpe (el mas fuerte): referencia del grupo
    };

    /** Agrupa golpes parecidos, empezando por los mas fuertes (los mas limpios). */
    std::vector<Cluster> clusterHits (const std::vector<HitFeatures>& features)
    {
        constexpr float maxDistance = 6.0f;

        std::vector<int> order (features.size());
        std::iota (order.begin(), order.end(), 0);
        std::sort (order.begin(), order.end(), [&] (int a, int b) { return features[(size_t) a].peak > features[(size_t) b].peak; });

        std::vector<Cluster> clusters;

        for (int i : order)
        {
            int best = -1;
            float bestDistance = maxDistance;

            for (int c = 0; c < (int) clusters.size(); ++c)
            {
                const float d = timbreDistance (features[(size_t) i], clusters[(size_t) c].centroid);
                if (d < bestDistance)
                {
                    bestDistance = d;
                    best = c;
                }
            }

            if (best >= 0)
                clusters[(size_t) best].members.push_back (i);
            else
                clusters.push_back ({ { i }, features[(size_t) i] });
        }

        return clusters;
    }

    /** Pistas ritmicas de un grupo: donde caen sus golpes dentro del compas. */
    struct RhythmProfile
    {
        float backbeat = 0.0f;   // tiempos 2 y 4
        float downbeat = 0.0f;   // tiempos 1 y 3
        float offbeat = 0.0f;    // contratiempos de corchea
    };

    RhythmProfile rhythmOf (const std::vector<int>& members, const std::vector<Slice>& slices, const Recording& rec)
    {
        RhythmProfile r;
        const double beat = 4.0 / juce::jmax (1, rec.denominator);
        const double qpb = rec.quartersPerBar();

        for (int i : members)
        {
            const double q = rec.sampleToQuarter (slices[(size_t) i].start) + 0.001 * rec.sampleRate / rec.samplesPerQuarter();
            const double inBar = std::fmod (q, qpb);
            const double beats = inBar / beat;
            const double nearest = std::round (beats);
            const double tolerance = 0.06;

            if (std::abs (beats - nearest) < tolerance)
            {
                const int idx = (int) nearest % juce::jmax (1, rec.numerator);
                if (idx % 2 == 1) r.backbeat += 1.0f;
                else              r.downbeat += 1.0f;
            }
            else if (std::abs (beats - std::floor (beats) - 0.5) < tolerance)
            {
                r.offbeat += 1.0f;
            }
        }

        const float n = (float) juce::jmax ((size_t) 1, members.size());
        r.backbeat /= n;
        r.downbeat /= n;
        r.offbeat /= n;
        return r;
    }

    /** Cuando suenan varios a la vez, el que da nombre al golpe (el de mas peso ritmico). */
    int dominance (DrumClass c)
    {
        switch (c)
        {
            case DrumClass::Kick:      return 10;
            case DrumClass::Snare:     return 9;
            case DrumClass::Clap:      return 8;
            case DrumClass::Tom:       return 7;
            case DrumClass::Rim:       return 6;
            case DrumClass::Conga:
            case DrumClass::Bongo:     return 5;
            case DrumClass::Cowbell:   return 4;
            case DrumClass::OpenHat:   return 3;
            case DrumClass::Crash:     return 3;
            case DrumClass::Ride:      return 2;
            default:                   return 1;
        }
    }

    /** Decision con probabilidades de la red: entre los tipos que suenan
        (probabilidad >= 0,5) gana el de mas peso ritmico; si ninguno llega, el mas probable. */
    Classification decideNeural (const NeuralClassifier::Scores& p)
    {
        Classification result;
        result.scores = p;
        int best = -1;
        for (int c = 0; c < numDrumClasses; ++c)
            if (p[(size_t) c] >= 0.5f && (best < 0 || dominance ((DrumClass) c) > dominance ((DrumClass) best)))
                best = c;

        if (best < 0)
            best = (int) std::distance (p.begin(), std::max_element (p.begin(), p.end()));

        result.cls = (DrumClass) best;
        result.confidence = juce::jlimit (0.0f, 1.0f, p[(size_t) best]);
        return result;
    }

    /** Pista de LarsNet que recoge cada tipo (o -1 si ninguna lo representa bien). */
    int stemOf (DrumClass c)
    {
        switch (c)
        {
            case DrumClass::Kick:      return StemSeparator::Kick;
            case DrumClass::Snare:
            case DrumClass::Clap:
            case DrumClass::Rim:       return StemSeparator::Snare;
            case DrumClass::Tom:       return StemSeparator::Toms;
            case DrumClass::ClosedHat:
            case DrumClass::OpenHat:
            case DrumClass::Shaker:    return StemSeparator::HiHat;
            case DrumClass::Ride:
            case DrumClass::Crash:     return StemSeparator::Cymbals;
            default:                   return -1;
        }
    }

    /** Dos tipos de la misma familia no se separan entre si (no tendria sentido). */
    bool sameFamily (DrumClass a, DrumClass b)
    {
        auto family = [] (DrumClass c)
        {
            switch (c)
            {
                case DrumClass::ClosedHat: case DrumClass::OpenHat: case DrumClass::Shaker: return 1;
                case DrumClass::Ride: case DrumClass::Crash: return 2;
                case DrumClass::Conga: case DrumClass::Bongo: return 3;
                case DrumClass::Snare: case DrumClass::Clap: case DrumClass::Rim: return 4;
                default: return 100 + (int) c;
            }
        };
        return family (a) == family (b);
    }

    float peakOf (const juce::AudioBuffer<float>& b, int start, int length)
    {
        float p = 0.0f;
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            p = juce::jmax (p, b.getMagnitude (ch, start, juce::jmin (length, b.getNumSamples() - start)));
        return p;
    }
}

AnalysisResult DrumAnalyzer::analyze (const Recording& recording, const AnalysisOptions& options)
{
    AnalysisResult result;
    if (! recording.isValid())
        return result;

    auto report = [&] (float p, const juce::String& what)
    {
        if (options.progress && ! options.progress (p, what))
        {
            result.cancelled = true;
            return false;
        }
        return true;
    };

    const auto& audio = *recording.audio;
    const int numSamples = audio.getNumSamples();
    const int numChannels = audio.getNumChannels();

    std::vector<float> mono ((size_t) numSamples, 0.0f);
    for (int ch = 0; ch < numChannels; ++ch)
    {
        const float* src = audio.getReadPointer (ch);
        for (int i = 0; i < numSamples; ++i)
            mono[(size_t) i] += src[i] / (float) numChannels;
    }

    if (! report (0.02f, "Detectando golpes"))
        return result;

    const auto& model = options.model != nullptr ? *options.model : NeuralClassifier::builtIn();
    const bool neural = options.neural && model.isValid();
    const float detectorSensitivity = neural && options.boostDetection ? juce::jmin (1.0f, options.sensitivity + 0.2f) : options.sensitivity;
    const auto onsets = OnsetDetector::detect (mono, recording.sampleRate, detectorSensitivity);

    // --- 0. Pistas de LarsNet (modo HQ) -------------------------------------------
    StemSeparator::Stems stems;
    bool haveStems = false;
    auto separation = options.separation;

    if (separation == SeparationMode::HQ)
    {
        if (! StemSeparator::isModelAvailable())
        {
            result.note = "Modelo HQ no encontrado: se uso FAST";
            separation = SeparationMode::Fast;
        }
        else
        {
            juce::String error;
            haveStems = StemSeparator::separate (audio, recording.sampleRate, stems,
                                                 [&] (float p) { return report (0.05f + 0.8f * p, "Separando (HQ)"); }, &error);
            if (result.cancelled)
                return result;
            if (! haveStems)
            {
                result.note = "HQ fallo (" + error + "): se uso FAST";
                separation = SeparationMode::Fast;
            }
        }
    }

    if (! report (0.86f, "Clasificando"))
        return result;

    // --- 1. Rasgos y probabilidades de cada golpe ----------------------------------
    HitClassifier classifier (recording.sampleRate);

    std::vector<Slice> slices;
    std::vector<HitFeatures> features;
    std::vector<NeuralClassifier::Scores> scores;
    slices.reserve (onsets.size());

    std::vector<NeuralClassifier::Output> outputs;
    std::vector<juce::int64> since;
    const auto& references = ReferenceLibrary::get();

    // Rasgos, salida de la red y puntuaciones de un trozo.
    auto score = [&] (const Slice& s, juce::int64 sincePrevious, HitFeatures& f, NeuralClassifier::Output& out, NeuralClassifier::Scores& sc)
    {
        f = classifier.extract (mono, s.start, s.length, sincePrevious);
        sc = classifier.classify (f).scores;
        if (! neural)
            return;

        out = NeuralClassifier::analyse (model, f);
        sc = NeuralClassifier::fuse (out.classes, sc, model.ruleWeight);

        // Los samples mas parecidos de la biblioteca votan (si el entrenamiento
        // demostro que mejora el acierto).
        if (model.knnWeight > 0.0f && references.isLoaded())
        {
            const auto v = references.vote (out.embedding);
            for (size_t c = 0; c < sc.size(); ++c)
                sc[c] = (1.0f - model.knnWeight) * sc[c] + model.knnWeight * v[c];
        }

        // Con las pistas de LarsNet: el kick y los toms se separan muy bien, asi que
        // su parte de energia al inicio del golpe confirma o descarta esos tipos
        // (una caja con bordon no deja energia en la pista del kick).
        if (haveStems)
        {
            const int a = (int) s.start, len = (int) juce::jmin (s.length, (juce::int64) (0.04 * recording.sampleRate));
            std::array<double, StemSeparator::NumStems> e {};
            double total = 1.0e-12;
            for (int st = 0; st < StemSeparator::NumStems; ++st)
            {
                for (int ch = 0; ch < stems[(size_t) st]->getNumChannels(); ++ch)
                    for (int k = 0; k < len; ++k)
                    {
                        const float v = stems[(size_t) st]->getSample (ch, a + k);
                        e[(size_t) st] += (double) v * v;
                    }
                total += e[(size_t) st];
            }

            const float kickShare = (float) (e[StemSeparator::Kick] / total);
            const float tomShare = (float) (e[StemSeparator::Toms] / total);
            sc[(size_t) DrumClass::Kick] *= juce::jmap (juce::jlimit (0.0f, 1.0f, kickShare / 0.5f), 0.35f, 1.2f);
            sc[(size_t) DrumClass::Tom] *= juce::jmap (juce::jlimit (0.0f, 1.0f, tomShare / 0.5f), 0.5f, 1.15f);
        }

        if (options.learning != nullptr)
            options.learning->adjust (f, sc);
    };

    for (size_t i = 0; i < onsets.size(); ++i)
    {
        Slice s;
        s.start = onsets[i];
        s.length = (i + 1 < onsets.size() ? onsets[i + 1] : (juce::int64) numSamples) - s.start;

        if (s.length <= 0)
            continue;

        const auto sincePrevious = s.start - (i > 0 ? onsets[i - 1] : (juce::int64) 0);
        HitFeatures f;
        NeuralClassifier::Output out;
        NeuralClassifier::Scores sc;
        score (s, sincePrevious, f, out, sc);

        // La red dice que no es un golpe (eco, cola, doble disparo): se une al anterior.
        if (neural && ! slices.empty() && out.notHit > options.notHitThreshold
            && out.notHit > *std::max_element (out.classes.begin(), out.classes.end()))
        {
            auto& prev = slices.back();
            prev.length = s.start + s.length - prev.start;
            score (prev, since.back(), features.back(), outputs.back(), scores.back());
            ++result.falseHitsRemoved;
            continue;
        }

        features.push_back (f);
        outputs.push_back (out);
        scores.push_back (sc);
        since.push_back (sincePrevious);
        slices.push_back (s);
    }
    // --- 2. Decidir por grupos de golpes iguales ---------------------------------
    // En un loop el mismo sonido se repite: se promedian las puntuaciones de
    // todo el grupo (los golpes tapados por otros quedan corregidos por los
    // limpios) y se tiene en cuenta donde caen dentro del compas.
    const auto clusters = clusterHits (features);
    for (int g = 0; g < (int) clusters.size(); ++g)
    {
        const auto& cluster = clusters[(size_t) g];
        std::array<float, numDrumClasses> mean {};
        for (int i : cluster.members)
            for (size_t c = 0; c < mean.size(); ++c)
                mean[c] += scores[(size_t) i][c] / (float) cluster.members.size();

        if (cluster.members.size() >= 2 && recording.numerator % 2 == 0)
        {
            const auto rhythm = rhythmOf (cluster.members, slices, recording);
            auto scale = [&mean] (DrumClass c, float factor) { mean[(size_t) c] *= factor; };

            const float k = neural ? 0.5f : 1.0f;   // la red ya acierta mucho: pistas mas suaves
            scale (DrumClass::Snare, 1.0f + 0.6f * k * rhythm.backbeat);
            scale (DrumClass::Clap, 1.0f + 0.6f * k * rhythm.backbeat);
            scale (DrumClass::Rim, 1.0f + 0.6f * k * rhythm.backbeat);   // aro y chasquido tambien hacen de backbeat
            scale (DrumClass::Snap, 1.0f + 0.6f * k * rhythm.backbeat);
            scale (DrumClass::Kick, 1.0f + 0.3f * k * rhythm.downbeat);
            // Un hat abierto se repite en los contratiempos; un crash casi nunca.
            scale (DrumClass::OpenHat, 1.0f + 0.6f * k * rhythm.offbeat);
            scale (DrumClass::Crash, 1.0f - 0.8f * k * rhythm.offbeat);

            for (auto c : { DrumClass::Conga, DrumClass::Bongo, DrumClass::Tom, DrumClass::Cowbell })
                scale (c, 1.0f - 0.4f * k * rhythm.backbeat);
        }

        const auto decision = neural ? decideNeural (mean) : HitClassifier::decide (mean, cluster.centroid);

        for (int i : cluster.members)
        {
            auto& s = slices[(size_t) i];
            s.cls = decision.cls;
            s.confidence = decision.confidence;
            s.midiNote = HitClassifier::midiNoteFor (decision.cls, features[(size_t) i]);
            s.pitchHz = features[(size_t) i].lowPeakHz;
            s.group = g;

            if (neural)
            {
                const auto& out = outputs[(size_t) i];
                s.variant = NeuralClassifier::bestVariant (out, decision.cls);
                s.electronic = out.electronic;
                if (references.isLoaded())
                    s.reference = references.nearest (out.embedding, decision.cls);
            }
        }
    }

    // --- 3. Velocidad MIDI relativa al golpe mas fuerte (curva suave en dB) -----
    float maxPeak = 0.0f;
    for (const auto& f : features)
        maxPeak = juce::jmax (maxPeak, f.peak);

    auto velocityFor = [maxPeak] (float peak)
    {
        const float db = juce::Decibels::gainToDecibels (peak / juce::jmax (1.0e-6f, maxPeak), -48.0f);
        return juce::jlimit (1, 127, (int) std::round (127.0f * (1.0f + db / 48.0f)));
    };

    for (size_t i = 0; i < slices.size(); ++i)
        slices[i].velocity = velocityFor (features[i].peak);

    // --- 4. Separar los golpes con capas -------------------------------------------
    if (separation != SeparationMode::Off && neural)
    {
        // Capas de cada golpe: otros tipos con probabilidad >= 0,5 (de otra familia).
        std::vector<std::vector<DrumClass>> extras (slices.size());
        for (size_t i = 0; i < slices.size(); ++i)
        {
            std::vector<std::pair<float, DrumClass>> cand;
            for (int c = 0; c < numDrumClasses; ++c)
            {
                const auto cls = (DrumClass) c;
                if (cls == DrumClass::Perc || sameFamily (cls, slices[i].cls) || scores[i][(size_t) c] < 0.5f)
                    continue;
                cand.push_back ({ scores[i][(size_t) c], cls });
            }
            std::sort (cand.rbegin(), cand.rend());
            for (size_t k = 0; k < cand.size() && extras[i].size() < 2; ++k)
            {
                bool clash = false;
                for (auto e : extras[i]) clash = clash || sameFamily (e, cand[k].second);
                if (! clash)
                    extras[i].push_back (cand[k].second);
            }
        }

        // Plantillas: golpes limpios (un solo tipo, seguros) de la propia grabacion.
        LayerSeparator separator (audio, recording.sampleRate);
        {
            std::vector<int> order (slices.size());
            std::iota (order.begin(), order.end(), 0);
            std::sort (order.begin(), order.end(), [&] (int a, int b) { return features[(size_t) a].peak > features[(size_t) b].peak; });
            for (int i : order)
            {
                const auto& s = slices[(size_t) i];
                if (extras[(size_t) i].empty() && scores[(size_t) i][(size_t) s.cls] >= 0.6f
                    && s.length >= (juce::int64) (0.05 * recording.sampleRate))
                    separator.addTemplate (s.cls, s.start, s.length);
            }
        }

        // El audio de las capas va seguido en un solo buffer.
        std::vector<std::pair<Slice, juce::AudioBuffer<float>>> layerSlices;
        juce::int64 layerLength = 0;
        const int groupBase = (int) clusters.size();

        for (size_t i = 0; i < slices.size(); ++i)
        {
            if (extras[i].empty())
                continue;

            auto& s = slices[i];
            std::vector<DrumClass> classes { s.cls };
            classes.insert (classes.end(), extras[i].begin(), extras[i].end());

            // HQ: cada capa de su pista de LarsNet si las pistas son distintas y no
            // hace falta separar caja de hat cerrado (LarsNet los mezcla).
            bool useStems = haveStems;
            std::set<int> used;
            for (auto c : classes)
            {
                const int st = stemOf (c);
                useStems = useStems && st >= 0 && used.insert (st).second;
            }
            const bool snareAndHat = std::any_of (classes.begin(), classes.end(), [] (DrumClass c) { return stemOf (c) == StemSeparator::Snare; })
                                  && std::any_of (classes.begin(), classes.end(), [] (DrumClass c) { return c == DrumClass::ClosedHat || c == DrumClass::Shaker; });
            useStems = useStems && ! snareAndHat;

            std::vector<LayerSeparator::Layer> parts;
            if (useStems)
            {
                for (auto c : classes)
                {
                    LayerSeparator::Layer l { c, juce::AudioBuffer<float> (numChannels, (int) s.length) };
                    for (int ch = 0; ch < numChannels; ++ch)
                        l.audio.copyFrom (ch, 0, *stems[(size_t) stemOf (c)], ch, (int) s.start, (int) s.length);
                    parts.push_back (std::move (l));
                }

                // Lo que no es de ninguna de esas pistas se queda en la capa principal:
                // las capas siguen sumando el golpe original.
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    auto* main = parts[0].audio.getWritePointer (ch);
                    const float* orig = audio.getReadPointer (ch, (int) s.start);
                    for (int k = 0; k < (int) s.length; ++k)
                    {
                        float others = 0.0f;
                        for (size_t p = 1; p < parts.size(); ++p)
                            others += parts[p].audio.getSample (ch, k);
                        main[k] = orig[k] - others;
                    }
                }
            }
            else
            {
                parts = separator.separate (s.start, s.length, classes);
            }

            if (parts.size() != classes.size())
                continue;   // sin plantilla de alguno: el golpe se queda como esta

            ++result.separatedHits;
            for (size_t p = 0; p < parts.size(); ++p)
            {
                Slice ls = s;
                ls.cls = parts[p].cls;
                ls.layerStart = layerLength;
                ls.velocity = velocityFor (peakOf (parts[p].audio, 0, (int) s.length));
                ls.midiNote = HitClassifier::midiNoteFor (ls.cls, features[i]);
                ls.confidence = juce::jlimit (0.0f, 1.0f, scores[i][(size_t) ls.cls]);
                if (p > 0)
                {
                    ls.variant = NeuralClassifier::bestVariant (outputs[i], ls.cls);
                    ls.reference = references.isLoaded() ? references.nearest (outputs[i].embedding, ls.cls) : -1;
                }
                if (p > 0)
                    ls.group = groupBase + (int) ls.cls;   // capas del mismo tipo: mismo grupo
                layerLength += s.length;
                layerSlices.push_back ({ ls, std::move (parts[p].audio) });
            }
        }

        if (! layerSlices.empty())
        {
            auto layers = std::make_shared<juce::AudioBuffer<float>> (numChannels, (int) layerLength);
            std::vector<Slice> out;

            // Cada golpe separado se sustituye por sus capas (en su sitio).
            size_t next = 0;
            for (size_t i = 0; i < slices.size(); ++i)
            {
                if (next < layerSlices.size() && layerSlices[next].first.start == slices[i].start)
                {
                    while (next < layerSlices.size() && layerSlices[next].first.start == slices[i].start)
                    {
                        auto& [ls, buf] = layerSlices[next];
                        for (int ch = 0; ch < numChannels; ++ch)
                            layers->copyFrom (ch, (int) ls.layerStart, buf, ch, 0, (int) ls.length);
                        out.push_back (ls);
                        ++next;
                    }
                }
                else
                {
                    out.push_back (slices[i]);
                }
            }

            slices = std::move (out);
            result.layers = layers;
        }
    }

    report (1.0f, "Listo");
    result.slices = std::move (slices);
    return result;
}

} // namespace bs
