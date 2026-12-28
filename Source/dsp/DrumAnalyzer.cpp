#include "dsp/DrumAnalyzer.h"
#include "dsp/Cancellation.h"
#include "dsp/TailCleaner.h"
#include "dsp/CoincidenceRepair.h"
#include "dsp/OnsetDetector.h"
#include "dsp/HitClassifier.h"
#include "dsp/HitListener.h"
#include "dsp/UserLearning.h"
#include "dsp/StemSeparator.h"
#include "dsp/LayerSeparator.h"
#include "dsp/ContinuousSeparator.h"
#include "dsp/ReferenceLibrary.h"
#include "dsp/OnsetNet.h"
#include <array>
#include <map>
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
    /** Inicio de un golpe que vio el detector por instrumento (resolucion de 10 ms): donde mas
        sube la envolvente (bloques de 1 ms) en +-15 ms, un poco antes. */
    juce::int64 refineOnset (const std::vector<float>& mono, juce::int64 center, double sampleRate)
    {
        const int block = juce::jmax (1, (int) (0.001 * sampleRate));
        const auto from = center - (juce::int64) (0.025 * sampleRate), to = center + (juce::int64) (0.015 * sampleRate);
        std::vector<float> env;
        for (auto b = from; b < to; b += block)
        {
            float m = 0.0f;
            for (auto k = b; k < b + block; ++k)
                if (k >= 0 && k < (juce::int64) mono.size()) m = juce::jmax (m, std::abs (mono[(size_t) k]));
            env.push_back (m);
        }
        float top = 0.0f;
        for (auto v : env) top = juce::jmax (top, v);
        int best = -1;
        float bestRise = 0.0f;
        for (int k = 10; k < (int) env.size(); ++k)   // desde -15 ms
        {
            if (env[(size_t) k] < 0.2f * top) continue;
            const float rise = env[(size_t) k] / (env[(size_t) k - 2] + 1.0e-6f);
            if (rise > bestRise) { bestRise = rise; best = k; }
        }
        const auto at = best >= 0 ? from + (juce::int64) best * block : center;
        return juce::jmax ((juce::int64) 0, at - block);
    }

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

    /** Pista de la red que recoge cada tipo (o -1 si ninguna lo representa bien). */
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

    /** Tipos que recoge la pista de percusion. El shaker es de las dos: la red grande lo oye como
        percusion y la pequena como hi-hat. */
    bool isPercussion (DrumClass c)     { return stemOf (c) < 0 || c == DrumClass::Shaker; }

    bool belongsTo (DrumClass c, int stem)
    {
        return stem == StemSeparator::Percussion ? isPercussion (c) : stemOf (c) == stem;
    }

    /** Lo que suena una pista en los 50 ms que siguen a un ataque. */
    float levelAt (const juce::AudioBuffer<float>& stem, juce::int64 attack, double sampleRate)
    {
        const int from = (int) juce::jlimit ((juce::int64) 0, (juce::int64) stem.getNumSamples() - 1, attack);
        const int count = juce::jmin (stem.getNumSamples() - from, (int) (0.05 * sampleRate));
        float level = 0.0f;
        for (int ch = 0; ch < stem.getNumChannels(); ++ch)
            level += stem.getRMSLevel (ch, from, count);
        return level;
    }

    /** Stems continuos desde las pistas de la red HQ: cada tipo se queda con la pista de
        su familia desde cada golpe suyo hasta el golpe siguiente de esa familia (de su tipo o de
        otro, como un hat abierto que corta el cerrado), con un fundido corto en el cambio. Lo que
        la red pone en una familia sin golpes va al tipo del golpe anterior, de cualquier familia:
        los stems siguen sumando la grabacion. El loop es circular (antes del primer golpe suena
        el ultimo). Vacio si algun tipo no tiene pista en la red (cencerro, conga...). */
    std::map<DrumClass, juce::AudioBuffer<float>> stemsFromNetwork (const StemSeparator::Stems& stems, const std::vector<ContinuousSeparator::Hit>& hits,
                                                                    int numChannels, int numSamples, double sampleRate)
    {
        std::map<DrumClass, juce::AudioBuffer<float>> out;
        if (hits.empty() || numSamples <= 0)
            return out;

        // Percusion sin pista propia: cada golpe se queda con la que mas suena en su ataque
        // (un timbal suele caer en la de toms). Sin esto, un solo golpe de percusion en todo el loop
        // dejaba toda la grabacion sin las pistas de la red.
        DrumAnalyzer::StemAttacks own;
        for (const auto& h : hits)
            if (const int f = stemOf (h.cls); f >= 0)
                own[(size_t) f].push_back (h.attack);
        const bool anyStem = std::any_of (stems.begin(), stems.end(), [] (const auto& s) { return s != nullptr; });

        std::vector<int> family;
        family.reserve (hits.size());
        for (const auto& h : hits)
        {
            const int native = stemOf (h.cls);
            if (native < 0 && ! anyStem)
                return out;
            const auto& percussion = stems[StemSeparator::Percussion];
            const auto& hat = stems[StemSeparator::HiHat];
            if (h.cls == DrumClass::Shaker && percussion != nullptr && hat != nullptr
                && levelAt (*percussion, h.attack, sampleRate) > levelAt (*hat, h.attack, sampleRate))
                family.push_back (StemSeparator::Percussion);
            else
                family.push_back (native >= 0 ? native : DrumAnalyzer::stemForPercussion (stems, own, h.attack, sampleRate));
        }

        for (const auto& h : hits)
            if (out.count (h.cls) == 0)
            {
                out[h.cls].setSize (numChannels, numSamples);
                out[h.cls].clear();
            }

        // La red duda entre hat y plato, y puede poner un ride entero en la pista de los hats (o un hat abierto en
        // la de platos). Un golpe que ataca en la pista de la otra familia, sin ninguno de los de ella a la vez,
        // tambien se queda con esa pista: si no, su sonido iba al hat anterior o, sin hats, al kick y a la caja
        // (medido en un loop de IDMT-SMT-Drums: la caja pasaba de 13,9 a -0,7 dB de SDR).
        const auto partnerOf = [] (int f) { return f == StemSeparator::HiHat ? (int) StemSeparator::Cymbals : f == StemSeparator::Cymbals ? (int) StemSeparator::HiHat : -1; };
        const auto hasHit = [&] (int f, juce::int64 at)
        {
            const auto& there = own[(size_t) f];
            return std::any_of (there.begin(), there.end(), [&] (juce::int64 x) { return std::abs (x - at) < (juce::int64) (0.03 * sampleRate); });
        };
        const auto attacksIn = [&] (const juce::AudioBuffer<float>& stem, juce::int64 at)
        {
            const auto level = [&] (double fromMs, double toMs)
            {
                const int from = (int) juce::jlimit ((juce::int64) 0, (juce::int64) stem.getNumSamples(), at + (juce::int64) (fromMs * 0.001 * sampleRate));
                const int to = (int) juce::jlimit ((juce::int64) from, (juce::int64) stem.getNumSamples(), at + (juce::int64) (toMs * 0.001 * sampleRate));
                float sum = 0.0f;
                for (int ch = 0; to > from && ch < stem.getNumChannels(); ++ch)
                    sum += stem.getRMSLevel (ch, from, to - from);
                return sum;
            };
            return level (0.0, 30.0) > 2.0f * level (-30.0, -5.0) + 1.0e-4f;
        };

        const auto lead = (juce::int64) (0.003 * sampleRate);   // el cambio, justo antes del ataque
        const int fade = juce::jmax (1, (int) (0.002 * sampleRate));

        for (int f = 0; f < StemSeparator::NumStems; ++f)
        {
            const auto& stem = stems[(size_t) f];
            if (stem == nullptr)
                continue;

            std::vector<std::pair<juce::int64, DrumClass>> events;
            for (size_t i = 0; i < hits.size(); ++i)
                if (family[i] == f || (family[i] == partnerOf (f) && attacksIn (*stem, hits[i].attack) && ! hasHit (f, hits[i].attack)))
                    events.push_back ({ juce::jlimit ((juce::int64) 0, (juce::int64) numSamples - 1, hits[i].attack - lead), hits[i].cls });
            if (events.empty())   // familia sin golpes: su sonido sigue al golpe anterior
                for (const auto& h : hits)
                    events.push_back ({ juce::jlimit ((juce::int64) 0, (juce::int64) numSamples - 1, h.attack - lead), h.cls });
            std::sort (events.begin(), events.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });

            // Dueno de cada muestra (antes del primer golpe, el ultimo: el loop da la vuelta)
            std::vector<DrumClass> owner ((size_t) numSamples);
            size_t k = 0;
            DrumClass current = events.back().second;
            for (int i = 0; i < numSamples; ++i)
            {
                while (k < events.size() && events[k].first <= i)
                    current = events[k++].second;
                owner[(size_t) i] = current;
            }

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float* src = stem->getReadPointer (juce::jmin (ch, stem->getNumChannels() - 1));
                const int n = juce::jmin (numSamples, stem->getNumSamples());
                for (int i = 0; i < n; ++i)
                    out[owner[(size_t) i]].getWritePointer (ch)[i] += src[i];

                // Fundido en cada cambio de dueno (si el golpe vecino no esta mas cerca que el fundido)
                for (size_t e = 0; e < events.size(); ++e)
                {
                    const auto p = events[e].first;
                    const auto prevPos = e > 0 ? events[e - 1].first : events.back().first - numSamples;
                    const auto nextPos = e + 1 < events.size() ? events[e + 1].first : events.front().first + numSamples;
                    if (p - prevPos < fade || nextPos - p < fade)
                        continue;
                    const auto before = owner[(size_t) ((p - 1 + numSamples) % numSamples)], after = owner[(size_t) p];
                    if (before == after)
                        continue;
                    for (int j = 0; j < fade; ++j)
                    {
                        const int i = (int) ((p - fade / 2 + j + numSamples) % numSamples);
                        if (i >= n)
                            continue;
                        const float a = ((float) j + 0.5f) / (float) fade;
                        const float v = src[i];
                        out[owner[(size_t) i]].getWritePointer (ch)[i] -= v;   // quitar la asignacion entera
                        out[after].getWritePointer (ch)[i] += a * v;
                        out[before].getWritePointer (ch)[i] += (1.0f - a) * v;
                    }
                }
            }
        }
        return out;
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

int DrumAnalyzer::stemForPercussion (const StemSeparator::Stems& stems, const StemAttacks& own, juce::int64 attack, double sampleRate)
{
    const auto sameMoment = (juce::int64) (0.03 * sampleRate);
    int best = -1;
    float loudest = 0.0f, loudestFree = -1.0f, percussion = 0.0f;
    for (int f = 0; f < StemSeparator::NumStems; ++f)
    {
        const auto& stem = stems[(size_t) f];
        if (stem == nullptr || stem->getNumSamples() <= 0)
            continue;

        const float energy = levelAt (*stem, attack, sampleRate);
        if (f == StemSeparator::Percussion)
            percussion = energy;
        loudest = juce::jmax (loudest, energy);
        const auto& hits = own[(size_t) f];
        const bool taken = std::any_of (hits.begin(), hits.end(), [&] (juce::int64 at) { return std::abs (at - attack) < sameMoment; });
        if (! taken && energy > loudestFree)
        {
            loudestFree = energy;
            best = f;
        }
    }
    if (percussion > 0.0f && percussion >= 0.1f * loudest)
        return StemSeparator::Percussion;
    return best >= 0 && loudestFree >= 0.1f * loudest ? best : -1;   // 20 dB por debajo ya es lo que se cuela de otra pista
}

float DrumAnalyzer::detectorSensitivity (const AnalysisOptions& options)
{
    const float s = juce::jlimit (0.0f, 1.0f, options.sensitivity);
    if (! options.boostDetection)
        return s;
    return s < 0.5f ? 0.2f + s : 0.7f + 0.6f * (s - 0.5f);
}

float DrumAnalyzer::falseHitThreshold (const AnalysisOptions& options)
{
    if (options.notHitThreshold >= 0.0f)
        return options.notHitThreshold;
    return 0.5f + 0.4f * juce::jlimit (0.0f, 1.0f, options.sensitivity);
}

namespace
{
    /** Un analisis de una grabacion, de principio a fin. Cada etapa es un metodo y run() las encadena; lo que
        se pasan de una a otra son los miembros. */
    class Analysis
    {
    public:
        Analysis (const Recording& recordingToAnalyse, const AnalysisOptions& analysisOptions)
            : recording (recordingToAnalyse),
              options (analysisOptions),
              model (options.model != nullptr ? *options.model : NeuralClassifier::builtIn()),
              neural (options.neural && model.isValid()),
              references (ReferenceLibrary::get()),
              classifier (recording.sampleRate),
              falseHit (DrumAnalyzer::falseHitThreshold (options)),
              lowWindow ((juce::int64) (0.04 * recording.sampleRate))
        {
        }

        AnalysisResult run();
        /** Lo que queda de un analisis cortado a medias: solo las pistas de la red, si ya estaban enteras. */
        AnalysisResult abandoned()   { result.cancelled = true; return std::move (result); }

    private:
        bool report (float progress, const juce::String& what);
        void mixToMono();
        void findOnsets();
        bool separateIntoStems();
        void measureHits();
        void decideByGroups();
        void keepSingleFamily();
        void handleGhostNotes();
        void checkKicks();
        void setVelocities();
        void setAttackMargins();
        void separateLayers();
        bool buildContinuousStems();
        void addHitsFromStems();
        void listenToMix();
        void fuseWithSecondEar();
        void writeLayers (const std::map<DrumClass, juce::AudioBuffer<float>>& separated);

        float learnedNear (juce::int64 at, int family) const;
        void score (const Slice&, juce::int64 sincePrevious, HitFeatures&, NeuralClassifier::Output&, NeuralClassifier::Scores&) const;
        double lowEnergy (const Slice&) const;
        double medianLow (const std::vector<int>& members) const;
        int velocityFor (float peak) const;

        const Recording& recording;
        const AnalysisOptions& options;
        const NeuralClassifier::Model& model;
        const bool neural;
        const ReferenceLibrary& references;
        HitClassifier classifier;
        const float falseHit;
        const juce::int64 lowWindow;

        AnalysisResult result;
        int numSamples = 0, numChannels = 0;
        std::vector<float> mono, low;
        std::vector<juce::int64> onsets;

        // Detector por instrumento
        std::vector<OnsetNet::Onset> learned;
        OnsetNet::Features learnedFeatures;
        std::vector<float> learnedAct;   // probabilidad por trama y familia
        std::array<float, OnsetNet::numFamilies> learnedThresholds {};
        std::map<juce::int64, OnsetNet::Onset> learnedAdded;   // golpes que solo vio el detector (por su inicio)

        // Segundo oido: lo que oye en la mezcla y los golpes de cada familia
        HitListener::Heard inMix;
        std::array<std::vector<HitListener::Hit>, HitListener::numFamilies> heardHits;

        // Pistas de la red
        StemSeparator::Stems stems;
        bool haveStems = false;
        SeparationMode separation = SeparationMode::Off;
        bool singleSource = false;   // un solo instrumento: nada que separar
        std::vector<CoincidenceRepair::Hit> repairedHits;

        // Golpes
        std::vector<Slice> slices;
        std::vector<HitFeatures> features;
        std::vector<NeuralClassifier::Scores> scores;
        std::vector<NeuralClassifier::Output> outputs;
        std::vector<juce::int64> since;
        std::vector<SliceTrace> trace;   // lo que pasa con cada golpe (diagnostico, ver AnalysisOptions::trace)

        // Grupos de golpes iguales
        std::vector<Cluster> clusters;
        std::vector<Classification> decisions;
        std::vector<RhythmProfile> rhythms;
        std::vector<std::array<float, numDrumClasses>> means;
        std::vector<float> kickLevel;
        float maxPeak = 0.0f;
    };
}

bool Analysis::report (float progress, const juce::String& what)
{
    if (options.progress && ! options.progress (progress, what))
    {
        result.cancelled = true;
        return false;
    }
    return true;
}

void Analysis::mixToMono()
{
    const auto& audio = *recording.audio;
    numSamples = audio.getNumSamples();
    numChannels = audio.getNumChannels();

    mono.assign ((size_t) numSamples, 0.0f);
    for (int ch = 0; ch < numChannels; ++ch)
    {
        const float* src = audio.getReadPointer (ch);
        for (int i = 0; i < numSamples; ++i)
            mono[(size_t) i] += src[i] / (float) numChannels;
    }
}

/** La probabilidad mas alta de una familia en +-30 ms (0 sin detector). */
float Analysis::learnedNear (juce::int64 at, int family) const
{
    if (learnedAct.empty())
        return 0.0f;
    const auto reach = (juce::int64) (0.03 * recording.sampleRate);
    const int f0 = (int) juce::jmax ((juce::int64) 0, (at - reach) / learnedFeatures.hop);
    const int f1 = (int) juce::jmin ((juce::int64) learnedFeatures.frames - 1, (at + reach) / learnedFeatures.hop);
    float p = 0.0f;
    for (int f = f0; f <= f1; ++f)
        p = juce::jmax (p, learnedAct[(size_t) f * OnsetNet::numFamilies + (size_t) family]);
    return p;
}

/** Rasgos, salida de la red y puntuaciones de un trozo. */
void Analysis::score (const Slice& s, juce::int64 sincePrevious, HitFeatures& f, NeuralClassifier::Output& out, NeuralClassifier::Scores& sc) const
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

    // Las pistas de la red no cambian la clasificacion: con ellas (la parte de la pista
    // del kick al inicio del golpe), muchos kicks de maquina que la red no pone en su
    // pista pasaban a caja o crash y desaparecian del carril del kick (ver
    // docs/AUDITORIA_RONDA4.md). HQ las usa solo para separar capas (paso 4).

    if (options.learning != nullptr)
        options.learning->adjust (f, sc);
}

double Analysis::lowEnergy (const Slice& s) const
{
    double after = 0.0, before = 0.0;
    const auto len = juce::jmin (lowWindow, s.length);
    for (auto j = s.start; j < juce::jmin ((juce::int64) numSamples, s.start + len); ++j)
        after += (double) low[(size_t) j] * low[(size_t) j];
    for (auto j = juce::jmax ((juce::int64) 0, s.start - len); j < s.start; ++j)
        before += (double) low[(size_t) j] * low[(size_t) j];
    return juce::jmax (0.0, after - before);
}

double Analysis::medianLow (const std::vector<int>& members) const
{
    std::vector<double> v;
    for (int i : members) v.push_back (lowEnergy (slices[(size_t) i]));
    if (v.empty()) return 0.0;
    std::nth_element (v.begin(), v.begin() + (std::ptrdiff_t) (v.size() / 2), v.end());
    return v[v.size() / 2];
}

int Analysis::velocityFor (float peak) const
{
    const float db = juce::Decibels::gainToDecibels (peak / juce::jmax (1.0e-6f, maxPeak), -48.0f);
    return juce::jlimit (1, 127, (int) std::round (127.0f * (1.0f + db / 48.0f)));
}

void Analysis::findOnsets()
{
    onsets = OnsetDetector::detect (mono, recording.sampleRate, neural ? DrumAnalyzer::detectorSensitivity (options) : juce::jlimit (0.0f, 1.0f, options.sensitivity));

    // Detector por instrumento (red aprendida): ve golpes que suenan encima o justo despues
    // de otro (un hat bajo un kick, una caja fantasma tras un hat). La perilla de
    // sensibilidad mueve sus umbrales (0,5 = los elegidos al entrenar). En una pista de un
    // solo instrumento (STEM) no: no hay otros instrumentos que buscar (medido: en pistas de
    // tom o de caja solo anadia trozos falsos).
    learnedThresholds = OnsetNet::builtIn().thresholds;
    for (auto& t : learnedThresholds)
        t = juce::jlimit (0.05f, 0.95f, t * (1.5f - juce::jlimit (0.0f, 1.0f, options.sensitivity)));
    if (neural && OnsetNet::isAvailable() && options.separation != SeparationMode::Stem && (options.learnedOnsets || options.learnedLayers))
    {
        learnedFeatures = OnsetNet::analyse (mono.data(), numSamples, recording.sampleRate);
        learnedAct = OnsetNet::activations (OnsetNet::builtIn(), learnedFeatures);
        learned = OnsetNet::pick (learnedAct, learnedFeatures, learnedThresholds);
    }
    if (options.learnedOnsets && ! learned.empty())
    {
        // Golpes que el detector de inicios no vio (a mas de 30 ms de todos los suyos)
        const auto near = (juce::int64) (0.03 * recording.sampleRate);
        std::vector<juce::int64> added;
        for (const auto& o : learned)
        {
            if (((options.learnedOnsetFamilies >> o.family) & 1u) == 0)
                continue;
            const auto at = refineOnset (mono, o.sample, recording.sampleRate);
            bool close = false;
            for (auto v : onsets) close = close || std::abs (v - at) < near;
            for (auto v : added) close = close || std::abs (v - at) < near;
            if (! close && at < (juce::int64) numSamples)
            {
                added.push_back (at);
                learnedAdded[at] = o;
            }
        }
        onsets.insert (onsets.end(), added.begin(), added.end());
        std::sort (onsets.begin(), onsets.end());
    }
}

/** Union con el segundo oido. Elegido con 14 mezclas del usuario, la particion de validacion del Groove MIDI
    Dataset y 82 loops de cajas de ritmos; medido con otro material (docs/SEGUNDO_OIDO.md).
    Orden: kick, caja, hat, tom, platos. */
namespace SecondEar
{
    /** Desde que fuerza cuenta un golpe que solo oye el. */
    constexpr std::array<float, HitListener::numFamilies> add { 0.22f, 0.24f, 0.34f, 0.32f, 0.35f };
    constexpr float snareUnderKick = 0.16f;   // ahi es donde la separacion pierde cajas
    constexpr float snareOnCymbal = 0.5f;     // la campana de un ride le suena a caja
    /** Un instrumento que el analisis no ha encontrado en toda la grabacion necesita pruebas mas fuertes: en un
        loop solo de hats, sin nada con que comparar, los acentos le sonaban a caja. */
    constexpr float newInstrument = 3.0f;

    /** Por debajo de que probabilidad un golpe del analisis no es de verdad (0: nunca se quita). */
    constexpr std::array<float, HitListener::numFamilies> remove { 0.1f, 0.05f, 0.2f, 0.0f, 0.0f };

    /** Esa red no reconoce algunos sonidos (medido con 80 cajas de ritmos: 1 de cada 4 hats y 1 de cada 13 cajas;
        todos los kicks). Si no oye ni esta parte de los golpes de una familia, no se quita ninguno. */
    constexpr std::array<float, HitListener::numFamilies> knownShare { 0.0f, 0.25f, 0.25f, 0.0f, 0.0f };

    /** En un loop asi de electronico el analisis ya encuentra los kicks (se entreno con cajas de ritmos) y a esa
        red, que se entreno con canciones, otros golpes le suenan a kick: si hay al menos estos, no anade mas. Y un
        hat que el ritmo pide (otro antes y otro despues, a la misma distancia) no se quita aunque no lo oiga. */
    constexpr float machineLoop = 0.75f;
    constexpr int machineKicks = 3;

    /** Otros los confunde: un hat le suena a caja, una caja a kick. Se nota en que pasa en mas de esta parte de
        los golpes de ese instrumento (0: no se mira) y, en la caja, en que la oye mas floja que las de verdad:
        si todas caen bajo un kick, las oye igual de claras. */
    constexpr std::array<float, HitListener::numFamilies> confused { 0.8f, 0.5f, 0.0f, 0.0f, 0.0f };
    constexpr int confusedMinHits = 4;

    /** Un "hat" cerrado es un plato si lo oye claro como plato y casi nada como hat. Un hat abierto electronico
        tambien le suena a plato: esos no se cambian. Con una caja encima, un hat de verdad tambien: ahi solo se
        cambia si la mayoria de los que suenan solos en esa grabacion son platos. Y si son electronicos, no se
        cambia ninguno: 1 de cada 10 hats cerrados de caja de ritmos le suena a plato. */
    constexpr float cymbalSure = 0.4f, hatAgainstCymbal = 0.35f, electronicHat = 0.8f;
    /** Un plato con otro plato a esta distancia o menos (en negras) es un ride: 98 de cada 100 rides del Groove
        MIDI Dataset lo cumplen; el clasificador, en la mezcla, llamaba crash a casi la mitad. */
    constexpr double rideRepeats = 1.05;
}

void Analysis::listenToMix()
{
    if (! options.secondEar || ! neural || ! options.continuousStems || (options.separation != SeparationMode::Fast && options.separation != SeparationMode::HQ))
        return;

    inMix = HitListener::listen (mono.data(), numSamples, recording.sampleRate);
    const float knob = 1.5f - juce::jlimit (0.0f, 1.0f, options.sensitivity);
    for (int f = 0; f < HitListener::numFamilies; ++f)
        heardHits[(size_t) f] = HitListener::pick (inMix, f, (f == OnsetNet::Snare ? SecondEar::snareUnderKick : SecondEar::add[(size_t) f]) * knob);
}

/** Une lo que oye el segundo oido con los golpes del analisis (AnalysisOptions::secondEar). */
void Analysis::fuseWithSecondEar()
{
    if (! inMix.isValid())
        return;

    const double sr = recording.sampleRate;
    const auto samples = [sr] (double msec) { return (juce::int64) std::lround (msec * 0.001 * sr); };
    const float knob = 1.5f - juce::jlimit (0.0f, 1.0f, options.sensitivity);
    const auto attackOf = [] (const Slice& s) { return s.start + s.attack; };
    // La grabacion es un loop: el final esta pegado al principio
    const auto apart = [&] (juce::int64 a, juce::int64 b)
    {
        const auto d = std::abs (a - b);
        return juce::jmin (d, std::abs ((juce::int64) numSamples - d));
    };
    const auto hearing = [&] (juce::int64 at, int family)
    {
        const double seconds = (double) at / sr, whole = numSamples / sr, reach = 0.04;
        float p = inMix.near (seconds, family, reach);
        if (seconds < reach)
            p = juce::jmax (p, inMix.near (seconds + whole, family, reach));
        if (whole - seconds < reach)
            p = juce::jmax (p, inMix.near (seconds - whole, family, reach));
        return p;
    };

    // Ride o crash: lo que mas le suene al clasificador en ese golpe
    const auto cymbalAt = [&] (juce::int64 at)
    {
        Slice s;
        s.start = juce::jmax ((juce::int64) 0, at - samples (1.0));
        s.length = juce::jmin ((juce::int64) numSamples - s.start, samples (250.0));
        HitFeatures f;
        NeuralClassifier::Output out;
        NeuralClassifier::Scores sc;
        score (s, samples (250.0), f, out, sc);
        return sc[(size_t) DrumClass::Crash] > sc[(size_t) DrumClass::Ride] ? DrumClass::Crash : DrumClass::Ride;
    };
    const auto rename = [] (Slice& s, DrumClass cls, float confidence)
    {
        s.cls = cls;
        s.confidence = juce::jlimit (0.0f, 1.0f, confidence);
        s.midiNote = getInfo (cls).defaultMidiNote;
        s.group = 1000 + (int) cls;
        s.variant = DrumVariant::None;
        s.reference = -1;
        s.pitchHz = 0.0f;
    };

    std::vector<juce::int64> named;   // platos a los que se pone nombre aqui

    // --- Hats que son platos ------------------------------------------------------------------------
    {
        struct Doubt { size_t index; bool alone; float cymbal; };   // cymbal 0: es un hat
        std::vector<Doubt> doubts;
        std::array<int, 2> hats {}, cymbals {};   // acompanados, solos
        float electronic = 0.0f;
        int known = 0;
        for (size_t i = 0; i < slices.size(); ++i)
        {
            const auto& s = slices[i];
            if (HitListener::familyOf (s.cls) != OnsetNet::Hat || s.cls == DrumClass::OpenHat || s.userLabelled)
                continue;
            const auto at = attackOf (s);
            const bool alone = std::none_of (slices.begin(), slices.end(), [&] (const Slice& o)
                                             { return HitListener::familyOf (o.cls) != OnsetNet::Hat && apart (attackOf (o), at) < samples (30.0); });
            const float cymbal = hearing (at, OnsetNet::Cymbal);
            const bool is = cymbal >= SecondEar::cymbalSure && hearing (at, OnsetNet::Hat) < SecondEar::hatAgainstCymbal * cymbal;
            doubts.push_back ({ i, alone, is ? cymbal : 0.0f });
            ++hats[alone ? 1 : 0];
            cymbals[alone ? 1 : 0] += is ? 1 : 0;
            if (is && s.electronic >= 0.0f)
            {
                electronic += s.electronic;
                ++known;
            }
        }
        const size_t judge = hats[1] > 0 ? 1 : 0;   // los que suenan solos; si no hay, todos
        const bool most = 2 * cymbals[judge] > hats[judge];
        const bool drumMachine = known > 0 && electronic >= SecondEar::electronicHat * (float) known;
        for (const auto& d : doubts)
            if (d.cymbal > 0.0f && ! drumMachine && (d.alone || most))
            {
                auto& s = slices[d.index];
                rename (s, cymbalAt (attackOf (s)), d.cymbal);
                named.push_back (attackOf (s));
            }
    }

    // --- Golpes que no oye: lo que se cuela de otro instrumento, reverb, colas -------------------
    // Un plato o un hat abierto le pueden sonar a cualquiera de las dos familias
    const auto isHeard = [&] (const Slice& s, int f)
    {
        const float p = f == OnsetNet::Hat ? juce::jmax (hearing (attackOf (s), f), hearing (attackOf (s), OnsetNet::Cymbal)) : hearing (attackOf (s), f);
        return p >= SecondEar::remove[(size_t) f] * knob;
    };
    std::array<int, HitListener::numFamilies> total {}, heardOf {};
    std::vector<juce::int64> sureHats;
    float electronicSum = 0.0f;
    int electronicCount = 0;
    for (const auto& s : slices)
        if (const int f = HitListener::familyOf (s.cls); f >= 0)
        {
            const bool heard = isHeard (s, f);
            ++total[(size_t) f];
            heardOf[(size_t) f] += heard ? 1 : 0;
            if (f == OnsetNet::Hat && heard)
                sureHats.push_back (attackOf (s));
            if (f <= OnsetNet::Hat && s.electronic >= 0.0f)
            {
                electronicSum += s.electronic;
                ++electronicCount;
            }
        }
    const bool machine = electronicCount > 0 && electronicSum >= SecondEar::machineLoop * (float) electronicCount;
    const auto rhythmAsks = [&] (juce::int64 at)
    {
        auto before = std::numeric_limits<juce::int64>::max(), after = before;
        for (const auto h : sureHats)
        {
            const auto ahead = ((h - at) % numSamples + numSamples) % numSamples, behind = (numSamples - ahead) % numSamples;
            if (ahead > samples (40.0))  after = juce::jmin (after, ahead);
            if (behind > samples (40.0)) before = juce::jmin (before, behind);
        }
        return sureHats.size() >= 4 && std::abs (after - before) < samples (20.0);
    };
    std::vector<Slice> kept;
    for (const auto& s : slices)
    {
        const int f = HitListener::familyOf (s.cls);
        const auto at = attackOf (s);
        // Algunos hats no los oye ni cuando suenan solos (medido: en dos de 14 mezclas). Para que un hat sea
        // lo que se cuela de otro golpe tiene que haber otro golpe
        const auto source = [&] (const Slice& o) { return HitListener::familyOf (o.cls) != f && apart (attackOf (o), at) < samples (30.0); };
        const bool unreal = f >= 0 && ! s.userLabelled && ! isHeard (s, f)
                            && (float) heardOf[(size_t) f] >= SecondEar::knownShare[(size_t) f] * (float) total[(size_t) f]
                            && ! (f == OnsetNet::Hat && machine && rhythmAsks (at))
                            && (f != OnsetNet::Hat || std::any_of (slices.begin(), slices.end(), source));
        if (! unreal)
            kept.push_back (s);
    }
    result.heardRemoved = (int) (slices.size() - kept.size());
    slices = std::move (kept);

    // --- Golpes que el analisis no tiene ----------------------------------------------------------
    const auto ownKicks = std::count_if (slices.begin(), slices.end(), [] (const Slice& s) { return HitListener::familyOf (s.cls) == OnsetNet::Kick; });
    std::vector<Slice> added;
    for (int f = 0; f < HitListener::numFamilies; ++f)
    {
        const bool present = std::any_of (slices.begin(), slices.end(), [f] (const Slice& s) { return HitListener::familyOf (s.cls) == f; });
        std::vector<Slice> fresh;                                            // los de esta familia...
        std::vector<std::array<bool, HitListener::numFamilies>> freshWith;   // ...y con que suenan a la vez
        for (const auto& hit : heardHits[(size_t) f])
        {
            const auto at = juce::jlimit ((juce::int64) 0, (juce::int64) numSamples - 1, (juce::int64) std::llround (hit.seconds * sr));
            const Slice* host = nullptr;
            const Slice* neighbour = nullptr;
            bool have = false;
            std::array<bool, HitListener::numFamilies> with {};   // lo que ya suena en ese momento
            auto toHost = samples (30.0), toNeighbour = std::numeric_limits<juce::int64>::max();
            for (const auto& s : slices)
            {
                const auto d = apart (attackOf (s), at);
                const int g = HitListener::familyOf (s.cls);
                // Ya esta, o lo que oye es un sonido que esa red no conoce (una pandereta le suena a hat)
                if (d < samples (30.0))
                {
                    have = have || g == f || g < 0;
                    if (g >= 0)
                        with[(size_t) g] = true;
                }
                if (g == f && d < toNeighbour)
                {
                    toNeighbour = d;
                    neighbour = &s;
                }
                if (d < toHost)
                {
                    toHost = d;
                    host = &s;
                }
            }
            have = have || (f == OnsetNet::Kick && machine && ownKicks >= SecondEar::machineKicks);
            // Un hat y un plato, o una caja y un tom, a la vez casi siempre son el mismo golpe con dos nombres
            have = have || (f == OnsetNet::Hat && with[OnsetNet::Cymbal]) || (f == OnsetNet::Cymbal && with[OnsetNet::Hat])
                        || (f == OnsetNet::Tom && with[OnsetNet::Snare])
                        || (f == OnsetNet::Snare && with[OnsetNet::Tom] && hearing (at, OnsetNet::Tom) > hearing (at, OnsetNet::Snare));
            float needed = SecondEar::add[(size_t) f];
            if (f == OnsetNet::Snare)
                needed = with[OnsetNet::Kick] ? SecondEar::snareUnderKick : with[OnsetNet::Cymbal] ? SecondEar::snareOnCymbal : needed;
            if (have || hit.strength < needed * knob * (present ? 1.0f : SecondEar::newInstrument))
                continue;

            Slice s;
            if (host != nullptr)
            {
                s = *host;
                s.layerStart = 0;   // capa: su sitio en el buffer lo pone writeLayers
            }
            else
            {
                const auto attack = refineOnset (mono, at, sr) + samples (1.0);
                s.start = juce::jmax ((juce::int64) 0, attack - samples (5.0));
                s.attack = (int) (attack - s.start);
            }
            s.length = juce::jmin ((juce::int64) numSamples - s.start, samples (250.0));
            s.userLabelled = false;
            s.rebuiltFrom = -1;
            s.rebuiltLength = 0;

            // El mismo sonido que el golpe mas cercano de su familia
            constexpr std::array<DrumClass, HitListener::numFamilies> usual { DrumClass::Kick, DrumClass::Snare, DrumClass::ClosedHat, DrumClass::Tom, DrumClass::Ride };
            rename (s, f == OnsetNet::Cymbal ? cymbalAt (at) : neighbour != nullptr ? neighbour->cls : usual[(size_t) f], hearing (at, f));
            if (neighbour != nullptr)
            {
                s.velocity = neighbour->velocity;
                s.electronic = neighbour->electronic;
                if (neighbour->cls == s.cls)
                {
                    s.group = neighbour->group;
                    s.midiNote = neighbour->midiNote;
                    s.variant = neighbour->variant;
                    s.reference = neighbour->reference;
                    s.pitchHz = neighbour->pitchHz;
                }
            }
            fresh.push_back (s);
            freshWith.push_back (with);
        }

        // Lo que en realidad es otro instrumento que le suena a esta familia
        std::array<bool, HitListener::numFamilies> mistaken {};
        if (SecondEar::confused[(size_t) f] > 0.0f && ! fresh.empty())
        {
            const auto median = [] (std::vector<float> v)
            {
                if (v.empty()) return 0.0f;
                std::nth_element (v.begin(), v.begin() + (std::ptrdiff_t) (v.size() / 2), v.end());
                return v[v.size() / 2];
            };
            std::vector<float> own;
            for (const auto& s : slices)
                if (HitListener::familyOf (s.cls) == f)
                    own.push_back (hearing (attackOf (s), f));
            for (int g = 0; g < HitListener::numFamilies; ++g)
            {
                std::vector<float> there;
                int hits = 0;
                for (const auto& s : slices)
                {
                    const auto close = [&] (const Slice& o) { return HitListener::familyOf (o.cls) == f && apart (attackOf (o), attackOf (s)) < samples (30.0); };
                    if (g == f || HitListener::familyOf (s.cls) != g || std::any_of (slices.begin(), slices.end(), close))
                        continue;
                    there.push_back (hearing (attackOf (s), f));
                    hits += std::any_of (fresh.begin(), fresh.end(), close) ? 1 : 0;
                }
                mistaken[(size_t) g] = (int) there.size() >= SecondEar::confusedMinHits
                                       && (float) hits > SecondEar::confused[(size_t) f] * (float) there.size()
                                       && (f != OnsetNet::Snare || median (there) < median (own));
            }
        }
        for (size_t i = 0; i < fresh.size(); ++i)
        {
            bool mistake = false;
            for (size_t g = 0; g < mistaken.size(); ++g)
                mistake = mistake || (mistaken[g] && freshWith[i][g]);
            if (mistake)
                continue;
            if (f == OnsetNet::Cymbal)
                named.push_back (attackOf (fresh[i]));
            added.push_back (fresh[i]);
        }
    }
    result.heardAdded = (int) added.size();
    slices.insert (slices.end(), added.begin(), added.end());

    // --- Ride o crash: un ride se repite -----------------------------------------------------------
    const auto isCymbal = [] (const Slice& s) { return HitListener::familyOf (s.cls) == OnsetNet::Cymbal; };
    const auto reach = recording.bpm > 0.0 ? (juce::int64) (SecondEar::rideRepeats * recording.samplesPerQuarter()) : (juce::int64) 0;
    for (auto& s : slices)
        if (isCymbal (s) && std::find (named.begin(), named.end(), attackOf (s)) != named.end())
            for (const auto& o : slices)
            {
                const auto d = apart (attackOf (o), attackOf (s));
                if (isCymbal (o) && d > samples (50.0) && d <= reach)
                {
                    rename (s, DrumClass::Ride, s.confidence);
                    break;
                }
            }

    std::stable_sort (slices.begin(), slices.end(), [] (const Slice& a, const Slice& b) { return a.start < b.start; });
}

bool Analysis::separateIntoStems()
{
    const auto& audio = *recording.audio;

    // --- 0. Pistas de la red (modo HQ) --------------------------------------------
    separation = options.separation;
    singleSource = separation == SeparationMode::Stem;   // un solo instrumento: nada que separar
    if (singleSource)
        separation = SeparationMode::Off;

    if (separation == SeparationMode::HQ)
    {
        if (! StemSeparator::isModelAvailable())
        {
            result.note = juce::String::fromUTF8 ("falta el modelo HQ: se usó FAST");
            separation = SeparationMode::Fast;
        }
        else if (options.knownStems[0] != nullptr)
        {
            stems = options.knownStems;
            haveStems = true;
        }
        else
        {
            juce::String error;
            haveStems = StemSeparator::separate (audio, recording.sampleRate, stems,
                                                 [&] (float p) { return report (0.05f + 0.8f * p, "Separando (HQ)"); }, &error);
            if (result.cancelled)
                return false;
            if (haveStems)
            {
                result.stems = stems;
                result.note = juce::String::fromUTF8 (error.toRawUTF8());
            }
            if (! haveStems)
            {
                result.note = juce::String::fromUTF8 ("HQ falló (") + error + juce::String::fromUTF8 ("): se usó FAST");
                separation = SeparationMode::Fast;
            }
        }
    }

    // Los golpes que la red esconde en otra pista cuando suenan a la vez
    if (haveStems && options.repairCoincidences)
    {
        CoincidenceRepair::Heard mix;
        for (const auto& h : heardHits[OnsetNet::Snare]) mix.snares.push_back ((juce::int64) std::llround (h.seconds * recording.sampleRate));
        for (const auto& h : heardHits[OnsetNet::Hat])   mix.hats.push_back ((juce::int64) std::llround (h.seconds * recording.sampleRate));
        stems = CoincidenceRepair::repaired (stems, recording.sampleRate, recording.bpm, recording.quartersPerBar(), &repairedHits, inMix.isValid() ? &mix : nullptr);
    }

    return true;
}

void Analysis::measureHits()
{
    // --- 1. Rasgos y probabilidades de cada golpe ----------------------------------
    slices.reserve (onsets.size());



    for (size_t i = 0; i < onsets.size(); ++i)
    {
        Slice s;
        s.start = onsets[i];
        s.length = (i + 1 < onsets.size() ? onsets[i + 1] : (juce::int64) numSamples) - s.start;

        if (s.length <= 0)
            continue;

        Cancellation::check();
        const auto sincePrevious = s.start - (i > 0 ? onsets[i - 1] : (juce::int64) 0);
        HitFeatures f;
        NeuralClassifier::Output out;
        NeuralClassifier::Scores sc;
        score (s, sincePrevious, f, out, sc);

        // La red dice que no es un golpe (eco, cola, doble disparo): se une al anterior.
        if (neural && ! slices.empty() && out.notHit > falseHit
            && out.notHit > *std::max_element (out.classes.begin(), out.classes.end()))
        {
            auto& prev = slices.back();
            prev.length = s.start + s.length - prev.start;
            score (prev, since.back(), features.back(), outputs.back(), scores.back());
            trace.back().net = outputs.back().classes;
            trace.back().why = "red (se le unio un golpe falso)";
            ++result.falseHitsRemoved;
            continue;
        }

        SliceTrace t;
        t.net = out.classes;
        t.peak = f.peak;
        trace.push_back (t);

        features.push_back (f);
        outputs.push_back (out);
        scores.push_back (sc);
        since.push_back (sincePrevious);
        slices.push_back (s);
    }
}

void Analysis::decideByGroups()
{
    // --- 2. Decidir por grupos de golpes iguales ---------------------------------
    // En un loop el mismo sonido se repite: se promedian las puntuaciones de
    // todo el grupo (los golpes tapados por otros quedan corregidos por los
    // limpios) y se tiene en cuenta donde caen dentro del compas.
    // Grave profundo (por debajo de 90 Hz; a 180 Hz, donde vive el cuerpo de una caja, el
    // filtro ya quita 24 dB) y el grave NUEVO de un golpe: lo que hay en los 40 ms tras el
    // inicio menos lo que ya sonaba en los 40 ms de antes (la cola del kick anterior no
    // cuenta). Lo usan la decision de los grupos y el paso 2c.
    low = mono;
    for (int pass = 0; pass < 2; ++pass)
    {
        juce::IIRFilter lp;
        lp.setCoefficients (juce::IIRCoefficients::makeLowPass (recording.sampleRate, 90.0, 0.7071));
        lp.processSamples (low.data(), (int) low.size());
    }

    clusters = clusterHits (features);
    decisions.resize (clusters.size());
    rhythms.resize (clusters.size());
    means.resize (clusters.size());
    for (int g = 0; g < (int) clusters.size(); ++g)
    {
        const auto& cluster = clusters[(size_t) g];
        auto& mean = means[(size_t) g];
        mean = {};
        for (int i : cluster.members)
            for (size_t c = 0; c < mean.size(); ++c)
                mean[c] += scores[(size_t) i][c] / (float) cluster.members.size();

        if (cluster.members.size() >= 2 && recording.numerator % 2 == 0)
        {
            const auto rhythm = rhythmOf (cluster.members, slices, recording);
            rhythms[(size_t) g] = rhythm;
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

        decisions[(size_t) g] = decision;
    }

    // Un grupo que solo suena en los tiempos 2 y 4 no es el kick si otro grupo hace de
    // kick en los tiempos fuertes: es la caja (o palmas, aro) aunque la red dude por su
    // cuerpo grave. Con el kick y la caja por encima de 0,5, el kick ganaba siempre.
    if (neural)
        for (int g = 0; g < (int) clusters.size(); ++g)
        {
            auto& d = decisions[(size_t) g];
            const auto& rh = rhythms[(size_t) g];
            if (d.cls != DrumClass::Kick || clusters[(size_t) g].members.size() < 2 || rh.backbeat < 0.75f || rh.downbeat > 0.1f)
                continue;
            bool otherKick = false;
            for (int o = 0; o < (int) clusters.size(); ++o)
                otherKick = otherKick || (o != g && decisions[(size_t) o].cls == DrumClass::Kick && clusters[(size_t) o].members.size() >= 2
                                          && rhythms[(size_t) o].downbeat >= 0.4f);
            const auto& mean = means[(size_t) g];
            auto best = DrumClass::Snare;
            for (auto c : { DrumClass::Clap, DrumClass::Rim })
                if (mean[(size_t) c] > mean[(size_t) best]) best = c;

            // Pero si sus golpes traen el grave nuevo de un kick, son kick + caja (en 2 y 4
            // con kick a negras): siguen siendo kick, y la caja va de capa.
            double kickRef = 0.0;
            for (int o = 0; o < (int) clusters.size(); ++o)
                if (o != g && decisions[(size_t) o].cls == DrumClass::Kick && rhythms[(size_t) o].downbeat >= 0.4f)
                    kickRef = juce::jmax (kickRef, medianLow (clusters[(size_t) o].members));
            const bool hasKicks = kickRef > 0.0 && medianLow (clusters[(size_t) g].members) >= 0.4 * kickRef;

            if (otherKick && ! hasKicks && mean[(size_t) best] >= 0.3f)
            {
                d.cls = best;
                d.confidence = juce::jlimit (0.0f, 1.0f, mean[(size_t) best]);
            }
        }

    for (int g = 0; g < (int) clusters.size(); ++g)
    {
        const auto& cluster = clusters[(size_t) g];
        for (int i : cluster.members)
        {
            // Un golpe del grupo que por si solo apenas es de ese tipo (una caja sola dentro
            // de un grupo de kick + caja) se decide por su cuenta.
            auto decision = decisions[(size_t) g];
            int group = g;
            auto& tr = trace[(size_t) i];
            tr.cluster = g;
            tr.clusterSize = (int) cluster.members.size();
            tr.clusterDecision = decision.cls;
            tr.own = (neural ? decideNeural (scores[(size_t) i]) : HitClassifier::decide (scores[(size_t) i], features[(size_t) i])).cls;
            tr.why = cluster.members.size() >= 2 ? "grupo" : "solo";
            if (neural && cluster.members.size() >= 2)
            {
                const auto& own = scores[(size_t) i];
                const auto mine = decideNeural (own);
                // Kick frente a caja no se decide aqui: un kick + caja con poco kick para la red
                // seguiria siendo kick + caja. Lo decide el grave profundo (paso 2c).
                const bool kickVsSnare = decision.cls == DrumClass::Kick
                                      && (mine.cls == DrumClass::Snare || mine.cls == DrumClass::Clap || mine.cls == DrumClass::Rim);
                if (! kickVsSnare && own[(size_t) decision.cls] < 0.3f && mine.cls != decision.cls && mine.confidence >= 0.6f && ! sameFamily (mine.cls, decision.cls))
                {
                    decision = mine;
                    group = (int) clusters.size() + (int) mine.cls;   // los golpes sueltos del mismo tipo, juntos
                    tr.why = "propio (no es como su grupo)";
                }
            }

            auto& s = slices[(size_t) i];
            s.cls = decision.cls;
            s.confidence = decision.confidence;
            s.midiNote = HitClassifier::midiNoteFor (decision.cls, features[(size_t) i]);
            s.pitchHz = features[(size_t) i].lowPeakHz;
            s.group = group;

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
}

void Analysis::keepSingleFamily()
{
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
                trace[i].why = "stem: familia de la mayoria";
                s.midiNote = HitClassifier::midiNoteFor (best, features[(size_t) i]);
                if (neural)
                {
                    s.variant = NeuralClassifier::bestVariant (outputs[(size_t) i], best);
                    s.reference = references.isLoaded() ? references.nearest (outputs[(size_t) i].embedding, best) : -1;
                }
            }
        }
    }
}

void Analysis::handleGhostNotes()
{
    const auto& audio = *recording.audio;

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
                trace[i].why = "fantasma (suena como la caja)";
                ++result.ghostsRelabelled;
            }
        }

        // a2. Cajas suaves escondidas dentro de otro golpe (casi siempre un hat): el
        // detector no las ve y su sonido se quedaba en el carril de ese golpe. Con las
        // plantillas de la propia grabacion se quita el golpe (su caida) y se mira lo que
        // empieza a sonar despues: si se parece a la caja mas que a cualquier otro sonido,
        // es una nota fantasma y el golpe se corta ahi.
        if (! refs.empty())
        {
            LayerSeparator probe (audio, recording.sampleRate);
            std::set<DrumClass> present;
            for (size_t i = 0; i < slices.size(); ++i)
            {
                const auto& s = slices[i];
                present.insert (s.cls);
                if (scores[i][(size_t) s.cls] >= 0.6f && s.length >= (juce::int64) (0.05 * recording.sampleRate))
                    probe.addTemplate (s.cls, s.start, s.length);
                if ((s.cls == DrumClass::Snare || s.cls == DrumClass::Clap || s.cls == DrumClass::Rim) && s.length >= (juce::int64) (0.05 * recording.sampleRate))
                    probe.addBodyHit (s.cls, s.start, s.length);
            }
            for (const auto& r : refs)
                probe.buildBodyTemplate (r.cls);
            const std::vector<DrumClass> candidates (present.begin(), present.end());
            const float minGhost = juce::Decibels::decibelsToGain (-(30.0f + 40.0f * juce::jlimit (0.0f, 1.0f, options.sensitivity)));

            for (size_t j = 0; j < slices.size(); ++j)
            {
                const auto own = slices[j].cls;
                if (own == DrumClass::Snare || own == DrumClass::Clap || own == DrumClass::Rim || ! probe.hasTemplate (own))
                    continue;
                const auto hidden = probe.hiddenHits (slices[j].start, slices[j].length, own, candidates);
                for (auto it = hidden.rbegin(); it != hidden.rend(); ++it)
                {
                    // El candidato que mejor explica lo que sobra
                    size_t best = 0;
                    for (size_t k = 1; k < candidates.size(); ++k)
                        if (it->match[k] > it->match[best]) best = k;
                    const auto cls = candidates[best];
                    const Reference* r = nullptr;
                    for (const auto& ref : refs) if (ref.cls == cls) r = &ref;
                    const bool accept = r != nullptr && it->match[best] >= 0.75f && it->level[best] >= minGhost && it->level[best] <= 0.5f;
                    if (options.trace != nullptr)
                        options.trace->ghosts.push_back ({ it->at, 0.0f, it->level[best], 0.0f, it->match[best],
                                                           accept ? "escondida aceptada (" + getClassName (cls) + ")"
                                                                  : "escondida, rechazada: mejor " + getClassName (cls) + " " + juce::String (it->match[best], 2) });
                    if (! accept || it->at <= slices[j].start + (juce::int64) (0.03 * recording.sampleRate))
                        continue;

                    const auto o = it->at;
                    Slice g;
                    g.start = o;
                    g.length = slices[j].start + slices[j].length - o;
                    HitFeatures f;
                    NeuralClassifier::Output out;
                    NeuralClassifier::Scores sc;
                    score (g, o - slices[j].start, f, out, sc);
                    becomeGhost (g, *r, f);
                    g.pitchHz = f.lowPeakHz;
                    g.electronic = slices[j].electronic;
                    slices[j].length = o - slices[j].start;
                    slices.insert (slices.begin() + (std::ptrdiff_t) j + 1, g);
                    features.insert (features.begin() + (std::ptrdiff_t) j + 1, f);
                    outputs.insert (outputs.begin() + (std::ptrdiff_t) j + 1, out);
                    scores.insert (scores.begin() + (std::ptrdiff_t) j + 1, ghostScores (r->cls));
                    since.insert (since.begin() + (std::ptrdiff_t) j + 1, o - slices[j].start);
                    SliceTrace t;
                    t.net = out.classes;
                    t.peak = f.peak;
                    t.why = "fantasma escondida en otro golpe";
                    trace.insert (trace.begin() + (std::ptrdiff_t) j + 1, t);
                    ++result.ghostsAdded;
                }
            }
        }

        // b. Golpes suaves que el detector no vio (pase muy sensible).
        if (! refs.empty())
        {
            const auto sensitive = OnsetDetector::detect (mono, recording.sampleRate, 1.0f);
            // La perilla tambien decide lo suave que puede ser una fantasma: de -30 dB a -70 dB.
            const float minGhost = juce::Decibels::decibelsToGain (-(30.0f + 40.0f * juce::jlimit (0.0f, 1.0f, options.sensitivity)));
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
                {
                    if (options.trace != nullptr && ! close)
                        options.trace->ghosts.push_back ({ o, 0.0f, 0.0f, 0.0f, 0.0f, "fuera de un trozo" });
                    continue;
                }

                Slice g;
                g.start = o;
                g.length = slices[j].start + slices[j].length - o;
                HitFeatures f;
                NeuralClassifier::Output out;
                NeuralClassifier::Scores sc;
                score (g, o - slices[j].start, f, out, sc);

                float d = 0.0f;
                const auto* r = nearest (f, d);
                if (options.trace != nullptr)
                {
                    float netSnare = 0.0f;
                    for (auto c : { DrumClass::Snare, DrumClass::Clap, DrumClass::Rim }) netSnare = juce::jmax (netSnare, out.classes[(size_t) c]);
                    const juce::String verdict = r == nullptr ? "sin caja de referencia"
                                               : d >= options.ghostDistance ? "timbre lejos de la caja"
                                               : f.peak > 0.5f * r->peak ? "demasiado fuerte"
                                               : f.peak < minGhost * r->peak ? "demasiado suave"
                                               : neural && out.notHit > 0.5f ? "la red dice que no es golpe" : "aceptada";
                    options.trace->ghosts.push_back ({ o, d, r != nullptr ? f.peak / r->peak : 0.0f, out.notHit, netSnare, verdict });
                }
                if (r == nullptr || d >= options.ghostDistance || f.peak > 0.5f * r->peak || f.peak < minGhost * r->peak)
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
                SliceTrace t;
                t.net = out.classes;
                t.peak = f.peak;
                t.why = "fantasma nueva (el detector no la vio)";
                trace.insert (trace.begin() + (std::ptrdiff_t) j + 1, t);
                ++result.ghostsAdded;
            }
        }

        // c. Los golpes que solo vio el detector por instrumento conservan su familia: la red
        // por trozos los llamaba a veces de otra forma (medido en el GMD: las cajas nuevas
        // salian como kick o tom, y los hats nuevos como caja). Una caja es la de la
        // grabacion (como nota fantasma); un hat, el hat de la grabacion.
        if (! learnedAdded.empty())
        {
            int closed = 0, open = 0, shaker = 0;
            for (const auto& s : slices)
            {
                closed += s.cls == DrumClass::ClosedHat ? 1 : 0;
                open += s.cls == DrumClass::OpenHat ? 1 : 0;
                shaker += s.cls == DrumClass::Shaker ? 1 : 0;
            }
            const auto hatClass = shaker > closed && shaker > open ? DrumClass::Shaker : open > closed ? DrumClass::OpenHat : DrumClass::ClosedHat;
            for (size_t i = 0; i < slices.size(); ++i)
            {
                const auto it = learnedAdded.find (slices[i].start);
                if (it == learnedAdded.end())
                    continue;
                auto& s = slices[i];
                const bool snareFamily = s.cls == DrumClass::Snare || s.cls == DrumClass::Clap || s.cls == DrumClass::Rim;
                if (it->second.family == OnsetNet::Snare && ! snareFamily)
                {
                    float d = 0.0f;
                    if (const auto* r = nearest (features[i], d))
                    {
                        becomeGhost (s, *r, features[i]);
                        scores[i] = ghostScores (r->cls);
                        trace[i].why = "golpe del detector por instrumento (caja)";
                    }
                }
                else if (it->second.family == OnsetNet::Hat && ! sameFamily (s.cls, DrumClass::ClosedHat))
                {
                    s.cls = hatClass;
                    s.confidence = 0.5f;
                    s.midiNote = HitClassifier::midiNoteFor (hatClass, features[i]);
                    s.group = (int) clusters.size() + (int) hatClass;
                    s.variant = DrumVariant::None;
                    s.reference = -1;
                    scores[i] = ghostScores (hatClass);   // ni capas ni plantilla
                    trace[i].why = "golpe del detector por instrumento (hat)";
                }
            }
        }
    }
}

void Analysis::checkKicks()
{
    // --- 2c. Hay kick de verdad? -----------------------------------------------------
    // Una caja con mucho cuerpo, o una caja sola dentro de un grupo de kick + caja,
    // puede salir como kick (y luego partirse en kick + caja, con el cuerpo de la caja en
    // el kick). El kick se oye en los graves profundos, por debajo de 90 Hz, donde el
    // cuerpo de una caja casi no llega (a 180 Hz el filtro ya quita 24 dB): se mide esa
    // energia en los primeros 40 ms y se compara con la de los kicks limpios de la
    // propia grabacion. No decide por el rango de frecuencias en general: solo si a un
    // golpe que tambien suena a caja le falta el kick que tienen los kicks de verdad.
    kickLevel.assign (slices.size(), -1.0f);
    if (neural && ! slices.empty())
    {
        auto snareScore = [&] (size_t i)
        {
            return juce::jmax (scores[i][(size_t) DrumClass::Snare], scores[i][(size_t) DrumClass::Clap], scores[i][(size_t) DrumClass::Rim]);
        };

        // Parte del golpe que es grave profundo: grave frente a la energia por debajo de
        // 2 kHz de sus primeros 40 ms (asi un hat encima no lo diluye; y todo el grave, no
        // solo el nuevo: un kick pegado a otro tiene poco grave nuevo). Una caja sobre la
        // cola de un kick tambien sale con grave: por eso abajo, con kicks de referencia,
        // basta con que la red apenas la oiga como kick. Medido con BeatShufflerAudit
        // ("graves") en los samples de prueba: kicks, mediana 0,26 (con un hat encima,
        // 0,24); cajas 0,006; el 75 % de las cajas mas graves, 0,015 o menos.
        std::vector<float> below2k = mono;
        for (int pass = 0; pass < 2; ++pass)
        {
            juce::IIRFilter lp;
            lp.setCoefficients (juce::IIRCoefficients::makeLowPass (recording.sampleRate, 2000.0, 0.7071));
            lp.processSamples (below2k.data(), (int) below2k.size());
        }
        auto deepShare = [&] (const Slice& s)
        {
            double lo = 0.0, all = 0.0;
            for (auto j = s.start; j < juce::jmin ((juce::int64) numSamples, s.start + juce::jmin (lowWindow, s.length)); ++j)
            {
                lo += (double) low[(size_t) j] * low[(size_t) j];
                all += (double) below2k[(size_t) j] * below2k[(size_t) j];
            }
            return lo / juce::jmax (1.0e-12, all);
        };

        // Referencia: el grave nuevo de lo que se llama kick (percentil 75: los kicks de
        // verdad, tambien los de kick + caja, mandan sobre algun kick mal puesto). Solo
        // vale si hay algun kick claro (la red lo da como kick y no como caja): en un stem
        // de caja los unicos "kicks" pueden ser cajas con cuerpo, y se compararian consigo
        // mismas. (El grave profundo no sirve para decidir si un kick es claro: algunos
        // kicks agudos o de clic apenas tienen grave por debajo de 90 Hz.)
        std::vector<double> refs;
        bool cleanKick = false;
        for (size_t i = 0; i < slices.size(); ++i)
            if (slices[i].cls == DrumClass::Kick)
            {
                refs.push_back (lowEnergy (slices[i]));
                cleanKick = cleanKick || (scores[i][(size_t) DrumClass::Kick] >= 0.5f && snareScore (i) < 0.4f);
            }

        const bool relative = cleanKick && refs.size() >= 3;
        double ref = 1.0e-12;
        if (relative)
        {
            const auto q = (size_t) (0.75 * (double) (refs.size() - 1));
            std::nth_element (refs.begin(), refs.begin() + (std::ptrdiff_t) q, refs.end());
            ref = juce::jmax (1.0e-12, refs[q]);
        }

        for (size_t i = 0; i < slices.size(); ++i)
        {
            auto& s = slices[i];
            const bool snareLike = snareScore (i) >= 0.4f || s.cls == DrumClass::Snare || s.cls == DrumClass::Clap || s.cls == DrumClass::Rim;
            // Sin kick claro, tambien los "kicks" de los que la red duda. Con kicks claros no:
            // un hat encima diluye la parte grave (medido: kick+hat perdia kicks).
            const bool doubtful = ! relative && s.cls == DrumClass::Kick && s.confidence < 0.5f;
            if (! snareLike && ! doubtful)
                continue;
            if (relative && snareLike)
                kickLevel[i] = (float) (lowEnergy (s) / ref);

            // Le falta el grave nuevo de los kicks de la grabacion (y ademas casi no tiene
            // grave, o la red apenas lo oye como kick: un kick que suena sobre la cola de otro
            // tiene poco grave nuevo pero mucho grave) o, sin un kick claro con el que
            // comparar, su propio grave profundo no llega al 3 % (no depende del volumen: un
            // kick suave sigue siendo grave). Nunca si la red lo da claramente como kick (0,7
            // o mas: con 0,6 se perdian kicks de kick + hat; con 0,7, ninguno).
            const float kickScore = scores[i][(size_t) DrumClass::Kick];
            const bool noKick = kickScore < 0.7f
                             && (relative ? kickLevel[i] < options.kickPresence && (deepShare (s) < 0.05 || kickScore < 0.4f)
                                          : deepShare (s) < 0.03);
            if (s.cls == DrumClass::Kick && noKick)
            {
                auto best = DrumClass::Snare;
                if (snareLike)
                {
                    for (auto c : { DrumClass::Clap, DrumClass::Rim })
                        if (scores[i][(size_t) c] > scores[i][(size_t) best]) best = c;
                }
                else
                {
                    for (int c = 0; c < numDrumClasses; ++c)
                        if ((DrumClass) c != DrumClass::Kick && scores[i][(size_t) c] > scores[i][(size_t) best]) best = (DrumClass) c;
                }
                s.cls = best;
                s.confidence = juce::jlimit (0.0f, 1.0f, scores[i][(size_t) best]);
                s.midiNote = HitClassifier::midiNoteFor (best, features[i]);
                s.group = (int) clusters.size() + (int) best;
                s.variant = NeuralClassifier::bestVariant (outputs[i], best);
                s.reference = references.isLoaded() ? references.nearest (outputs[i].embedding, best) : -1;
                trace[i].why = "sin grave de kick nuevo";
                ++result.kicksRelabelled;
            }
        }
    }
}

void Analysis::setVelocities()
{
    // --- 3. Velocidad MIDI relativa al golpe mas fuerte (curva suave en dB) -----
    maxPeak = 0.0f;
    for (const auto& f : features)
        maxPeak = juce::jmax (maxPeak, f.peak);


    for (size_t i = 0; i < slices.size(); ++i)
        slices[i].velocity = velocityFor (features[i].peak);
}

void Analysis::setAttackMargins()
{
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

    for (size_t i = 0; i < slices.size() && i < trace.size(); ++i)
    {
        trace[i].start = slices[i].start;
        trace[i].attack = slices[i].attack;
        trace[i].cls = slices[i].cls;
        trace[i].scores = scores[i];
    }
}

void Analysis::separateLayers()
{
    const auto& audio = *recording.audio;

    // --- 4. Separar los golpes con capas -------------------------------------------
    if (separation != SeparationMode::Off && neural)
    {
        // Capas de cada golpe: otros tipos con probabilidad >= 0,5 (de otra familia). Un
        // sonido que no suena solo en ninguna parte de la grabacion necesita mas
        // seguridad (0,8): si no, un kick + caja + hat se inventaba un tom debajo.
        std::set<DrumClass> soundsAlone;
        for (const auto& s : slices)
            soundsAlone.insert (s.cls);

        // Pico del grave (< 90 Hz, tramos de 10 ms) entre 10 y 80 ms tras el ataque, y cuanto sube
        // sobre el minimo entre -10 y +30 ms (la cola de lo anterior solo baja). Un kick bajo una
        // caja puede llegar tarde y mas suave que los kicks solos; el grave nuevo de los primeros
        // 40 ms no lo veia (medido en un loop real de disco: kicks bajo la caja de -3,6 a -5,1 dB
        // frente a sus kicks, subiendo 11-18 dB; cajas solas de tres loops, de -15 a -39 dB).
        std::vector<float> lowPeak (slices.size(), 0.0f), lowRise (slices.size(), 0.0f);
        {
            const auto block = (juce::int64) (0.01 * recording.sampleRate);
            auto blockEnergy = [&] (juce::int64 from)
            {
                double e = 0.0;
                for (auto j = juce::jmax ((juce::int64) 0, from); j < juce::jmin ((juce::int64) numSamples, from + block); ++j)
                    e += (double) low[(size_t) j] * low[(size_t) j];
                return e + 1.0e-12;
            };
            for (size_t i = 0; i < slices.size(); ++i)
            {
                const auto at = slices[i].start + slices[i].attack;
                double peak = 0.0, trough = 1.0e30;
                for (int k = 1; k < 8; ++k) peak = juce::jmax (peak, blockEnergy (at + k * block));
                for (int k = -1; k < 3; ++k) trough = juce::jmin (trough, blockEnergy (at + k * block));
                lowPeak[i] = (float) peak;
                lowRise[i] = (float) (10.0 * std::log10 (peak / trough));
            }
        }
        // Medios y agudos (300 Hz - 5 kHz) frente al grave (< 150 Hz) en los primeros 40 ms de cada
        // kick: una caja encima de un kick los sube mucho.
        std::vector<float> midShare (slices.size(), 0.0f);
        if (! learnedAct.empty())
        {
            std::vector<float> mid = mono, bass = mono;
            for (int pass = 0; pass < 2; ++pass)
            {
                juce::IIRFilter hp, lp, lb;
                hp.setCoefficients (juce::IIRCoefficients::makeHighPass (recording.sampleRate, 300.0, 0.7071));
                lp.setCoefficients (juce::IIRCoefficients::makeLowPass (recording.sampleRate, 5000.0, 0.7071));
                lb.setCoefficients (juce::IIRCoefficients::makeLowPass (recording.sampleRate, 150.0, 0.7071));
                hp.processSamples (mid.data(), (int) mid.size());
                lp.processSamples (mid.data(), (int) mid.size());
                lb.processSamples (bass.data(), (int) bass.size());
            }
            for (size_t i = 0; i < slices.size(); ++i)
            {
                if (slices[i].cls != DrumClass::Kick) continue;
                double em = 0.0, eb = 0.0;
                const auto at = slices[i].start + slices[i].attack;
                for (auto j = at; j < juce::jmin ((juce::int64) numSamples, at + lowWindow); ++j)
                {
                    em += (double) mid[(size_t) j] * mid[(size_t) j];
                    eb += (double) bass[(size_t) j] * bass[(size_t) j];
                }
                midShare[i] = (float) (em / (eb + 1.0e-12));
            }
        }
        // Si un golpe tiene 4 veces (6 dB) esa proporcion frente a los de su grupo (o, si son menos
        // de 2, todos los de su tipo): el valor frente a la mediana, o 0 si no hay con que comparar.
        auto contrast = [&] (size_t i, const std::vector<float>& ratio)
        {
            std::vector<float> same, all;
            for (size_t k = 0; k < slices.size(); ++k)
                if (k != i && slices[k].cls == slices[i].cls)
                {
                    all.push_back (ratio[k]);
                    if (slices[k].group == slices[i].group) same.push_back (ratio[k]);
                }
            auto& ref = same.size() >= 2 ? same : all;
            if (ref.size() < 2)
                return 0.0f;
            std::nth_element (ref.begin(), ref.begin() + (std::ptrdiff_t) (ref.size() / 2), ref.end());
            const float median = ref[ref.size() / 2];
            return median > 0.0f ? ratio[i] / median : 0.0f;
        };
        DrumClass snareClass = DrumClass::Snare;   // la caja de la grabacion (caja, palmas o aro)
        {
            int snares = 0, claps = 0, rims = 0;
            for (const auto& s : slices)
            {
                snares += s.cls == DrumClass::Snare ? 1 : 0;
                claps += s.cls == DrumClass::Clap ? 1 : 0;
                rims += s.cls == DrumClass::Rim ? 1 : 0;
            }
            snareClass = claps > snares && claps >= rims ? DrumClass::Clap : rims > snares ? DrumClass::Rim : DrumClass::Snare;
        }

        float kickPeakRef = 0.0f;   // pico del grave tipico de los kicks claros de la grabacion
        {
            std::vector<float> v;
            for (size_t i = 0; i < slices.size(); ++i)
                if (slices[i].cls == DrumClass::Kick && scores[i][(size_t) DrumClass::Kick] >= 0.5f)
                    v.push_back (lowPeak[i]);
            if (v.size() >= 2)
            {
                std::nth_element (v.begin(), v.begin() + (std::ptrdiff_t) (v.size() / 2), v.end());
                kickPeakRef = v[v.size() / 2];
            }
        }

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
                if (cls == DrumClass::Kick && kickLevel[i] >= 0.0f && kickLevel[i] < options.kickPresence)
                    continue;   // suena a caja y no tiene el grave de un kick: no lleva kick debajo
                cand.push_back ({ scores[i][(size_t) c], cls });
            }
            // Al reves: una caja (o palmas, aro) con un grave nuevo como el de los kicks de la
            // grabacion lleva un kick debajo aunque la red lo vea poco (la caja tapa el kick).
            // Hacen falta las dos pruebas: una caja grave puede tener grave por debajo de 90 Hz.
            const bool snareMain = slices[i].cls == DrumClass::Snare || slices[i].cls == DrumClass::Clap || slices[i].cls == DrumClass::Rim;
            const bool kickCandidate = std::any_of (cand.begin(), cand.end(), [] (const auto& c) { return c.second == DrumClass::Kick; });
            // Tambien con el pico del grave: sube 6 dB sobre lo que ya sonaba y llega a -6 dB de los
            // kicks de la grabacion (y la red lo oye como kick, 0,15). Medido: kicks bajo la caja de un
            // loop real de disco, de -3,6 a -5,1 dB; con -12 dB, y con el detector por instrumento en
            // vez de la red, la auditoria inventaba kicks en cajas graves (del 2-5 al 6-11 %).
            const bool deepKick = kickPeakRef > 0.0f && lowPeak[i] >= 0.25f * kickPeakRef && lowRise[i] >= 6.0f;
            if (snareMain && ! kickCandidate)
                trace[i].layers.push_back ({ DrumClass::Count, "kick bajo caja: grave nuevo " + juce::String (kickLevel[i], 2) + ", pico del grave "
                                                 + juce::String (kickPeakRef > 0.0f ? 10.0f * std::log10 (lowPeak[i] / kickPeakRef) : -120.0f, 1) + " dB, sube "
                                                 + juce::String (lowRise[i], 1) + " dB, red " + juce::String (scores[i][(size_t) DrumClass::Kick], 2),
                                             0.0f, 0.0f, false });
            if (snareMain && ! kickCandidate && scores[i][(size_t) DrumClass::Kick] >= 0.15f && (kickLevel[i] >= options.kickLayer || deepKick))
                cand.push_back ({ juce::jmin (0.99f, 0.5f + 0.5f * juce::jmax (kickLevel[i], deepKick ? 0.5f : 0.0f)), DrumClass::Kick });

            // Una caja encima de un kick que la red no oye: el detector por instrumento la ve y el golpe
            // tiene 6 dB mas de medios y agudos (frente a su grave) que los kicks de su mismo sonido. El
            // detector solo no basta: en kicks solos con cuerpo da caja 0,64-0,73 (medido en un loop real).
            const bool snareCandidate = std::any_of (cand.begin(), cand.end(), [] (const auto& c)
                                                     { return c.second == DrumClass::Snare || c.second == DrumClass::Clap || c.second == DrumClass::Rim; });
            if (slices[i].cls == DrumClass::Kick && ! snareCandidate && options.learnedLayers)
            {
                const float learnedSnare = learnedNear (slices[i].start + slices[i].attack, OnsetNet::Snare);
                if (learnedSnare >= learnedThresholds[OnsetNet::Snare])
                {
                    const float c = contrast (i, midShare);
                    if (c >= 4.0f)
                        cand.push_back ({ learnedSnare, snareClass });
                    else
                        trace[i].layers.push_back ({ snareClass, "caja sobre kick: no (medios frente a los kicks de su sonido)", learnedSnare, c, false });
                }
            }

            std::sort (cand.rbegin(), cand.rend());
            for (size_t k = 0; k < cand.size() && extras[i].size() < 2; ++k)
            {
                bool clash = false;
                for (auto e : extras[i]) clash = clash || sameFamily (e, cand[k].second);
                if (! clash)
                    extras[i].push_back (cand[k].second);
                const auto c = cand[k].second;
                const bool weak = scores[i][(size_t) c] < 0.5f;
                trace[i].layers.push_back ({ c, snareMain && c == DrumClass::Kick && weak ? "kick bajo caja (grave nuevo)"
                                              : slices[i].cls == DrumClass::Kick && c == snareClass && weak ? "caja sobre kick (detector y medios)" : "red",
                                             cand[k].first, 0.0f, ! clash });
            }
        }

        // Un hat que empieza a la vez que un kick, un tom o una caja (detector por instrumento) es
        // una capa de ese golpe. La prueba con plantillas de mas abajo no lo veia cuando el kick
        // tiene agudo propio (A1 en docs/DIAGNOSTICO_RONDA5.md). Ademas, ese golpe ya no cuenta
        // como golpe "limpio" para la plantilla del kick (A2).
        std::vector<bool> learnedHatOnly (slices.size(), false);   // su unica capa es el hat del detector
        if (options.learnedLayers && ! learned.empty())
        {
            // El hat de la grabacion: el tipo de su familia que mas suena (cerrado si no hay)
            int closed = 0, open = 0, shaker = 0;
            for (const auto& s : slices)
            {
                closed += s.cls == DrumClass::ClosedHat ? 1 : 0;
                open += s.cls == DrumClass::OpenHat ? 1 : 0;
                shaker += s.cls == DrumClass::Shaker ? 1 : 0;
            }
            const auto hatClass = shaker > closed && shaker > open ? DrumClass::Shaker : open > closed ? DrumClass::OpenHat : DrumClass::ClosedHat;
            const auto window = (juce::int64) (0.025 * recording.sampleRate);
            auto snareLike = [] (DrumClass c) { return c == DrumClass::Snare || c == DrumClass::Clap || c == DrumClass::Rim; };
            std::vector<float> hatP (slices.size(), -1.0f);   // >= 0: el detector ve un hat al empezar; -1: no; -2: no se mira
            for (size_t i = 0; i < slices.size(); ++i)
            {
                const auto& s = slices[i];
                const bool body = s.cls == DrumClass::Kick || s.cls == DrumClass::Tom || snareLike (s.cls);
                bool hasHat = false;
                for (auto e : extras[i]) hasHat = hasHat || sameFamily (e, DrumClass::ClosedHat);
                if (! body || hasHat)
                {
                    hatP[i] = -2.0f;
                    continue;
                }
                const auto at = s.start + s.attack;
                for (const auto& o : learned)
                    if (o.family == OnsetNet::Hat && std::abs (o.sample - at) <= window)
                        hatP[i] = juce::jmax (hatP[i], o.probability);
            }

            // Cajas (palmas, aros): el ruido de una caja electronica se parece a un hat. Si las cajas de
            // su mismo sonido en las que el detector no ve hat tienen el mismo agudo (5-16 kHz frente
            // a su cuerpo, primeros 30 ms), no lleva hat (medido: hat inventado en el 8 % de las cajas
            // solas de maquinas no vistas, y en 2 de las 4 cajas del loop de la prueba de interfaz).
            std::vector<float> highShare (slices.size(), 0.0f);
            {
                std::vector<float> hi = mono, lo = mono;
                for (int pass = 0; pass < 2; ++pass)
                {
                    juce::IIRFilter hp, lp;
                    hp.setCoefficients (juce::IIRCoefficients::makeHighPass (recording.sampleRate, 5000.0, 0.7071));
                    lp.setCoefficients (juce::IIRCoefficients::makeLowPass (recording.sampleRate, 2000.0, 0.7071));
                    hp.processSamples (hi.data(), (int) hi.size());
                    lp.processSamples (lo.data(), (int) lo.size());
                }
                const auto span = (juce::int64) (0.03 * recording.sampleRate);
                for (size_t i = 0; i < slices.size(); ++i)
                {
                    if (hatP[i] < -1.5f || ! snareLike (slices[i].cls)) continue;
                    double eh = 0.0, el = 0.0;
                    const auto from = slices[i].start + slices[i].attack;
                    for (auto j = from; j < juce::jmin ((juce::int64) numSamples, from + span); ++j)
                    {
                        eh += (double) hi[(size_t) j] * hi[(size_t) j];
                        el += (double) lo[(size_t) j] * lo[(size_t) j];
                    }
                    highShare[i] = (float) (eh / (el + 1.0e-12));
                }
            }

            for (size_t i = 0; i < slices.size(); ++i)
            {
                if (hatP[i] < 0.0f || extras[i].size() >= 2)
                    continue;
                bool accept = true;
                if (snareLike (slices[i].cls))
                {
                    // Las de su grupo (su mismo sonido); si no hay ninguna, las de su tipo (al menos 2)
                    std::vector<float> plain, sameType;
                    for (size_t k = 0; k < slices.size(); ++k)
                        if (hatP[k] > -1.5f && hatP[k] < 0.0f && slices[k].cls == slices[i].cls)
                            (slices[k].group == slices[i].group ? plain : sameType).push_back (highShare[k]);
                    if (plain.empty() && sameType.size() >= 2)
                        plain = sameType;
                    if (! plain.empty())
                    {
                        std::nth_element (plain.begin(), plain.begin() + (std::ptrdiff_t) (plain.size() / 2), plain.end());
                        accept = highShare[i] >= 2.0f * plain[plain.size() / 2];   // 3 dB mas de agudo
                    }
                }
                trace[i].layers.push_back ({ hatClass, accept ? "detector por instrumento" : "detector por instrumento: el mismo agudo que sus cajas sin hat",
                                             hatP[i], 0.0f, accept });
                if (accept)
                {
                    learnedHatOnly[i] = extras[i].empty();
                    extras[i].push_back (hatClass);
                }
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
            // Si un tipo se queda con menos de 2 golpes limpios, tambien valen los que solo llevan el
            // hat que vio el detector: sin plantilla no se podia separar ni buscar ese sonido debajo
            // de otro (medido: palmas perdidas en kick + palmas cuando todas llevaban hat).
            for (int pass = 0; pass < 2; ++pass)
                for (int i : order)
                {
                    const auto& s = slices[(size_t) i];
                    const bool eligible = pass == 0 ? extras[(size_t) i].empty()
                                                    : learnedHatOnly[(size_t) i] && separator.templateCount (s.cls) < 2;
                    const auto offset = s.analysisOffset (recording.sampleRate);   // desde el ataque, como el analisis
                    if (eligible && scores[(size_t) i][(size_t) s.cls] >= 0.6f
                        && s.length - offset >= (juce::int64) (0.05 * recording.sampleRate))
                    {
                        separator.addTemplate (s.cls, s.start + offset, s.length - offset);
                        trace[(size_t) i].separation = "plantilla de " + getClassName (s.cls) + (pass == 1 ? " (con el hat del detector)" : "");
                    }
                }
        }

        if (options.trace != nullptr)
            for (int c = 0; c < numDrumClasses; ++c)
                options.trace->templates[(size_t) c] = separator.templateCount ((DrumClass) c);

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
                {
                    trace[i].layers.push_back ({ DrumClass::Count, extras[i].size() >= 2 ? "no se buscaron mas capas: ya tiene 2" : "no se buscaron capas: su tipo no tiene plantilla", 0.0f, 0.0f, false });
                    continue;
                }

                std::vector<DrumClass> classes { s.cls };
                for (auto e : extras[i]) classes.push_back (e);
                const size_t fixedCount = classes.size();
                for (auto c : layerable)
                {
                    bool clash = c == s.cls || separator.templateCount (c) < 2;
                    for (auto e : classes) clash = clash || sameFamily (e, c);
                    if (! clash)
                        classes.push_back (c);
                    else if (c != s.cls && (c == DrumClass::ClosedHat || c == DrumClass::OpenHat))
                        trace[i].layers.push_back ({ c, separator.templateCount (c) < 2 ? "no probado: menos de 2 plantillas de " + getClassName (c)
                                                                                         : "no probado: ya hay una capa de su familia", 0.0f, 0.0f, false });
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
                    float match = 0.0f;
                    if (lowMain && high)
                    {
                        // Agudo sobre grave: solo los agudos, y con el espectro de ese sonido
                        // (algo menos exigente donde el ritmo del hat dice que deberia estar).
                        const auto hp = separator.highPresence (s.start + offset, c);
                        const bool expected = steadyHats.count (c) != 0 && onGrid (s.start + s.attack, 0.0);
                        value = hp.match >= options.layerMatch - (expected ? 0.1f : 0.0f) ? hp.level : 0.0f;
                        match = hp.match;
                    }
                    if (value >= options.layerPresence)
                        found.push_back ({ value, c });
                    trace[i].layers.push_back ({ c, lowMain && high ? "agudo sobre grave (plantilla)" : "presencia (plantillas)", value, match, false });
                }
                std::sort (found.rbegin(), found.rend());
                for (const auto& [v, c] : found)
                {
                    bool clash = extras[i].size() >= 2;
                    for (auto e : extras[i]) clash = clash || sameFamily (e, c);
                    if (! clash)
                    {
                        extras[i].push_back (c);
                        for (auto& l : trace[i].layers)
                            if (l.cls == c && ! l.why.startsWith ("red") && ! l.why.startsWith ("kick bajo")) l.added = true;
                    }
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

            // HQ: un kick con caja que no se puede separar con plantillas (los dos nunca suenan
            // solos) sale de las pistas de la red, si cada sonido tiene su pista y no hace
            // falta separar caja de hat cerrado (la red los mezcla).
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
            auto fromStems = [&]
            {
                parts.clear();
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
            };
            auto fromTemplates = [&]
            {
                // Los sonidos sin golpes limpios en la grabacion (sin plantilla) se quedan
                // dentro de la capa principal; los demas se separan igual (kick + palmas
                // siempre juntos y un hat encima: sale el hat). Uno de ellos (kick o tom)
                // puede ir sin plantilla: se queda con el grave que sobra al quitar los
                // demas (ver LayerSeparator::separate).
                std::vector<DrumClass> separable;
                bool residualUsed = false;
                for (size_t k = 0; k < classes.size(); ++k)
                {
                    // Sin plantilla, como resto: un grave, o una caja sobre un grave (ver LayerSeparator::separate)
                    const bool residualClass = classes[k] == DrumClass::Kick || classes[k] == DrumClass::Tom || classes[k] == DrumClass::Snare
                                            || classes[k] == DrumClass::Clap || classes[k] == DrumClass::Rim;
                    if (separator.hasTemplate (classes[k]))
                        separable.push_back (classes[k]);
                    else if (residualClass && ! residualUsed)
                    {
                        separable.push_back (classes[k]);
                        residualUsed = true;
                    }
                }
                if (separable.size() >= 2 && separable.front() == classes.front())
                {
                    classes = separable;
                    // Kick (o tom) con solo agudos encima: el kick es todo lo que no es el agudo (el
                    // agudo se ajusta con sus golpes limpios en 5-16 kHz). Con la plantilla del kick
                    // el hat se quedaba en el kick: sus golpes "limpios" llevaban casi siempre un hat
                    // dentro (medido: hat que queda en el kick de -2 a -7 dB; asi, de -11 a -16 dB).
                    auto highClass = [] (DrumClass c) { return c == DrumClass::ClosedHat || c == DrumClass::OpenHat || c == DrumClass::Shaker
                                                             || c == DrumClass::Ride || c == DrumClass::Crash; };
                    bool onlyHighs = classes.front() == DrumClass::Kick || classes.front() == DrumClass::Tom;
                    for (size_t k = 1; k < classes.size(); ++k) onlyHighs = onlyHighs && highClass (classes[k]) && separator.hasTemplate (classes[k]);
                    const int align = (int) s.analysisOffset (recording.sampleRate);
                    float match = -1.0f;
                    parts = separator.separate (s.start, span, classes, nullptr, align, onlyHighs, &match);
                    trace[i].residualMatch = match;
                    // Solo si lo que sobra al quitar el agudo suena como el kick de la grabacion. Si
                    // no, el "kick" era otra cosa (una caja con hat tomada por kick + hat) y se iba
                    // entera al carril del kick. Medido (parecido por debajo de 5 kHz): kicks reales,
                    // mediana 0,91-0,99; esas cajas, 0,15-0,17. Con 0,4 la caja en el stem de kick
                    // vuelve de -14,8 a -43,7 dB en "fantasmas" y el kick + hat no cambia.
                    if (onlyHighs && match >= 0.0f && match < 0.4f)
                    {
                        parts = separator.separate (s.start, span, classes, nullptr, align, false);
                        trace[i].separation += (trace[i].separation.isEmpty() ? "" : "; ") + juce::String ("el resto no suena como su kick");
                    }
                }
            };

            // Primero con plantillas (los golpes limpios de la propia grabacion conocen el clic
            // y el caracter de ese kick); las pistas de la red se comian el clic del kick.
            const auto all = classes;
            bool viaStems = false;
            fromTemplates();
            if (useStems && parts.size() != classes.size())
            {
                // Cada capa tiene que estar en su pista de la red: en su banda y al principio
                // del golpe, su pista lleva al menos una parte de la mezcla (kick: 6 % del grave;
                // caja: 10 %; el resto: 5 %; un kick debajo de una caja: 33 %) y empieza a sonar
                // ahi. Si no, una capa dudosa de la red se convertia en un golpe inventado. En las
                // pruebas (BeatShufflerAudit, golpe a golpe), un kick inventado bajo una caja sola
                // dejaba menos del 5 % (casi siempre 0) y uno real, 7 % o mas.
                const auto from = s.start + juce::jmax (0, s.attack - (int) (0.001 * recording.sampleRate));
                const int len = (int) juce::jmin ((juce::int64) numSamples - from, (juce::int64) (0.04 * recording.sampleRate));
                auto bandEnergy = [&] (const juce::AudioBuffer<float>& b, double lo, double hi, juce::int64 at)
                {
                    auto coef = [&] (double hz) { return hz > 0.0 ? (float) std::exp (-2.0 * juce::MathConstants<double>::pi * hz / recording.sampleRate) : 0.0f; };
                    const float ch = coef (hi), cl = coef (lo);
                    double sum = 0.0;
                    for (int c = 0; c < b.getNumChannels(); ++c)
                    {
                        float h1 = 0.0f, h2 = 0.0f, l1 = 0.0f, l2 = 0.0f;
                        for (int k = 0; k < len; ++k)
                        {
                            if (at + k < 0)
                                continue;
                            float x = b.getSample (c, (int) (at + k));
                            if (hi > 0.0) { h1 = (1.0f - ch) * x + ch * h1; h2 = (1.0f - ch) * h1 + ch * h2; x = h2; }
                            if (lo > 0.0) { l1 = (1.0f - cl) * x + cl * l1; l2 = (1.0f - cl) * l1 + cl * l2; x -= l2; }
                            sum += (double) x * x;
                        }
                    }
                    return sum;
                };
                auto confirmed = [&] (DrumClass c)
                {
                    double lo = 0.0, hi = 0.0, need = 0.05;
                    switch (c)
                    {
                        case DrumClass::Kick: hi = 150.0; need = 0.06; break;
                        case DrumClass::Tom:  lo = 60.0; hi = 500.0; break;
                        case DrumClass::Snare: case DrumClass::Clap: case DrumClass::Rim: lo = 150.0; hi = 5000.0; need = 0.10; break;
                        default: lo = 5000.0; break;   // hats, shaker, platos
                    }
                    // Un kick debajo de una caja: una caja muy grave tambien deja grave en la pista
                    // del kick de la red (hasta un 31 % en las pruebas; un kick real, 36 % o mas).
                    const auto main = all.front();
                    if (c == DrumClass::Kick && (main == DrumClass::Snare || main == DrumClass::Clap || main == DrumClass::Rim))
                        need = 0.33;
                    const auto& stem = *stems[(size_t) stemOf (c)];
                    const double mix = bandEnergy (audio, lo, hi, from), mine = bandEnergy (stem, lo, hi, from);
                    // Y su pista empieza a sonar ahi: el doble que justo antes (no es la cola de
                    // un golpe anterior de ese instrumento).
                    return mix > 1.0e-12 && mine >= need * mix && mine >= 2.0 * bandEnergy (stem, lo, hi, from - len);
                };
                // Solo kick con caja (o palmas, aro): es lo que la red separa mejor que nada.
                // Un hat o un plato sobre un kick no: su pista se queda con el clic del kick.
                auto backbeat = [] (DrumClass c) { return c == DrumClass::Snare || c == DrumClass::Clap || c == DrumClass::Rim; };
                const auto first = all.front();
                classes = { first };
                for (size_t k = 1; k < all.size(); ++k)
                {
                    const bool pair = (first == DrumClass::Kick && backbeat (all[k])) || (backbeat (first) && all[k] == DrumClass::Kick);
                    if (pair && classes.size() < 2 && confirmed (all[k]))
                        classes.push_back (all[k]);
                }
                parts.clear();
                if (classes.size() >= 2)
                {
                    fromStems();
                    viaStems = true;
                }
            }

            if (parts.size() != classes.size())
            {
                trace[i].separation += trace[i].separation.isEmpty() ? "no se pudo separar (sin plantillas)" : "; no se pudo separar";
                continue;   // sin plantilla de alguno: el golpe se queda como esta
            }
            {
                juce::String how = parts.size() == all.size() ? "" : " (solo parte)";
                juce::String which;
                for (const auto& p : parts) which << (which.isEmpty() ? "" : " + ") << getClassName (p.cls);
                trace[i].separation += (trace[i].separation.isEmpty() ? "" : "; ") + which + (viaStems ? " con la red" : " con plantillas") + how;
            }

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
}

/** HQ: una familia que suena en su pista pero no tiene golpes, y los golpes que se escondian en otra pista
    (CoincidenceRepair), pasan a ser golpes. */
void Analysis::addHitsFromStems()
{
    const double sr = recording.sampleRate;
    auto samples = [sr] (double msec) { return (juce::int64) std::lround (msec * 0.001 * sr); };
    double mixEnergy = 0.0;
    for (float v : mono) mixEnergy += (double) v * v;

    std::set<int> present;
    int nextGroup = 0;
    for (const auto& s : slices)
    {
        if (stemOf (s.cls) >= 0) present.insert (stemOf (s.cls));
        if (isPercussion (s.cls)) present.insert (StemSeparator::Percussion);
        nextGroup = juce::jmax (nextGroup, s.group + 1);
    }

    std::vector<Slice> added;
    for (int f = 0; f < StemSeparator::NumStems; ++f)
    {
        if (present.count (f) != 0 || stems[(size_t) f] == nullptr)
            continue;

        const auto& st = *stems[(size_t) f];
        std::vector<float> sm ((size_t) numSamples, 0.0f);
        for (int ch = 0; ch < st.getNumChannels(); ++ch)
            for (int i = 0; i < numSamples && i < st.getNumSamples(); ++i)
                sm[(size_t) i] += st.getSample (ch, i) / (float) st.getNumChannels();
        double energy = 0.0;
        float stemPeak = 0.0f;
        for (float v : sm)
        {
            energy += (double) v * v;
            stemPeak = juce::jmax (stemPeak, std::abs (v));
        }
        // A -20 dB de la mezcla o menos: restos, no una familia que suene. En IDMT (sin toms ni
        // platos) la red pone en esas dos pistas unos -25 dB; los hats de IDMT, unos -8 dB
        // (estimado con sus niveles: hat 6 dB por debajo del kick, igual que la caja).
        // Pendiente de ajustar con las auditorias (golpes fantasma frente a golpes perdidos).
        if (energy < mixEnergy * 1.0e-2)
            continue;

        const auto found = OnsetDetector::detect (sm, sr, neural ? DrumAnalyzer::detectorSensitivity (options) : juce::jlimit (0.0f, 1.0f, options.sensitivity));
        const auto window = samples (30.0), near = samples (25.0);
        std::set<juce::int64> layeredOn;
        juce::int64 previous = -1;
        for (const auto o : found)
        {
            float local = 0.0f;
            for (auto k = o; k < juce::jmin ((juce::int64) numSamples, o + window); ++k)
                local = juce::jmax (local, std::abs (sm[(size_t) k]));
            if (local < 0.063f * stemPeak)   // a -24 dB del golpe mas fuerte de la pista: restos
                continue;

            const auto attackAt = o + samples (1.0);
            const Slice* host = nullptr;
            auto best = near;
            for (const auto& x : slices)
                if (const auto d = std::abs (x.start + x.attack - attackAt); d < best)
                {
                    best = d;
                    host = &x;
                }

            Slice s;
            if (host != nullptr)
            {
                if (! layeredOn.insert (host->start).second)
                    continue;   // ya tiene una capa de esta familia
                s = *host;
            }
            else
            {
                s.start = juce::jmax ((juce::int64) 0, o - samples (5.0));
                s.attack = (int) (attackAt - s.start);
            }
            s.length = juce::jmin ((juce::int64) numSamples - s.start, samples (250.0));

            // Tipo dentro de la familia, con los rasgos de la pista limpia
            const auto features1 = classifier.extract (sm, s.start, s.length, previous >= 0 ? s.start - previous : 0);
            auto sc = classifier.classify (features1).scores;
            if (neural)
                sc = NeuralClassifier::fuse (NeuralClassifier::analyse (model, features1).classes, sc, model.ruleWeight);
            DrumClass cls = DrumClass::Count, heard = DrumClass::Count;
            float bestScore = -1.0f, heardScore = -1.0f;
            for (int c = 0; c < numDrumClasses; ++c)
            {
                if (belongsTo ((DrumClass) c, f) && sc[(size_t) c] > bestScore)
                {
                    bestScore = sc[(size_t) c];
                    cls = (DrumClass) c;
                }
                if (sc[(size_t) c] > heardScore)
                {
                    heardScore = sc[(size_t) c];
                    heard = (DrumClass) c;
                }
            }
            if (cls == DrumClass::Count)
                continue;
            // La red a veces pone un sonido entero en la pista de otra familia (un kick de
            // maquina en la de platos): si el clasificador oye en esta pista lo mismo que el
            // golpe que ya hay ahi, es ese golpe y no otro (crearlo le quitaba su sonido). Un
            // golpe suelto, sin nada cerca, tiene que sonar a su familia. (Los platos reales
            // sobre un kick suelen sonarle a hat: esos si se quedan.)
            // A la percusion siempre se le pide: cae en su pista parte de los hats de algunas maquinas.
            if (host != nullptr && f != StemSeparator::Percussion ? stemOf (heard) == stemOf (host->cls) : ! belongsTo (heard, f))
                continue;

            s.cls = cls;
            s.confidence = juce::jlimit (0.0f, 1.0f, bestScore);
            s.midiNote = HitClassifier::midiNoteFor (cls, features1);
            s.velocity = velocityFor (local);
            s.userLabelled = false;
            s.variant = DrumVariant::None;
            s.reference = -1;
            s.pitchHz = 0.0f;
            s.electronic = -1.0f;
            s.layerStart = host != nullptr ? 0 : -1;   // capa (su sitio en el buffer lo pone el paso de stems)
            s.group = nextGroup + (int) cls;
            added.push_back (s);
            previous = s.start;
        }
    }

    // Los golpes recolocados: una capa del golpe con el que coinciden, del tipo de sus vecinos.
    // Si su pista no lo tiene, suena con el golpe limpio que ha elegido la reparacion
    for (const auto& hit : repairedHits)
    {
        const Slice* neighbour = nullptr;
        const Slice* host = nullptr;
        const Slice* clean = nullptr;
        Slice* there = nullptr;
        juce::int64 toNeighbour = std::numeric_limits<juce::int64>::max(), toHost = samples (25.0), toClean = samples (25.0);
        for (auto& x : slices)
        {
            const auto d = std::abs (x.start + x.attack - hit.at);
            if (stemOf (x.cls) == hit.stem)
            {
                if (d < samples (25.0))
                    there = &x;
                if (d < toNeighbour)
                {
                    toNeighbour = d;
                    neighbour = &x;
                }
                const auto dc = std::abs (x.start + x.attack - hit.cleanAt);
                if (options.rebuildCoincidences && hit.cleanAt >= 0 && dc < toClean)
                {
                    toClean = dc;
                    clean = &x;
                }
            }
            else if (d < toHost)
            {
                toHost = d;
                host = &x;
            }
        }
        // El otro lado de la pareja ya lo ha creado (un hat bajo kick y caja se avisa dos veces)
        for (auto& x : added)
            if (stemOf (x.cls) == hit.stem && std::abs (x.start + x.attack - hit.at) < samples (25.0))
                there = &x;

        if (there != nullptr)
        {
            if (clean != nullptr && clean->cls == there->cls && there->rebuiltFrom < 0)
            {
                there->rebuiltFrom = hit.cleanAt;
                there->rebuiltLength = hit.cleanLength;
            }
            continue;
        }
        if (host == nullptr || neighbour == nullptr)
            continue;
        if (clean != nullptr)
            neighbour = clean;

        Slice s = *host;
        s.cls = neighbour->cls;
        s.group = neighbour->group;
        s.midiNote = neighbour->midiNote;
        s.velocity = neighbour->velocity;
        s.confidence = neighbour->confidence;
        s.variant = neighbour->variant;
        s.reference = neighbour->reference;
        s.electronic = neighbour->electronic;
        s.pitchHz = neighbour->pitchHz;
        s.userLabelled = false;
        s.layerStart = 0;
        if (clean != nullptr)
        {
            s.rebuiltFrom = hit.cleanAt;
            s.rebuiltLength = hit.cleanLength;
        }
        added.push_back (s);
    }

    if (! added.empty())
    {
        slices.insert (slices.end(), added.begin(), added.end());
        std::stable_sort (slices.begin(), slices.end(), [] (const Slice& a, const Slice& b) { return a.start < b.start; });
    }
}

/** Cada tipo, su stem seguido en el buffer de capas, y cada golpe apuntando a el. */
void Analysis::writeLayers (const std::map<DrumClass, juce::AudioBuffer<float>>& separated)
{
    // Cada tipo: su stem seguido en el buffer de capas, desde el principio del loop y lo que
    // haga falta despues para los golpes del final: su cola sigue al dar la vuelta. El loop dura
    // compases por muestras por negra redondeado (como al exportar; la grabacion puede tener una
    // muestra menos): con la longitud de la grabacion, esa cola iba una muestra desplazada y los
    // stems exportados ya no sumaban la grabacion en esa zona.
    const int fade = crossfadeSamples (recording.sampleRate);
    const auto period = recording.bpm > 0.0 && recording.bars > 0 ? (juce::int64) std::llround (recording.lengthInQuarters() * recording.samplesPerQuarter())
                                                                   : (juce::int64) numSamples;
    std::map<DrumClass, std::vector<size_t>> byClass;
    for (size_t i = 0; i < slices.size(); ++i)
        byClass[slices[i].cls].push_back (i);
    auto wrapped = [&] (juce::int64 x) { return (x % numSamples + numSamples) % numSamples; };
    std::map<DrumClass, juce::int64> base, size;
    juce::int64 total = 0;
    const auto cleanAudioOf = [] (const Slice& s) { return juce::jmax ((juce::int64) 0, s.rebuiltFrom - s.attack); };
    for (auto& [c, idx] : byClass)
    {
        std::sort (idx.begin(), idx.end(), [&] (size_t a, size_t b) { return slices[a].start < slices[b].start; });
        juce::int64 need = numSamples;
        for (size_t k = 0; k < idx.size(); ++k)
        {
            auto& s = slices[idx[k]];
            const auto next = k + 1 < idx.size() ? slices[idx[k + 1]].start : slices[idx[0]].start + period;
            s.length = juce::jmax ((juce::int64) 1, next - s.start);
            need = juce::jmax (need, wrapped (s.start) + s.length + fade + 1);
            if (s.rebuiltFrom >= 0)
            {
                // Sin llegar al golpe que sigue al limpio
                s.cleanLength = juce::jmin (s.length, s.attack + s.rebuiltLength);
                need = juce::jmax (need, wrapped (cleanAudioOf (s)) + s.cleanLength + fade + 1);
            }
        }
        base[c] = total;
        size[c] = need;
        total += need;
    }
    auto buffer = std::make_shared<juce::AudioBuffer<float>> (numChannels, (int) total);
    buffer->clear();
    for (const auto& [c, idx] : byClass)
    {
        const auto it = separated.find (c);
        if (it == separated.end())
            continue;
        const auto need = (int) size[c];
        for (int ch = 0; ch < numChannels; ++ch)
        {
            float* dst = buffer->getWritePointer (ch, (int) base[c]);
            const float* src = it->second.getReadPointer (ch);
            const int whole = (int) juce::jmin ((juce::int64) need, juce::jmin ((juce::int64) numSamples, period));
            for (int i = 0; i < whole; ++i)
                dst[i] = src[i];
            for (int i = whole; i < need; ++i)
                dst[i] = src[wrapped ((juce::int64) i - period)];
        }
        for (auto i : idx)
        {
            slices[i].layerStart = base[c] + wrapped (slices[i].start);
            if (slices[i].rebuiltFrom >= 0)
                slices[i].cleanStart = base[c] + wrapped (cleanAudioOf (slices[i]));
        }
    }
    result.layers = buffer;
    result.continuousStems = true;
}

bool Analysis::buildContinuousStems()
{
    const auto& audio = *recording.audio;

    // Stems continuos (FAST y HQ): cada tipo de sonido en todo el loop, con su cola entera (ver
    // ContinuousSeparator). Cada golpe suena desde el stem de su tipo hasta el golpe siguiente de
    // su tipo: en el orden original los carriles suman la grabacion, y la cola de un kick ya no
    // acaba en el trozo del hat que viene detras ni el kick se corta al entrar el hat (medido en la
    // auditoria con las pistas reales, escenario "mezcla": stem del kick de 2,2 a 3,8 dB de SDR,
    // hat de 2,4 a 4,1). Los golpes que solo ve el detector por instrumento ayudan a separar, pero
    // no pasan a ser golpes: su sonido se queda en el golpe anterior de su tipo.
    if (options.continuousStems && (options.separation == SeparationMode::Fast || options.separation == SeparationMode::HQ)
        && neural && slices.size() >= 2 && numSamples > 0)
    {
        if (! report (0.96f, "Separando cada instrumento"))
            return false;

        // HQ con nuestra red: una familia que suena en su pista (kick, caja, hats, toms o platos) pero
        // sin ningun golpe suyo (p. ej. hats que el detector no separo de la caja) recibe golpes
        // propios, detectados en esa pista limpia y clasificados dentro de la familia. Sin ellos su
        // sonido acababa en el carril de otro tipo (stemsFromNetwork: al golpe anterior). Si coincide
        // con un golpe que ya hay, es una capa suya (mismo inicio), como las del paso 4.
        const auto slicesBefore = slices;   // si al final no hay stem para todos, se quitan
        if (haveStems)
            addHitsFromStems();
        fuseWithSecondEar();

        // Una percusion que solo repite lo que ya tocan otros (el hat de una maquina que ademas sale como
        // triangulo, encima del kick) no tiene sonido propio: en su carril seria un golpe mudo
        if (haveStems)
        {
            DrumAnalyzer::StemAttacks own;
            for (const auto& s : slices)
                if (const int f = stemOf (s.cls); f >= 0)
                    own[(size_t) f].push_back (s.start + s.attack);
            slices.erase (std::remove_if (slices.begin(), slices.end(), [&] (const Slice& s)
                                          { return stemOf (s.cls) < 0 && DrumAnalyzer::stemForPercussion (stems, own, s.start + s.attack, recording.sampleRate) < 0; }),
                          slices.end());
        }

        std::set<juce::int64> layered;
        for (const auto& s : slices)
            if (s.isLayer()) layered.insert (s.start);
        std::vector<ContinuousSeparator::Hit> hits;
        for (const auto& s : slices)
        {
            // Lo que suena a la vez puede ir desplazado (un kick bajo una caja llega hasta ~20 ms tarde):
            // esos golpes pueden estar hasta 4 tramas (~23 ms) de su sitio.
            hits.push_back ({ s.start + s.attack, s.cls, ! s.isLayer() && layered.count (s.start) == 0, s.isLayer() ? 4 : 1 });
        }

        // Golpes del detector que el plugin no tiene en esa familia (con el tipo de la grabacion;
        // solo tipos que ya tienen golpes, para que todo el stem suene en algun golpe)
        auto familyOf = [] (DrumClass c)
        {
            switch (c)
            {
                case DrumClass::Kick: return (int) OnsetNet::Kick;
                case DrumClass::Snare: case DrumClass::Clap: case DrumClass::Rim: return (int) OnsetNet::Snare;
                case DrumClass::ClosedHat: case DrumClass::OpenHat: case DrumClass::Shaker: return (int) OnsetNet::Hat;
                case DrumClass::Tom: return (int) OnsetNet::Tom;
                case DrumClass::Ride: case DrumClass::Crash: return (int) OnsetNet::Cymbal;
                default: return -1;
            }
        };
        std::array<DrumClass, OnsetNet::numFamilies> familyClass;
        std::array<int, OnsetNet::numFamilies> familyCount {};
        familyClass.fill (DrumClass::Count);
        {
            std::map<DrumClass, int> counts;
            for (const auto& s : slices) ++counts[s.cls];
            for (const auto& [c, count] : counts)
                if (const int f = familyOf (c); f >= 0 && count > familyCount[(size_t) f])
                {
                    familyCount[(size_t) f] = count;
                    familyClass[(size_t) f] = c;
                }
        }
        const auto reach = (juce::int64) (0.03 * recording.sampleRate), snap = (juce::int64) (0.025 * recording.sampleRate);
        for (const auto& o : learned)
        {
            const auto cls = familyClass[(size_t) o.family];
            if (cls == DrumClass::Count)
                continue;
            juce::int64 at = o.sample + (juce::int64) (0.005 * recording.sampleRate);
            int spread = 2;
            juce::int64 best = snap;
            for (const auto& s : slices)
                if (const auto d = std::abs (s.start + s.attack - at); d < best)
                {
                    best = d;
                    at = s.start + s.attack;
                    spread = 1;
                }
            const bool covered = std::any_of (slices.begin(), slices.end(), [&] (const Slice& s)
                                              { return familyOf (s.cls) == o.family && std::abs (s.start + s.attack - at) < reach; });
            if (! covered)
                hits.push_back ({ at, cls, false, spread, false });
        }

        // HQ: las pistas de la red. Sin ellas, las plantillas de siempre.
        std::map<DrumClass, juce::AudioBuffer<float>> separated;
        if (haveStems)
            separated = stemsFromNetwork (stems, hits, numChannels, (int) numSamples, recording.sampleRate);
        if (separated.empty())
            separated = ContinuousSeparator::separate (audio, recording.sampleRate, hits, options.stemOptions);
        if (! report (0.99f, "Separando cada instrumento"))
            return false;
        // Sin un stem para cada tipo (grabacion demasiado corta) se queda todo como estaba: los golpes
        // no pueden leer de un buffer a medias.
        const bool complete = std::all_of (slices.begin(), slices.end(), [&] (const Slice& s) { return separated.count (s.cls) != 0; });
        if (! complete)
            slices = slicesBefore;
        if (complete)
        {
            if (options.cleanTails)
                TailCleaner::clean (separated, hits, recording.sampleRate);
            writeLayers (separated);
        }
    }

    return true;
}

AnalysisResult Analysis::run()
{
    if (! recording.isValid())
        return std::move (result);

    mixToMono();
    if (! report (0.02f, "Detectando golpes"))
        return std::move (result);

    // Los trozos largos de cada etapa llaman tambien a Cancellation::check() por su cuenta.
    const auto next = [&] (void (Analysis::*stage)())   { Cancellation::check(); (this->*stage)(); };
    next (&Analysis::findOnsets);
    next (&Analysis::listenToMix);
    if (! separateIntoStems() || ! report (0.86f, "Clasificando"))
        return std::move (result);

    for (const auto stage : { &Analysis::measureHits, &Analysis::decideByGroups, &Analysis::keepSingleFamily, &Analysis::handleGhostNotes,
                              &Analysis::checkKicks, &Analysis::setVelocities, &Analysis::setAttackMargins, &Analysis::separateLayers })
        next (stage);
    if (! buildContinuousStems())
        return std::move (result);

    report (1.0f, "Listo");
    if (options.trace != nullptr)
        options.trace->slices = std::move (trace);
    result.slices = std::move (slices);
    return std::move (result);
}

AnalysisResult DrumAnalyzer::analyze (const Recording& recording, const AnalysisOptions& options)
{
    Analysis analysis (recording, options);
    const Cancellation cancellation (&options.cancelled);
    try
    {
        return analysis.run();
    }
    catch (const Cancelled&)
    {
        return analysis.abandoned();
    }
}


} // namespace bs
