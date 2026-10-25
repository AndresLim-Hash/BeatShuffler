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
        case SeparationMode::Stem:  return "STEM";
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
    bool sameFamily (DrumClass a, DrumClass b);

    Classification decideNeural (const NeuralClassifier::Scores& p)
    {
        Classification result;
        result.scores = p;

        // El peso ritmico decide entre sonidos distintos que suenan a la vez (kick sobre
        // hat). Dentro de una familia (hat cerrado o abierto, conga o bongo) son el mismo
        // instrumento: gana el mas probable (si no, un hat cerrado casi empatado acababa
        // siempre como hat abierto).
        auto beatsInFamily = [&] (int c)
        {
            for (int o = 0; o < numDrumClasses; ++o)
                if (o != c && sameFamily ((DrumClass) o, (DrumClass) c) && p[(size_t) o] > p[(size_t) c])
                    return false;
            return true;
        };

        int best = -1;
        for (int c = 0; c < numDrumClasses; ++c)
            if (p[(size_t) c] >= 0.5f && beatsInFamily (c) && (best < 0 || dominance ((DrumClass) c) > dominance ((DrumClass) best)))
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
    const bool singleSource = separation == SeparationMode::Stem;   // un solo instrumento: nada que separar
    if (singleSource)
        separation = SeparationMode::Off;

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

        auto decision = neural ? decideNeural (mean) : HitClassifier::decide (mean, cluster.centroid);

        // Un hat abierto suena largo. Si los golpes del grupo que tienen sitio para sonar
        // caen 20 dB en menos de 100 ms, es un hat cerrado aunque la red dude.
        if (decision.cls == DrumClass::OpenHat && decision.confidence < 0.65f)
        {
            std::vector<float> decays;
            for (int i : cluster.members)
                if (! features[(size_t) i].truncated)
                    decays.push_back (features[(size_t) i].decaySec);
            if (! decays.empty())
            {
                std::nth_element (decays.begin(), decays.begin() + (std::ptrdiff_t) (decays.size() / 2), decays.end());
                if (decays[decays.size() / 2] < 0.1f)
                {
                    decision.cls = DrumClass::ClosedHat;
                    decision.confidence = juce::jlimit (0.0f, 1.0f, mean[(size_t) DrumClass::ClosedHat]);
                }
            }
        }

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

    // --- 2a. Stem: una sola familia --------------------------------------------------
    // En la pista de un solo instrumento la red se confunde con lo que en una mezcla
    // seria logico (un tom grave parece un kick, un aro parece un hat). Se elige la
    // familia de la mayoria de los golpes y cada grupo decide solo entre sus tipos.
    if (singleSource && ! slices.empty())
    {
        using D = DrumClass;
        static const std::vector<std::vector<D>> families = {
            { D::Kick },
            { D::Snare, D::Clap, D::Rim, D::Snap },
            { D::Tom, D::Timbale, D::WorldDrum, D::Conga, D::Bongo },
            { D::ClosedHat, D::OpenHat, D::Shaker, D::Tambourine, D::Scraper, D::Ride, D::Crash },
            { D::Cowbell, D::Agogo, D::Triangle, D::Wood, D::Perc, D::Fx, D::Conga, D::Bongo, D::Timbale,
              D::Tambourine, D::Shaker, D::WorldDrum, D::Scraper },
        };
        auto primary = [] (D c)
        {
            switch (c)
            {
                case D::Kick: return 0;
                case D::Snare: case D::Clap: case D::Rim: case D::Snap: return 1;
                case D::Tom: case D::Timbale: case D::WorldDrum: return 2;
                case D::ClosedHat: case D::OpenHat: case D::Shaker: case D::Tambourine: case D::Scraper:
                case D::Ride: case D::Crash: return 3;
                default: return 4;
            }
        };

        // Mayoria de golpes. (Medido con BeatShufflerAudit: votar con toda la probabilidad
        // de cada golpe acierta mas toms pero falla loops enteros de kick; en media, igual.)
        std::array<int, 5> votes {};
        for (const auto& s : slices)
            ++votes[(size_t) primary (s.cls)];
        const auto& allowed = families[(size_t) std::distance (votes.begin(), std::max_element (votes.begin(), votes.end()))];

        for (int g = 0; g < (int) clusters.size(); ++g)
        {
            const auto& cluster = clusters[(size_t) g];
            std::array<float, numDrumClasses> mean {};
            for (int i : cluster.members)
                for (size_t c = 0; c < mean.size(); ++c)
                    mean[c] += scores[(size_t) i][c] / (float) cluster.members.size();

            auto best = allowed.front();
            for (auto c : allowed)
                if (mean[(size_t) c] > mean[(size_t) best])
                    best = c;

            for (int i : cluster.members)
            {
                auto& s = slices[(size_t) i];
                if (s.cls == best)
                    continue;
                s.cls = best;
                s.confidence = juce::jlimit (0.0f, 1.0f, mean[(size_t) best]);
                s.midiNote = HitClassifier::midiNoteFor (best, features[(size_t) i]);
                if (neural)
                {
                    s.variant = NeuralClassifier::bestVariant (outputs[(size_t) i], best);
                    s.reference = references.isLoaded() ? references.nearest (outputs[(size_t) i].embedding, best) : -1;
                }
            }
        }
    }

    // --- 2b. Notas fantasma ---------------------------------------------------------
    // Las notas fantasma (caja muy suave entre golpes) son parte del groove, pero el
    // detector no siempre las ve y, cuando las ve, la red puede tomarlas por otro
    // instrumento (un tom, un timbal). Solo se aceptan si suenan como una caja (o unas
    // palmas, un aro) que ya esta en la grabacion: con el timbre de su grupo y mas
    // suaves que sus golpes. Asi no se inventan instrumentos a partir de ellas.
    if (options.ghostNotes)
    {
        struct Reference { DrumClass cls; int group; HitFeatures centroid; float peak; };
        std::vector<Reference> refs;
        for (int g = 0; g < (int) clusters.size(); ++g)
        {
            const auto& c = clusters[(size_t) g];
            const auto cls = slices[(size_t) c.members.front()].cls;
            if (c.members.size() >= 2 && (cls == DrumClass::Snare || cls == DrumClass::Clap || cls == DrumClass::Rim))
                refs.push_back ({ cls, g, c.centroid, features[(size_t) c.members.front()].peak });
        }

        auto nearest = [&] (const HitFeatures& f, float& distance) -> const Reference*
        {
            const Reference* best = nullptr;
            distance = 1.0e9f;
            for (const auto& r : refs)
            {
                const float d = timbreDistance (f, r.centroid);
                if (d < distance) { distance = d; best = &r; }
            }
            return best;
        };

        // Una nota fantasma no lleva capas ni sirve de plantilla: puntuacion solo de su caja.
        auto ghostScores = [] (DrumClass cls)
        {
            NeuralClassifier::Scores sc {};
            sc[(size_t) cls] = 0.5f;
            return sc;
        };

        auto becomeGhost = [&] (Slice& s, const Reference& r, const HitFeatures& f)
        {
            s.cls = r.cls;
            s.group = r.group;
            s.confidence = 0.5f;
            s.midiNote = HitClassifier::midiNoteFor (r.cls, f);
            s.variant = DrumVariant::None;
            s.reference = -1;
        };

        // a. Golpes suaves que la red llamo de otra forma pero suenan como la caja.
        auto ghostable = [] (DrumClass c)
        {
            switch (c)
            {
                case DrumClass::Kick: case DrumClass::Snare: case DrumClass::Clap: case DrumClass::Rim:
                case DrumClass::ClosedHat: case DrumClass::Shaker: case DrumClass::Ride: case DrumClass::Crash:
                    return false;
                default:
                    return true;
            }
        };
        for (size_t i = 0; i < slices.size() && ! refs.empty(); ++i)
        {
            float d = 0.0f;
            const auto* r = nearest (features[i], d);
            if (r != nullptr && ghostable (slices[i].cls) && features[i].peak <= 0.25f * r->peak && d < options.ghostDistance)
            {
                becomeGhost (slices[i], *r, features[i]);
                scores[i] = ghostScores (r->cls);
                ++result.ghostsRelabelled;
            }
        }

        // b. Golpes suaves que el detector no vio (pase muy sensible).
        if (! refs.empty())
        {
            const auto sensitive = OnsetDetector::detect (mono, recording.sampleRate, 1.0f);
            const auto minGap = (juce::int64) (0.03 * recording.sampleRate);
            for (const auto o : sensitive)
            {
                size_t j = 0;
                bool close = false;
                for (size_t k = 0; k < slices.size(); ++k)
                {
                    close = close || std::abs (slices[k].start - o) < minGap;
                    if (slices[k].start <= o) j = k;
                }
                if (close || slices.empty() || slices[j].start > o || o >= slices[j].start + slices[j].length)
                    continue;

                Slice g;
                g.start = o;
                g.length = slices[j].start + slices[j].length - o;
                HitFeatures f;
                NeuralClassifier::Output out;
                NeuralClassifier::Scores sc;
                score (g, o - slices[j].start, f, out, sc);

                float d = 0.0f;
                const auto* r = nearest (f, d);
                if (r == nullptr || d >= options.ghostDistance || f.peak > 0.5f * r->peak || f.peak < 0.003f * r->peak)
                    continue;
                if (neural && out.notHit > 0.5f)
                    continue;   // un eco o la cola de otro golpe

                becomeGhost (g, *r, f);
                g.pitchHz = f.lowPeakHz;
                g.electronic = slices[j].electronic;
                slices[j].length = o - slices[j].start;
                slices.insert (slices.begin() + (std::ptrdiff_t) j + 1, g);
                features.insert (features.begin() + (std::ptrdiff_t) j + 1, f);
                outputs.insert (outputs.begin() + (std::ptrdiff_t) j + 1, out);
                scores.insert (scores.begin() + (std::ptrdiff_t) j + 1, ghostScores (r->cls));
                since.insert (since.begin() + (std::ptrdiff_t) j + 1, o - slices[j].start);
                ++result.ghostsAdded;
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

    // --- 3b. Margen antes del ataque ------------------------------------------------
    // El detector deja el inicio 1 ms antes del ataque (donde el golpe llega al 15 %
    // de su subida), pero muchos golpes empiezan a subir antes: ataques suaves,
    // golpes que salen de una cola, un kick con un hat un pelin adelantado. Se busca
    // muestra a muestra donde empieza de verdad y el recorte arranca 2 ms antes, para
    // que el fundido de entrada (1 ms) nunca toque el transitorio. El ataque (lo que
    // cae en la cuadricula y lo que analiza la red) no se mueve; el recorte anterior
    // acaba donde empieza este.
    {
        const double sr = recording.sampleRate;
        const auto ms = [sr] (double v) { return (juce::int64) std::lround (v * 0.001 * sr); };
        const int half = juce::jmax (2, (int) ms (0.25));    // envolvente RMS de 0,5 ms

        auto envelopeAt = [&] (juce::int64 k)
        {
            double acc = 0.0;
            int n = 0;
            for (juce::int64 j = juce::jmax ((juce::int64) 0, k - half); j <= juce::jmin ((juce::int64) numSamples - 1, k + half); ++j, ++n)
                acc += (double) mono[(size_t) j] * mono[(size_t) j];
            return n > 0 ? std::sqrt (acc / n) : 0.0;
        };

        for (size_t i = 0; i < slices.size(); ++i)
        {
            auto& s = slices[i];
            const auto onset = s.start;
            const auto attackPoint = juce::jmin (onset + ms (1.0), onset + s.length - 1);
            juce::int64 lower = juce::jmax ((juce::int64) 0, onset - ms (12.0));
            if (i > 0)
            {
                const auto& prev = slices[i - 1];
                lower = juce::jmax (lower, prev.start + juce::jmax ((juce::int64) prev.attack + ms (5.0),
                                                                    (juce::int64) (0.6 * (double) (onset - prev.start))));
            }

            if (lower < onset)
            {
                double peak = 0.0, floor = 1.0e9;
                for (auto k = attackPoint; k < juce::jmin ((juce::int64) numSamples, attackPoint + ms (5.0)); k += half)
                    peak = juce::jmax (peak, envelopeAt (k));
                std::vector<double> env ((size_t) (attackPoint - lower + 1));
                for (auto k = lower; k <= attackPoint; ++k)
                {
                    env[(size_t) (k - lower)] = envelopeAt (k);
                    floor = juce::jmin (floor, env[(size_t) (k - lower)]);
                }

                // Hacia atras mientras el nivel siga por encima del valle previo (+4 % de la
                // subida): recorre las entradas suaves (el roce antes del golpe de un hat o
                // un shaker) y se para en el valle donde la cola anterior se junta con este
                // golpe, porque el valle es el minimo de la zona.
                const double threshold = floor + 0.04 * juce::jmax (0.0, peak - floor);
                auto k = attackPoint;
                while (k > lower && env[(size_t) (k - 1 - lower)] > threshold)
                    --k;

                const auto newStart = juce::jmax (lower, juce::jmin (onset, k - ms (2.0)));
                if (i > 0)
                    slices[i - 1].length = newStart - slices[i - 1].start;
                s.length += onset - newStart;
                s.start = newStart;
            }

            s.attack = (int) (attackPoint - s.start);
        }
    }

    // --- 4. Separar los golpes con capas -------------------------------------------
    if (separation != SeparationMode::Off && neural)
    {
        // Capas de cada golpe: otros tipos con probabilidad >= 0,5 (de otra familia). Un
        // sonido que no suena solo en ninguna parte de la grabacion necesita mas
        // seguridad (0,8): si no, un kick + caja + hat se inventaba un tom debajo.
        std::set<DrumClass> soundsAlone;
        for (const auto& s : slices)
            soundsAlone.insert (s.cls);

        std::vector<std::vector<DrumClass>> extras (slices.size());
        for (size_t i = 0; i < slices.size(); ++i)
        {
            std::vector<std::pair<float, DrumClass>> cand;
            for (int c = 0; c < numDrumClasses; ++c)
            {
                const auto cls = (DrumClass) c;
                if (cls == DrumClass::Perc || sameFamily (cls, slices[i].cls) || scores[i][(size_t) c] < 0.5f)
                    continue;
                if (soundsAlone.count (cls) == 0 && scores[i][(size_t) c] < 0.8f)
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
            // Primero los golpes mas puros de cada tipo: un kick con un hat encima no debe
            // entrar en la plantilla del kick (si no, la plantilla ya "explica" el hat).
            // Graves (kick, toms): los que tienen menos agudos; agudos (hats, platos,
            // shaker): los que tienen menos graves; el resto, los mas fuertes.
            auto impurity = [&] (int i)
            {
                const auto& f = features[(size_t) i];
                switch (slices[(size_t) i].cls)
                {
                    case DrumClass::Kick: case DrumClass::Tom:
                        return f.high + f.air;
                    case DrumClass::ClosedHat: case DrumClass::OpenHat: case DrumClass::Shaker:
                    case DrumClass::Ride: case DrumClass::Crash:
                        return f.sub + f.low + f.lowMid;
                    default:
                        return 0.0f;
                }
            };
            std::vector<int> order (slices.size());
            std::iota (order.begin(), order.end(), 0);
            std::sort (order.begin(), order.end(), [&] (int a, int b)
            {
                const int ia = (int) (impurity (a) * 50.0f), ib = (int) (impurity (b) * 50.0f);   // pasos de 0,02
                if (ia != ib)
                    return ia < ib;
                return features[(size_t) a].peak > features[(size_t) b].peak;
            });
            for (int i : order)
            {
                const auto& s = slices[(size_t) i];
                const auto offset = s.analysisOffset (recording.sampleRate);   // desde el ataque, como el analisis
                if (extras[(size_t) i].empty() && scores[(size_t) i][(size_t) s.cls] >= 0.6f
                    && s.length - offset >= (juce::int64) (0.05 * recording.sampleRate))
                    separator.addTemplate (s.cls, s.start + offset, s.length - offset);
            }
        }

        // Capas que la red no ve: un hat debajo de un kick suele quedar por debajo de 0,5.
        // Con los golpes limpios de la propia grabacion se mide cuanto suena cada sonido
        // al principio del golpe; si suena como un golpe suyo normal, es una capa.
        if (options.layerPresence < 10.0f)
        {
            const DrumClass layerable[] = { DrumClass::ClosedHat, DrumClass::OpenHat, DrumClass::Shaker, DrumClass::Ride,
                                            DrumClass::Crash, DrumClass::Kick, DrumClass::Snare, DrumClass::Clap, DrumClass::Tom };

            // Pista ritmica: un hat (o shaker) que suena en casi todos los contratiempos de
            // corchea casi seguro sigue sonando en los tiempos, debajo del kick o la caja.
            const double spq = recording.samplesPerQuarter();
            const auto tolerance = (juce::int64) (0.02 * recording.sampleRate);
            auto onGrid = [&] (juce::int64 pos, double offset)   // offset: 0 = tiempo, 0,5 = contratiempo
            {
                const double q = (double) pos / spq - offset;
                return std::abs (q - std::round (q)) * spq < (double) tolerance;
            };
            std::set<DrumClass> steadyHats;
            for (auto c : { DrumClass::ClosedHat, DrumClass::Shaker })
            {
                int offbeats = 0, withHat = 0;
                for (double q = 0.5; q < recording.lengthInQuarters(); q += 1.0, ++offbeats)
                {
                    const auto pos = (juce::int64) std::llround (q * spq);
                    for (size_t i = 0; i < slices.size(); ++i)
                        if (std::abs (slices[i].start + slices[i].attack - pos) < tolerance
                            && (slices[i].cls == c || std::find (extras[i].begin(), extras[i].end(), c) != extras[i].end()))
                        {
                            ++withHat;
                            break;
                        }
                }
                if (offbeats >= 4 && withHat >= 0.75 * offbeats)
                    steadyHats.insert (c);
            }
            for (size_t i = 0; i < slices.size(); ++i)
            {
                const auto& s = slices[i];
                const bool lowMain = s.cls == DrumClass::Kick || s.cls == DrumClass::Tom;   // sin plantilla: solo agudos encima
                if (extras[i].size() >= 2 || (separator.templateCount (s.cls) < 1 && ! lowMain))
                    continue;

                std::vector<DrumClass> classes { s.cls };
                for (auto e : extras[i]) classes.push_back (e);
                const size_t fixedCount = classes.size();
                for (auto c : layerable)
                {
                    bool clash = c == s.cls || separator.templateCount (c) < 2;
                    for (auto e : classes) clash = clash || sameFamily (e, c);
                    if (! clash)
                        classes.push_back (c);
                }
                if (classes.size() == fixedCount)
                    continue;

                const auto offset = s.analysisOffset (recording.sampleRate);
                const auto p = separator.presence (s.start + offset, s.length - offset, classes);
                std::vector<std::pair<float, DrumClass>> found;
                for (size_t k = fixedCount; k < classes.size(); ++k)
                {
                    const auto c = classes[k];
                    const bool high = c == DrumClass::ClosedHat || c == DrumClass::OpenHat || c == DrumClass::Shaker
                                   || c == DrumClass::Ride || c == DrumClass::Crash;
                    float value = p[k];
                    if (lowMain && high)
                    {
                        // Agudo sobre grave: solo los agudos, y con el espectro de ese sonido
                        // (algo menos exigente donde el ritmo del hat dice que deberia estar).
                        const auto hp = separator.highPresence (s.start + offset, c);
                        const bool expected = steadyHats.count (c) != 0 && onGrid (s.start + s.attack, 0.0);
                        value = hp.match >= options.layerMatch - (expected ? 0.1f : 0.0f) ? hp.level : 0.0f;
                    }
                    if (value >= options.layerPresence)
                        found.push_back ({ value, c });
                }
                std::sort (found.rbegin(), found.rend());
                for (const auto& [v, c] : found)
                {
                    bool clash = extras[i].size() >= 2;
                    for (auto e : extras[i]) clash = clash || sameFamily (e, c);
                    if (! clash)
                        extras[i].push_back (c);
                }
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

            // Cada capa lleva detras el audio del fundido cruzado (ver PatternEvent::fade).
            const int span = (int) juce::jmin ((juce::int64) numSamples - s.start, s.length + crossfadeSamples (recording.sampleRate));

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
                    LayerSeparator::Layer l { c, juce::AudioBuffer<float> (numChannels, span) };
                    for (int ch = 0; ch < numChannels; ++ch)
                        l.audio.copyFrom (ch, 0, *stems[(size_t) stemOf (c)], ch, (int) s.start, span);
                    parts.push_back (std::move (l));
                }

                // Lo que no es de ninguna de esas pistas se queda en la capa principal:
                // las capas siguen sumando el golpe original.
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    auto* main = parts[0].audio.getWritePointer (ch);
                    const float* orig = audio.getReadPointer (ch, (int) s.start);
                    for (int k = 0; k < span; ++k)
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
                // Los sonidos sin golpes limpios en la grabacion (sin plantilla) se quedan
                // dentro de la capa principal; los demas se separan igual (kick + palmas
                // siempre juntos y un hat encima: sale el hat).
                // Un kick o un tom sin plantilla puede quedarse con lo que sobra al quitar
                // los agudos (ver LayerSeparator::separate).
                const bool lowMain = classes.front() == DrumClass::Kick || classes.front() == DrumClass::Tom;
                auto isHighClass = [] (DrumClass c) { return c == DrumClass::ClosedHat || c == DrumClass::OpenHat || c == DrumClass::Shaker
                                                          || c == DrumClass::Ride || c == DrumClass::Crash; };
                const bool residual = lowMain && ! separator.hasTemplate (classes.front());
                std::vector<DrumClass> separable;
                for (size_t k = 0; k < classes.size(); ++k)
                    if ((k == 0 && residual) || (separator.hasTemplate (classes[k]) && (! residual || isHighClass (classes[k]))))
                        separable.push_back (classes[k]);
                if (separable.size() >= 2 && separable.front() == classes.front())
                {
                    classes = separable;
                    parts = separator.separate (s.start, span, classes, nullptr, (int) s.analysisOffset (recording.sampleRate));
                }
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
                layerLength += span;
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
                            layers->copyFrom (ch, (int) ls.layerStart, buf, ch, 0, buf.getNumSamples());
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
