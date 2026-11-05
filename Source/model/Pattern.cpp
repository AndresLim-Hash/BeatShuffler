#include "model/Pattern.h"
#include "dsp/PatternPlayer.h"
#include <algorithm>
#include <map>
#include <set>

namespace bs
{

//==============================================================================
double getGridStep (GridDivision d)
{
    switch (d)
    {
        case GridDivision::Quarter:          return 1.0;
        case GridDivision::Eighth:           return 0.5;
        case GridDivision::Sixteenth:        return 0.25;
        case GridDivision::ThirtySecond:     return 0.125;
        case GridDivision::EighthTriplet:    return 1.0 / 3.0;
        case GridDivision::SixteenthTriplet: return 1.0 / 6.0;
        case GridDivision::Off:
        case GridDivision::Count:            break;
    }

    return 0.0;
}

juce::String getGridName (GridDivision d)
{
    switch (d)
    {
        case GridDivision::Off:              return "Libre";
        case GridDivision::Quarter:          return "1/4";
        case GridDivision::Eighth:           return "1/8";
        case GridDivision::Sixteenth:        return "1/16";
        case GridDivision::ThirtySecond:     return "1/32";
        case GridDivision::EighthTriplet:    return "1/8 T";
        case GridDivision::SixteenthTriplet: return "1/16 T";
        case GridDivision::Count:            break;
    }

    return {};
}

double Groove::swingStep() const
{
    switch (grid)
    {
        case GridDivision::Quarter:
        case GridDivision::Eighth:           return 0.5;
        case GridDivision::EighthTriplet:
        case GridDivision::SixteenthTriplet: return 0.0;   // el tresillo ya es swing
        default:                             return 0.25;
    }
}

double Groove::warp (double q) const
{
    const double s = swingStep();

    if (s <= 0.0 || swing <= 0.0f)
        return q;

    // Cada par de pasos: el segundo se retrasa. Lineal a trozos para que los
    // golpes fuera de la cuadricula tambien se desplacen con suavidad.
    const double offset = swing * s * 0.5;
    const double pair = 2.0 * s;
    const double k = std::floor (q / pair);
    const double local = q - k * pair;
    const double mapped = local < s ? local * (s + offset) / s
                                    : (s + offset) + (local - s) * (s - offset) / s;
    return k * pair + mapped;
}

double Groove::unwarp (double q) const
{
    const double s = swingStep();

    if (s <= 0.0 || swing <= 0.0f)
        return q;

    const double offset = swing * s * 0.5;
    const double pair = 2.0 * s;
    const double k = std::floor (q / pair);
    const double local = q - k * pair;
    const double mapped = local < s + offset ? local * s / (s + offset)
                                             : s + (local - s - offset) * s / (s - offset);
    return k * pair + mapped;
}

double Groove::snapDelta (double d) const
{
    const double st = step();
    return st > 0.0 ? std::round (d / st) * st : d;
}

double Groove::snapPosition (double q) const
{
    const double st = step();
    return st > 0.0 ? std::round (q / st) * st : q;
}

//==============================================================================
PatternHit* Pattern::find (int id)
{
    for (auto& h : hits)
        if (h.id == id)
            return &h;
    return nullptr;
}

const PatternHit* Pattern::find (int id) const
{
    return const_cast<Pattern*> (this)->find (id);
}

//==============================================================================
namespace PatternOps
{

namespace
{
    double wrap (double q, double length)
    {
        double r = std::fmod (q, length);
        if (r < 0.0)
            r += length;
        return r >= length ? 0.0 : r;
    }

    double circularDistance (double a, double b, double length)
    {
        const double d = std::abs (a - b);
        return juce::jmin (d, length - d);
    }
}

Pattern makeOriginal (const Recording& rec, const std::vector<Slice>& slices)
{
    Pattern p;

    if (! rec.isValid())
        return p;

    const double length = rec.lengthInQuarters();

    for (size_t i = 0; i < slices.size(); ++i)
    {
        if (slices[i].generated)
            continue;

        PatternHit h;
        h.id = p.nextId++;
        h.sliceIndex = (int) i;
        h.ppq = wrap (rec.sampleToQuarter (slices[i].start + slices[i].attack), length);   // en el ataque
        p.hits.push_back (h);
    }

    return p;
}

DrumClass laneOf (const PatternHit& hit, const std::vector<Slice>& slices)
{
    return juce::isPositiveAndBelow (hit.sliceIndex, (int) slices.size()) ? slices[(size_t) hit.sliceIndex].cls
                                                                          : DrumClass::Perc;
}

int chooseSliceForClass (const std::vector<Slice>& slices, DrumClass target, int referenceVelocity)
{
    int best = -1;

    for (int i = 0; i < (int) slices.size(); ++i)
    {
        if (slices[(size_t) i].cls != target)
            continue;

        if (best < 0 || std::abs (slices[(size_t) i].velocity - referenceVelocity)
                          < std::abs (slices[(size_t) best].velocity - referenceVelocity))
            best = i;
    }

    return best;
}

Pattern move (const Pattern& base, const std::vector<Slice>& slices, const MoveRequest& req, std::vector<int>* resultIds)
{
    const std::set<int> selected (req.ids.begin(), req.ids.end());
    const double length = juce::jmax (1.0e-6, req.loopLength);

    auto changeSound = [&] (PatternHit& h)
    {
        if (! req.toLane.has_value() || laneOf (h, slices) == *req.toLane)
            return;

        const int ref = juce::isPositiveAndBelow (h.sliceIndex, (int) slices.size()) ? slices[(size_t) h.sliceIndex].velocity : 100;
        const int replacement = chooseSliceForClass (slices, *req.toLane, ref);

        if (replacement >= 0)
            h.sliceIndex = replacement;
    };

    const bool changesLane = req.toLane.has_value();

    if (std::abs (req.delta) < 1.0e-9 && ! changesLane)
    {
        if (resultIds != nullptr)
            *resultIds = req.ids;
        return base;
    }

    Pattern out = base;
    std::vector<int> newIds;

    if (req.duplicate)
    {
        std::vector<PatternHit> copies;

        for (const auto& h : base.hits)
        {
            if (selected.count (h.id) == 0)
                continue;

            PatternHit c = h;
            c.id = out.nextId++;
            c.ppq = wrap (h.ppq + req.delta, length);
            changeSound (c);
            copies.push_back (c);
        }

        // Una copia encima de un golpe del mismo sonido lo sustituye.
        for (const auto& c : copies)
        {
            const auto lane = laneOf (c, slices);
            out.hits.erase (std::remove_if (out.hits.begin(), out.hits.end(), [&] (const PatternHit& o)
                            {
                                return laneOf (o, slices) == lane
                                    && circularDistance (o.ppq, c.ppq, length) < req.tolerance;
                            }),
                            out.hits.end());
        }

        for (const auto& c : copies)
        {
            out.hits.push_back (c);
            newIds.push_back (c.id);
        }
    }
    else
    {
        std::vector<std::pair<int, double>> oldPositions;

        for (auto& h : out.hits)
        {
            if (selected.count (h.id) == 0)
                continue;

            oldPositions.push_back ({ h.id, h.ppq });
            h.ppq = wrap (h.ppq + req.delta, length);
            changeSound (h);
            newIds.push_back (h.id);
        }

        // Intercambio: el golpe que ocupaba el destino pasa al hueco que se dejo libre.
        std::set<int> swapped;

        for (const auto& [id, oldPos] : oldPositions)
        {
            const auto* moved = out.find (id);
            const auto movedLane = laneOf (*moved, slices);
            PatternHit* occupant = nullptr;
            double bestDistance = req.tolerance;

            for (auto& o : out.hits)
            {
                if (selected.count (o.id) != 0 || swapped.count (o.id) != 0)
                    continue;

                if (req.perLane && laneOf (o, slices) != movedLane)
                    continue;

                const double d = circularDistance (o.ppq, moved->ppq, length);

                if (d < bestDistance)
                {
                    bestDistance = d;
                    occupant = &o;
                }
            }

            if (occupant != nullptr)
            {
                occupant->ppq = oldPos;
                swapped.insert (occupant->id);
            }
        }
    }

    if (resultIds != nullptr)
        *resultIds = newIds;

    return out;
}

Pattern remove (const Pattern& base, const std::vector<int>& ids)
{
    const std::set<int> doomed (ids.begin(), ids.end());
    Pattern out = base;
    out.hits.erase (std::remove_if (out.hits.begin(), out.hits.end(),
                                    [&] (const PatternHit& h) { return doomed.count (h.id) != 0; }),
                    out.hits.end());
    return out;
}

Pattern changeGain (const Pattern& base, const std::vector<int>& ids, float deltaDb)
{
    const std::set<int> selected (ids.begin(), ids.end());
    Pattern out = base;

    for (auto& h : out.hits)
    {
        if (selected.count (h.id) == 0)
            continue;

        const float db = juce::Decibels::gainToDecibels (h.gain, -60.0f) + deltaDb;
        h.gain = db <= -59.0f ? 0.0f : juce::jlimit (0.0f, 2.0f, juce::Decibels::decibelsToGain (db));
    }

    return out;
}

std::vector<int> hitsInRange (const Pattern& pattern, double start, double end)
{
    std::vector<int> ids;
    for (const auto& h : pattern.hits)
        if (h.ppq >= start - 1.0e-9 && h.ppq < end - 1.0e-9)
            ids.push_back (h.id);
    return ids;
}

std::shared_ptr<PlaybackSnapshot> buildSnapshot (const Recording& rec, const std::vector<Slice>& slices,
                                                 const Pattern& pattern, const Groove& groove, const MixState& mix)
{
    if (! rec.isValid())
        return nullptr;

    auto snap = std::make_shared<PlaybackSnapshot>();
    snap->audio = rec.audio;
    snap->layers = rec.layers;
    snap->sourceSampleRate = rec.sampleRate;
    snap->sourceSamplesPerQuarter = rec.samplesPerQuarter();
    snap->loopLengthQuarters = rec.lengthInQuarters();
    snap->startPpq = rec.startPpq;

    if (slices.empty())
    {
        // Sin analisis todavia: el loop entero como un solo golpe.
        snap->events.push_back ({ 0.0, 0, rec.audio->getNumSamples(), 1.0f, 0 });
        return snap;
    }

    // Fundido de entrada de cada recorte: 1 ms dentro del margen antes del ataque. Si
    // no hay margen (un golpe justo al empezar la grabacion), muy corto, para no
    // suavizar el ataque. La salida de un recorte dura lo mismo que la entrada del que
    // le sigue en la grabacion: asi las dos curvas suman 1.
    const int fullFade = crossfadeSamples (rec.sampleRate);
    auto fadeInOf = [&] (const Slice& s)
    {
        return juce::jlimit (juce::jmax (1, fullFade / 10), fullFade, s.attack - fullFade);
    };
    // Con stems continuos (todos los golpes suenan desde el stem de su tipo) cada golpe solo corta
    // a los de su mismo tipo: el stem ya lleva como se apago cada sonido en la grabacion (un hat
    // abierto que cerro el pedal), y el corte del cerrado al abierto le quitaba audio a los stems.
    const bool fromStems = std::all_of (slices.begin(), slices.end(), [] (const Slice& s) { return s.isLayer(); });
    std::map<juce::int64, int> fadeInAt;   // inicio -> entrada (las capas de un golpe comparten inicio)
    for (const auto& s : slices)
        if (s.hasAttack())
            fadeInAt[s.start] = fadeInOf (s);

    constexpr double homeTolerance = 0.02;   // negras: lo que se puede mover un golpe sin dejar de estar en su sitio

    for (const auto& h : pattern.hits)
    {
        if (! juce::isPositiveAndBelow (h.sliceIndex, (int) slices.size()) || h.gain <= 0.0f)
            continue;

        const auto& s = slices[(size_t) h.sliceIndex];

        if (! mix.isAudible (s.cls))
            continue;

        // El ataque cae en la posicion del golpe; el recorte empieza un poco antes y
        // suena fadeOut muestras de mas, apagandose.
        int fadeIn = 0, fadeOut = 0;
        if (s.hasAttack())
        {
            fadeIn = fadeInOf (s);
            // (con stems continuos, el ultimo golpe de un tipo sigue hasta el primero, al dar la vuelta)
            auto next = fadeInAt.find (s.start + s.length);
            if (next == fadeInAt.end() && rec.audio != nullptr)
            {
                // al dar la vuelta (el loop dura compases por muestras por negra, redondeado)
                const auto wrappedEnd = s.start + s.length - (juce::int64) std::llround (rec.lengthInQuarters() * rec.samplesPerQuarter());
                next = fadeInAt.lower_bound (wrappedEnd - 1);
                if (next != fadeInAt.end() && next->first > wrappedEnd + 1)
                    next = fadeInAt.end();
            }
            fadeOut = next != fadeInAt.end() ? next->second : fullFade;
        }
        // Un golpe reconstruido fuera de su sitio suena con el golpe limpio; en su sitio, con lo grabado
        auto audioStart = s.audioStart();
        auto audioLength = s.length + fadeOut;
        if (s.cleanStart >= 0)
        {
            const double length = rec.lengthInQuarters();
            const double away = std::abs (h.ppq - wrap (rec.sampleToQuarter (s.start + s.attack), length));
            if (juce::jmin (away, length - away) > homeTolerance)
            {
                fadeOut = fullFade;
                audioStart = s.cleanStart;
                audioLength = s.cleanLength + fadeOut;
            }
        }

        const double lead = (double) s.attack / snap->sourceSamplesPerQuarter;
        const int choke = fromStems && getInfo (s.cls).chokeGroup > 0 ? 100 + (int) s.cls : getInfo (s.cls).chokeGroup;
        snap->events.push_back ({ wrap (groove.warp (h.ppq) - lead, snap->loopLengthQuarters),
                                  audioStart, audioLength, h.gain, choke, (int) s.cls, s.isLayer() ? 1 : 0,
                                  fadeIn, fadeOut, s.attack });
    }

    std::sort (snap->events.begin(), snap->events.end(),
               [] (const auto& a, const auto& b) { return a.ppq < b.ppq; });
    return snap;
}

} // namespace PatternOps
} // namespace bs
