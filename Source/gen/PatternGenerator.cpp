#include "gen/PatternGenerator.h"
#include "gen/GrooveLibrary.h"
#include "gen/FillMotifs.h"
#include "model/Pattern.h"
#include <functional>
#include <map>
#include <cstring>
#include <optional>
#include <set>

namespace bs
{

juce::String getModeName (GenMode m)
{
    switch (m)
    {
        case GenMode::Variation: return juce::String::fromUTF8 ("Variación");
        case GenMode::Fill:      return "Fill";
        case GenMode::Chaos:     return "Caos";
        case GenMode::Count:     break;
    }
    return {};
}

juce::String getFillLengthName (FillLength f)
{
    switch (f)
    {
        case FillLength::OneBeat:  return "1 tiempo";
        case FillLength::TwoBeats: return "2 tiempos";
        case FillLength::OneBar:   return juce::String::fromUTF8 ("1 compás");
        case FillLength::Count:    break;
    }
    return {};
}

namespace
{
    constexpr double stepQ = 0.25;   // semicorchea

    bool inZone (double q, juce::Range<double> z)  { return q >= z.getStart() - 1.0e-9 && q < z.getEnd() - 1.0e-9; }

    /** Groove o fill con sus lineas en memoria propia (los grabados se crean al vuelo). */
    struct Lines
    {
        juce::String name;
        std::vector<std::pair<char, std::string>> lines;
        float weight = 1.0f;
        bool crescendo = true;
        bool replaceAll = true;
        juce::String family;
        GrooveFeel feel;         // grooves de la biblioteca MIDI: donde caen de verdad los golpes
        float bpm = 0.0f;        // tempo al que se toco (0 = escrito)

        int length() const
        {
            int n = 0;
            for (const auto& l : lines)
                n = juce::jmax (n, (int) l.second.size());
            return n;
        }

        int bars() const   { return juce::jmax (1, length() / 16); }

        const std::string* find (char c) const
        {
            for (const auto& l : lines)
                if (l.first == c)
                    return &l.second;
            return nullptr;
        }
    };

    Lines toLines (const GrooveTemplate& t)
    {
        Lines l { t.name, {}, t.weight, true, true, t.family };
        for (const auto& g : t.lines)
            l.lines.push_back ({ g.instrument, g.steps });
        l.feel = t.feel;
        l.bpm = t.bpm;
        return l;
    }

    Lines toLines (const FillTemplate& t, float weight)
    {
        Lines l { t.name, {}, weight, t.crescendo, t.replaceAll, {} };
        for (const auto& g : t.lines)
            l.lines.push_back ({ g.instrument, g.steps });
        return l;
    }

    /** Que sonidos puede usar cada linea de la biblioteca, por orden de preferencia. */
    const std::vector<DrumClass>& chainFor (char line)
    {
        using D = DrumClass;
        static const std::map<char, std::vector<DrumClass>> chains = {
            { 'K', { D::Kick } },
            { 'S', { D::Snare, D::Clap, D::Rim } },
            { 'C', { D::Clap, D::Snap, D::Snare, D::Rim } },
            { 'I', { D::Rim, D::Snare, D::Clap } },
            { 'V', { D::Wood, D::Rim, D::Perc, D::Cowbell, D::Snare } },
            { 'H', { D::ClosedHat, D::Shaker, D::Ride, D::OpenHat } },
            { 'Z', { D::Shaker, D::Scraper, D::Tambourine, D::ClosedHat, D::Perc } },
            { 'O', { D::OpenHat, D::Ride, D::Crash, D::ClosedHat } },
            { 'R', { D::Ride, D::ClosedHat, D::OpenHat } },
            { 'Y', { D::Crash, D::Ride, D::OpenHat } },
            { 'T', { D::Tom, D::Timbale, D::WorldDrum, D::Conga, D::Bongo, D::Perc } },
            { 'P', { D::Conga, D::Bongo, D::WorldDrum, D::Perc, D::Cowbell, D::Tom } },
            { 'B', { D::Bongo, D::Conga, D::WorldDrum, D::Perc, D::Tom } },
            { 'W', { D::Cowbell, D::Agogo, D::Triangle, D::Perc, D::Rim, D::Conga } },
            { 'A', { D::Timbale, D::Wood, D::Perc, D::Rim, D::Cowbell, D::ClosedHat } },
        };
        static const std::vector<DrumClass> none;
        const auto it = chains.find (line);
        return it != chains.end() ? it->second : none;
    }

    /** Lo mismo en los fills: solo el mismo instrumento o uno de su misma familia (el hat
        abierto en el cerrado, el crash en el ride). Una nota sin su instrumento grabado no
        se toca: un fill de toms no pasa a la caja ni un crash al hat abierto (sonaba a
        golpes al azar en grabaciones con solo kick, caja y hat). */
    const std::vector<DrumClass>& fillChainFor (char line)
    {
        using D = DrumClass;
        static const std::map<char, std::vector<DrumClass>> chains = {
            { 'K', { D::Kick } },
            { 'S', { D::Snare, D::Clap, D::Rim } },
            { 'C', { D::Clap, D::Snap, D::Snare } },
            { 'I', { D::Rim } },
            { 'V', { D::Wood } },
            { 'H', { D::ClosedHat, D::Shaker } },
            { 'Z', { D::Shaker, D::Tambourine, D::Scraper } },
            { 'O', { D::OpenHat, D::ClosedHat } },
            { 'R', { D::Ride, D::ClosedHat } },
            { 'Y', { D::Crash, D::Ride } },
            { 'T', { D::Tom, D::Timbale } },
            { 'P', { D::Conga, D::Bongo, D::WorldDrum, D::Perc } },
            { 'B', { D::Bongo, D::Conga, D::WorldDrum, D::Perc } },
            { 'W', { D::Cowbell, D::Agogo } },
            { 'A', { D::Timbale, D::Wood } },
        };
        static const std::vector<DrumClass> none;
        const auto it = chains.find (line);
        return it != chains.end() ? it->second : none;
    }

    bool isPitchedLine (char c)   { return c == 'T' || c == 'P' || c == 'B'; }

    /** La percusion que lleva cada genero (ver docs/PERCUSION.md): si la grabacion no la tiene, la ponen los
        sonidos anadidos. Un instrumento que no es de ese genero no suena aunque su linea lo pida. */
    std::set<DrumClass> percussionOf (StyleId s)
    {
        using S = StyleId;
        using D = DrumClass;
        switch (s)
        {
            case S::Salsa: case S::ChaChaCha: case S::NeoMambo:
                return { D::Conga, D::Bongo, D::Timbale, D::Cowbell, D::Wood, D::Scraper, D::Shaker };
            case S::Bolero:
                return { D::Conga, D::Bongo, D::Wood, D::Scraper, D::Shaker };
            case S::Merengue:
                return { D::Conga, D::Scraper, D::Cowbell, D::Shaker };
            case S::Bachata:
                return { D::Bongo, D::Scraper, D::Cowbell };
            case S::Cumbia:
                return { D::Conga, D::Scraper, D::Shaker, D::Timbale, D::Wood };
            case S::BossaNova:
                return { D::Shaker, D::Tambourine, D::Agogo, D::Triangle };
            case S::Samba:
                return { D::Tambourine, D::Agogo, D::Scraper, D::Shaker, D::Conga, D::Triangle };
            case S::Reggaeton:
                return { D::Conga, D::Timbale, D::Shaker };
            case S::Dembow:
                return { D::Conga, D::Timbale, D::Scraper, D::Cowbell };
            case S::Soca:
                return { D::Cowbell, D::Conga, D::Tambourine, D::Shaker };
            case S::Afrobeat: case S::Afrobeats: case S::AfroHouse: case S::Amapiano: case S::Gqom: case S::AfroTraditional:
                return { D::WorldDrum, D::Conga, D::Cowbell, D::Agogo, D::Shaker, D::Wood };
            // Bateria con algo de percusion: solo suena si el groove la pide
            case S::Reggae:
                return { D::Wood, D::Cowbell, D::Shaker, D::Conga };
            case S::Indie:
                return { D::Tambourine, D::Shaker };
            case S::Synthwave:
                return { D::Cowbell, D::Shaker, D::Tambourine };
            default:
                return {};
        }
    }

    /** Como se toca cada instrumento de verdad (medido en loops, ver tools/extract_perc.py). */
    struct PercFeel
    {
        const char* name;
        float accent[16];       // dB frente a sus golpes fuertes, por semicorchea
        float late[16];         // ms
        float accentSpread, lateSpread;
    };

    #include "gen/PercFeel.inc"

    const PercFeel* feelOf (DrumClass c)
    {
        const char* name = nullptr;
        switch (c)
        {
            case DrumClass::Conga: case DrumClass::WorldDrum: case DrumClass::Timbale: name = "conga"; break;
            case DrumClass::Bongo:      name = "bongo"; break;
            case DrumClass::Shaker:     name = "shaker"; break;
            case DrumClass::Scraper:    name = "shaker"; break;      // misma mano de ida y vuelta; de guiro hay pocos datos
            case DrumClass::Tambourine: name = "tambourine"; break;
            case DrumClass::Cowbell: case DrumClass::Agogo: case DrumClass::Wood: name = "wood"; break;
            default: return nullptr;
        }
        for (const auto& feel : percFeels)
            if (std::strcmp (feel.name, name) == 0)
                return &feel;
        return nullptr;
    }

    /** Cuanto se deja notar la mano: mucho en la musica tocada, poco en la programada. */
    float looseness (StyleId s)
    {
        using S = StyleId;
        switch (s)
        {
            case S::Salsa: case S::ChaChaCha: case S::Bolero: case S::Merengue: case S::Bachata: case S::Cumbia:
            case S::BossaNova: case S::Samba: case S::NeoMambo: case S::AfroTraditional: case S::Afrobeat:
            case S::Soca: case S::Jazz: case S::Blues: case S::Funk:
                return 1.0f;
            case S::Rock: case S::Pop: case S::Indie: case S::Punk: case S::Metal: case S::Reggae: case S::Dancehall:
                return 0.8f;
            case S::Reggaeton: case S::Dembow: case S::Afrobeats: case S::HipHop:
                return 0.6f;
            case S::AfroHouse: case S::Amapiano: case S::Gqom:
                return 0.5f;
            default:
                return 0.3f;
        }
    }

    /** En estos, lo que en otro genero es un tom lo toca el timbalero. */
    bool timbalesForToms (StyleId s)
    {
        using S = StyleId;
        return s == S::Salsa || s == S::ChaChaCha || s == S::Merengue || s == S::Cumbia || s == S::NeoMambo;
    }

    bool isHandDrum (DrumClass c) { return c == DrumClass::Conga || c == DrumClass::Bongo || c == DrumClass::Perc || c == DrumClass::WorldDrum; }

    /** Letra de linea para un tipo de sonido (para pasar lo grabado a un groove). */
    char lineFor (DrumClass c)
    {
        switch (c)
        {
            case DrumClass::Kick:      return 'K';
            case DrumClass::Snare:     return 'S';
            case DrumClass::Clap:      return 'C';
            case DrumClass::Rim:       return 'I';
            case DrumClass::ClosedHat: return 'H';
            case DrumClass::Shaker:    return 'Z';
            case DrumClass::OpenHat:   return 'O';
            case DrumClass::Ride:      return 'R';
            case DrumClass::Crash:     return 'Y';
            case DrumClass::Tom:       return 'T';
            case DrumClass::Cowbell:   return 'W';
            case DrumClass::Bongo:     return 'B';
            case DrumClass::Snap:      return 'C';
            case DrumClass::Scraper:
            case DrumClass::Tambourine: return 'Z';
            case DrumClass::Wood:      return 'V';
            case DrumClass::Timbale:   return 'T';
            case DrumClass::Agogo:
            case DrumClass::Triangle:  return 'W';
            default:                   return 'P';
        }
    }

    /** Una linea ya resuelta a los sonidos grabados. */
    struct Voice
    {
        DrumClass cls = DrumClass::Count;
        std::vector<int> pool;          // recortes posibles (de agudo a grave si es tonal)
        std::set<DrumClass> classes;    // tipos que hay en el pool
        bool pitched = false;
        int main = -1;                  // el recorte "de siempre" (como el mismo tambor de un bateria)
        bool valid() const              { return ! pool.empty(); }
    };

    //==============================================================================
    struct Context
    {
        Context (const Session& s, const GeneratorSettings& g, juce::uint32 seed, const Pattern* basePattern = nullptr)
            : session (s), slices (s.slices), settings (g), rng ((juce::int64) seed), base (basePattern),
              length (s.recording.lengthInQuarters()),
              quartersPerBar (s.recording.quartersPerBar()),
              beat (4.0 / juce::jmax (1, s.recording.denominator)),
              intensity (juce::jlimit (0.0f, 1.0f, g.intensity))
        {
            for (int i = 0; i < (int) slices.size(); ++i)
                if (! settings.isLocked (slices[(size_t) i].cls))
                {
                    if (slices[(size_t) i].generated)
                    {
                        if (const int main = slices[(size_t) i].variantOf; main >= 0)
                            takes[main].push_back (i);  // otra toma: se elige al tocar (ver humanise)
                        else if (slices[(size_t) i].cls == DrumClass::Tom)
                            addedToms.push_back (i);    // solo para los fills: el resto no los ve
                        continue;
                    }
                    roleSlices[(size_t) getRole (slices[(size_t) i].cls)].push_back (i);
                    classSlices[(size_t) slices[(size_t) i].cls].push_back (i);
                }

            // La percusion anadida entra solo en los generos que la llevan, y solo la que no se ha grabado
            if (settings.addedPercussion && settings.mode != GenMode::Chaos)
            {
                const auto recorded = classSlices;
                const auto allowed = percussionOf (settings.style);
                for (int i = 0; i < (int) slices.size(); ++i)
                    if (const auto c = slices[(size_t) i].cls; slices[(size_t) i].generated && slices[(size_t) i].variantOf < 0
                                                                 && allowed.count (c) != 0 && recorded[(size_t) c].empty() && ! settings.isLocked (c))
                        classSlices[(size_t) c].push_back (i);
            }
        }

        const Session& session;
        const std::vector<Slice>& slices;
        const GeneratorSettings& settings;
        juce::Random rng;
        const Pattern* base;            // lo que sonaba antes de la tirada
        const double length, quartersPerBar, beat;
        const float intensity;
        std::array<std::vector<int>, numRoles> roleSlices;
        std::vector<int> addedToms;     // creados o sampleados, de agudo a grave
        std::map<int, std::vector<int>> takes;   // sonido anadido -> sus otras tomas
        std::map<int, int> lastTake;             // la que sono la ultima vez: una mano no repite golpe
        std::array<std::vector<int>, numDrumClasses> classSlices;
        std::map<char, Voice> voices, fillVoices;
        bool inFill = false;            // resolviendo las lineas de un fill (ver fillChainFor)

        /** Mientras vive, las lineas se resuelven como las de un fill. */
        struct FillScope
        {
            explicit FillScope (Context& c) : ctx (c), was (c.inFill) { ctx.inFill = true; }
            ~FillScope() { ctx.inFill = was; }
            Context& ctx;
            bool was;
        };

        Role roleOf (const PatternHit& h) const       { return getRole (slices[(size_t) h.sliceIndex].cls); }
        DrumClass classOf (const PatternHit& h) const { return slices[(size_t) h.sliceIndex].cls; }
        bool isLocked (const PatternHit& h) const     { return settings.isLocked (classOf (h)); }
        bool has (Role r) const                       { return ! roleSlices[(size_t) r].empty(); }
        bool has (DrumClass c) const                  { return ! classSlices[(size_t) c].empty(); }
        float chance()                                { return rng.nextFloat(); }
        int pickIndex (int n)                         { return n > 0 ? rng.nextInt (n) : 0; }

        /** Resuelve una linea a los sonidos que hay (una vez por tirada). */
        const Voice& voice (char line)
        {
            auto& cache = inFill ? fillVoices : voices;
            if (auto it = cache.find (line); it != cache.end())
                return it->second;

            Voice v;
            const auto& chain = inFill ? fillChainFor (line) : chainFor (line);

            // Sin toms grabados, los de un fill suenan en los toms anadidos
            if (inFill && line == 'T' && ! has (DrumClass::Tom) && ! addedToms.empty()
                && ! (has (DrumClass::Timbale) && timbalesForToms (settings.style)))
            {
                v.cls = DrumClass::Tom;
                v.classes.insert (DrumClass::Tom);
                v.pool = addedToms;
                std::sort (v.pool.begin(), v.pool.end(), [this] (int a, int b)
                           { return slices[(size_t) a].pitchHz > slices[(size_t) b].pitchHz; });
                v.pitched = true;
                v.main = v.pool[v.pool.size() / 2];
                return cache[line] = v;
            }

            for (auto c : chain)
            {
                if (! has (c))
                    continue;

                v.cls = c;
                v.pool = classSlices[(size_t) c];
                v.classes.insert (c);

                if (isPitchedLine (line))
                {
                    // Pocos sonidos para hacer agudo/medio/grave: se suman los de la
                    // misma familia (toms con toms, congas con bongos).
                    if (v.pool.size() < 2)
                        for (auto d : chain)
                            if (d != c && has (d) && (isHandDrum (d) == isHandDrum (c)) && (d == DrumClass::Tom) == (c == DrumClass::Tom))
                            {
                                v.pool.insert (v.pool.end(), classSlices[(size_t) d].begin(), classSlices[(size_t) d].end());
                                v.classes.insert (d);
                            }

                    std::sort (v.pool.begin(), v.pool.end(), [this] (int a, int b)
                               { return slices[(size_t) a].pitchHz > slices[(size_t) b].pitchHz; });
                    v.pitched = v.pool.size() > 1;
                }

                break;
            }

            if (v.valid())
            {
                // El mismo tambor que en el groove (si es la misma clase): un fill no cambia de sample.
                const auto groove = inFill ? voices.find (line) : voices.end();
                v.main = groove != voices.end() && groove->second.valid() && groove->second.cls == v.cls ? groove->second.main
                                                                                                         : mainSlice (v.pool);
            }

            return cache[line] = v;
        }

        /** El sonido "de siempre" de una linea: el que mas suena en el patron (asi una
            tirada cambia el ritmo, no el sample). Sin golpes, el de fuerza mediana. Con
            mucha intensidad, a veces otro (un cambio de sonido buscado, no por azar). */
        int mainSlice (const std::vector<int>& pool)
        {
            if (pool.empty())
                return -1;

            if (intensity >= 0.75f && pool.size() > 1 && chance() < 0.25f)
                return pool[(size_t) pickIndex ((int) pool.size())];

            std::map<int, int> uses;
            if (base != nullptr)
                for (const auto& h : base->hits)
                    if (std::find (pool.begin(), pool.end(), h.sliceIndex) != pool.end())
                        ++uses[h.sliceIndex];

            int best = -1, bestUses = 0;
            for (const auto& [slice, n] : uses)
                if (n > bestUses || (n == bestUses && slices[(size_t) slice].velocity > slices[(size_t) best].velocity))
                {
                    best = slice;
                    bestUses = n;
                }
            if (best >= 0)
                return best;

            auto byVelocity = pool;
            std::sort (byVelocity.begin(), byVelocity.end(), [this] (int a, int b) { return slices[(size_t) a].velocity < slices[(size_t) b].velocity; });
            return byVelocity[byVelocity.size() / 2];
        }

        /** Recorte para un golpe concreto de una linea. */
        int pick (const Voice& v, const StepHit& h)
        {
            if (! v.valid())
                return -1;

            if (v.pitched && h.pitch != 0)
            {
                const int n = (int) v.pool.size();
                const int idx = h.pitch == 'h' ? 0 : h.pitch == 'l' ? n - 1 : n / 2;
                return v.pool[(size_t) idx];
            }

            if (h.ghost || h.accent)
            {
                // Fantasma: el mas suave de dos; acento: el mas fuerte de dos. Los dos del mismo
                // sonido (mismo grupo; para un fantasma, tambien un golpe suave grabado de esa
                // clase): otro sample cualquiera de la clase sonaba a golpe al azar.
                const int a = v.main;
                const auto& m = slices[(size_t) a];
                std::vector<int> same;
                for (int i : v.pool)
                {
                    const auto& s = slices[(size_t) i];
                    const bool softTake = h.ghost && s.velocity <= 0.6f * m.velocity;
                    if (s.cls == m.cls && (s.group == m.group || softTake))
                        same.push_back (i);
                }
                if (same.size() < 2)
                    return a;
                const int b = same[(size_t) pickIndex ((int) same.size())];
                const bool bSofter = slices[(size_t) b].velocity < slices[(size_t) a].velocity;
                return h.ghost == bSofter ? b : a;
            }

            return v.main;
        }

        int loudest (DrumClass c) const
        {
            int best = -1;
            for (int i : classSlices[(size_t) c])
                if (best < 0 || slices[(size_t) i].velocity > slices[(size_t) best].velocity)
                    best = i;
            return best;
        }

        int softest (DrumClass c) const
        {
            int best = -1;
            for (int i : classSlices[(size_t) c])
                if (best < 0 || slices[(size_t) i].velocity < slices[(size_t) best].velocity)
                    best = i;
            return best;
        }

        /** La linea como la toca el groove (fuera de un fill). */
        const Voice& grooveVoice (char line)
        {
            const bool was = inFill;
            inFill = false;
            const auto& v = voice (line);
            inFill = was;
            return v;
        }

        std::set<DrumClass> grooveClassesOf (const std::set<char>& lines)
        {
            std::set<DrumClass> c;
            for (char l : lines)
                if (grooveVoice (l).valid())
                    c.insert (grooveVoice (l).classes.begin(), grooveVoice (l).classes.end());
            return c;
        }

        /** Golpe de un fill: si ya suena ese mismo tipo de sonido en ese sitio (dos notas
            del fill en el mismo instrumento, como hat cerrado y abierto juntos), no se
            duplica: queda uno, con la fuerza del mas fuerte. Devuelve false si se junto. */
        bool addFillHit (Pattern& p, int sliceIndex, double ppq, float gain)
        {
            if (sliceIndex < 0)
                return false;
            const auto cls = slices[(size_t) sliceIndex].cls;
            double q = std::fmod (ppq, length);
            if (q < 0.0)
                q += length;
            for (auto& h : p.hits)
                if (slices[(size_t) h.sliceIndex].cls == cls && std::abs (h.ppq - q) < 0.02)
                {
                    h.gain = juce::jmax (h.gain, juce::jlimit (0.0f, 2.0f, gain));
                    return false;
                }
            add (p, sliceIndex, ppq, gain);
            return true;
        }

        /** Una distribucion en campana, de -1 a 1 mas o menos. */
        float bell()     { return (chance() + chance() + chance() - 1.5f) / 1.5f; }

        /** Lo inventado tiene que sonar tocado: el acento y el vaiven reales de ese instrumento en esa
            semicorchea, y un golpe distinto cada vez, mas brillante cuanto mas fuerte. */
        void humanise (int& sliceIndex, double& ppq, float& gain)
        {
            const auto& s = slices[(size_t) sliceIndex];
            const int main = s.variantOf >= 0 ? s.variantOf : sliceIndex;
            const float amount = looseness (settings.style);
            const int step = juce::jlimit (0, 15, (int) std::llround (std::fmod (ppq, 4.0) * 4.0) % 16);

            float accentDb = 0.0f, spreadDb = 4.0f, lateMs = 0.0f, spreadMs = 4.0f;    // sin datos: un bateria
            if (const auto* feel = feelOf (s.cls))
            {
                accentDb = juce::jlimit (-9.0f, 0.0f, feel->accent[step]);
                lateMs = juce::jlimit (-6.0f, 6.0f, feel->late[step]);
                spreadDb = juce::jmin (3.0f, 0.5f * feel->accentSpread);
                spreadMs = juce::jmin (4.0f, 0.4f * feel->lateSpread);
            }
            gain *= juce::Decibels::decibelsToGain (amount * (accentDb + bell() * spreadDb));
            ppq += (double) (amount * (lateMs + bell() * spreadMs)) * session.recording.bpm / 60000.0;

            // Entre las dos tomas mas cercanas a esa fuerza, la que no acaba de sonar
            auto options = takes[main];
            options.push_back (main);
            const float wanted = juce::jlimit (0.0f, 1.0f, (gain - 0.25f) / 0.75f);
            std::sort (options.begin(), options.end(), [&] (int a, int b)
                       { return std::abs ((float) slices[(size_t) a].velocity / 127.0f - wanted) < std::abs ((float) slices[(size_t) b].velocity / 127.0f - wanted); });
            const auto last = lastTake.find (main);
            int chosen = options.front();
            if (options.size() > 1 && (chosen == (last != lastTake.end() ? last->second : -1) || chance() < 0.4f))
                chosen = options[1];
            lastTake[main] = chosen;
            sliceIndex = chosen;
        }

        void add (Pattern& p, int sliceIndex, double ppq, float gain)
        {
            if (sliceIndex < 0)
                return;

            const bool added = slices[(size_t) sliceIndex].generated;
            if (added)
                humanise (sliceIndex, ppq, gain);

            ppq = std::fmod (ppq, length);
            if (ppq < 0.0)
                ppq += length;

            for (const auto& h : p.hits)
                if ((h.sliceIndex == sliceIndex && std::abs (h.ppq - ppq) < 1.0e-6)
                    || (added && slices[(size_t) h.sliceIndex].cls == slices[(size_t) sliceIndex].cls
                        && slices[(size_t) h.sliceIndex].pitchHz == slices[(size_t) sliceIndex].pitchHz && std::abs (h.ppq - ppq) < 0.03))
                    return;   // ya esta: no apilar el mismo sonido

            PatternHit h;
            h.id = p.nextId++;
            h.sliceIndex = sliceIndex;
            h.ppq = ppq;
            h.gain = juce::jlimit (0.0f, 2.0f, gain);
            p.hits.push_back (h);
        }

        /** Coloca un compas de un groove (con su fase si dura 2 o 4 compases). Las lineas
            'exact' (las fijas del genero, su identidad) van en su casilla, sin la sensacion. */
        void placeBar (Pattern& out, const Lines& g, const std::set<char>& which, double barStart, int absBar,
                       juce::Range<double> zone, float dynamics, const char* exact = "")
        {
            for (const auto& [line, steps] : g.lines)
            {
                if (which.count (line) == 0)
                    continue;

                const auto& v = voice (line);
                if (! v.valid())
                    continue;

                const int lineBars = juce::jmax (1, (int) steps.size() / 16);
                const int seg = absBar % lineBars;
                const auto bar = steps.substr ((size_t) seg * 16, 16);
                const auto feel = feelAtTempo (g.feel, g.bpm, session.recording.bpm);

                for (const auto& h : parseLine (bar.c_str()))
                {
                    if (h.offset >= quartersPerBar - 1.0e-9)
                        continue;   // compases mas cortos que 4/4

                    const bool fixedLine = std::strchr (exact, line) != nullptr;
                    const double q = barStart + (fixedLine ? h.offset : feelOffset (feel, line, h.step, h.offset));
                    if (! inZone (q, zone))
                        continue;

                    float gain = h.gain;
                    if (dynamics > 0.0f && ! h.ghost)
                        gain *= 1.0f + dynamics * (chance() - 0.5f) * 0.16f;

                    add (out, pick (v, h), q, gain);
                }
            }
        }

        /** Coloca un fill a partir de 'start' (negras), solo dentro de la zona. */
        void placeFill (Pattern& out, const Lines& t, const std::set<char>& which, double start, juce::Range<double> zone,
                        bool crescendo, double skipBefore)
        {
            const double len = t.length() * stepQ;

            for (const auto& [line, steps] : t.lines)
            {
                if (which.count (line) == 0)
                    continue;

                const auto& v = voice (line);
                if (! v.valid())
                    continue;

                for (const auto& h : parseLine (steps.c_str()))
                {
                    if (h.offset < skipBefore - 1.0e-9)
                        continue;

                    const double q = start + h.offset;
                    if (! inZone (q, zone))
                        continue;

                    float gain = h.gain;
                    if (crescendo && len > 0.0)
                        gain *= 0.55f + 0.45f * (float) ((h.offset - skipBefore) / juce::jmax (stepQ, len - skipBefore));

                    addFillHit (out, pick (v, h), q, gain);
                }
            }
        }

        /** Parte de los golpes de un fill escrito que se tocan con lo grabado (0..1). */
        double coverage (const Lines& t)
        {
            int n = 0, ok = 0;
            for (const auto& [line, steps] : t.lines)
            {
                const int hits = (int) parseLine (steps.c_str()).size();
                n += hits;
                ok += voice (line).valid() ? hits : 0;
            }
            return n > 0 ? (double) ok / n : 0.0;
        }

        /** Lineas que se pueden tocar con los sonidos disponibles. */
        std::set<char> playable (const Lines& t)
        {
            std::set<char> s;
            for (const auto& l : t.lines)
                if (voice (l.first).valid())
                    s.insert (l.first);
            return s;
        }

        std::set<DrumClass> classesOf (const std::set<char>& lines)
        {
            std::set<DrumClass> c;
            for (char l : lines)
                if (voice (l).valid())
                    c.insert (voice (l).classes.begin(), voice (l).classes.end());
            return c;
        }

        template <typename Pred>
        void removeIf (Pattern& p, juce::Range<double> zone, Pred pred) const
        {
            p.hits.erase (std::remove_if (p.hits.begin(), p.hits.end(), [&] (const PatternHit& h)
                          { return inZone (h.ppq, zone) && ! isLocked (h) && pred (h); }),
                          p.hits.end());
        }

        void removeAll (Pattern& p, juce::Range<double> zone) const
        {
            removeIf (p, zone, [] (const PatternHit&) { return true; });
        }

        template <typename T>
        const T* weightedPick (const std::vector<T>& items)
        {
            float total = 0.0f;
            for (const auto& i : items) total += i.weight;
            if (items.empty() || total <= 0.0f) return nullptr;

            float r = chance() * total;
            for (const auto& i : items)
                if ((r -= i.weight) <= 0.0f)
                    return &i;
            return &items.back();
        }
    };

    //==============================================================================
    // Comparar grooves

    /** Ocupacion (0..1) de un papel en las 16 semicorcheas del primer compas. */
    std::array<float, 16> occupancy (const Lines& t, std::initializer_list<char> lines)
    {
        std::array<float, 16> o {};
        for (char c : lines)
            if (const auto* s = t.find (c))
                for (int i = 0; i < 16 && i < (int) s->size(); ++i)
                    if ((*s)[(size_t) i] != '.' && (*s)[(size_t) i] != '-')
                        o[(size_t) i] = 1.0f;
        return o;
    }

    float similarity (const Lines& a, const Lines& b)
    {
        float score = 0.0f;
        for (auto group : { std::initializer_list<char> { 'K' }, std::initializer_list<char> { 'S', 'C', 'I', 'V' },
                            std::initializer_list<char> { 'H', 'Z', 'O', 'R' } })
        {
            const auto oa = occupancy (a, group), ob = occupancy (b, group);
            float inter = 0.0f, uni = 0.0f;
            for (size_t i = 0; i < 16; ++i)
            {
                inter += juce::jmin (oa[i], ob[i]);
                uni += juce::jmax (oa[i], ob[i]);
            }
            score += uni > 0.0f ? inter / uni : 0.5f;
        }
        return score / 3.0f;
    }

    /** Casillas del backbeat (caja y palmas, sin fantasmas) en un compas. */
    std::set<int> backSteps (const Lines& g)
    {
        std::set<int> s;
        for (char c : { 'S', 'C' })
            if (const auto* l = g.find (c))
                for (const auto& h : parseLine (l->c_str()))
                    if (! h.ghost)
                        s.insert (h.step % 16);
        return s;
    }

    /** Dos grooves del genero se pueden alternar en una frase. */
    bool compatible (const Lines& a, const Lines& b)
    {
        return a.family == b.family && backSteps (a) == backSteps (b);
    }

    /** Lo que suena ahora (o lo grabado) como groove de un compas. */
    Lines grooveFromPattern (const Session& s, const Pattern& p, const juce::String& name)
    {
        const auto& rec = s.recording;
        const double qpb = rec.quartersPerBar();
        std::map<char, std::string> lines;

        for (const auto& h : p.hits)
        {
            if (! juce::isPositiveAndBelow (h.sliceIndex, (int) s.slices.size()))
                continue;

            const auto& sl = s.slices[(size_t) h.sliceIndex];
            const double inBar = std::fmod (h.ppq + 0.004, qpb);
            const int step = (int) std::round (inBar / stepQ);
            if (std::abs (inBar - step * stepQ) > 0.07 || step >= 16)
                continue;

            auto& line = lines[lineFor (sl.cls)];
            if (line.empty())
                line.assign (16, '.');

            const float level = sl.velocity * h.gain;
            const char mark = level >= 105.0f ? 'X' : level < 55.0f ? 'g' : 'x';
            auto& cell = line[(size_t) step];
            if (cell == '.' || mark == 'X')
                cell = mark;
        }

        Lines l { name, {}, 1.0f, true, true, {} };
        for (auto& [c, str] : lines)
            l.lines.push_back ({ c, str });
        return l;
    }

    //==============================================================================
    // Fills por funcion (fuentes en docs/GENEROS.md). Ademas de los fills escritos de
    // cada genero, el dado construye fills nuevos con la funcion que ese genero usa:
    // subida de caja o palmas, bajada de toms, parada, redoble de hats, llamada de
    // percusion (abanico, chamada, repique), lineal, tresillo o carrera de kicks. Las
    // celdas se combinan al azar, asi dos tiradas casi nunca dan el mismo fill.

    enum class FillFunction { Build, Pickup, Toms, Stop, HatRoll, Call, Linear, Triplet, KickRun, Count };

    const char* getFunctionName (FillFunction f)
    {
        static const char* names[] = { "subida", "anacrusa", "toms", "parada", "redoble de hats", "llamada", "lineal", "tresillo", "kicks" };
        return names[juce::jlimit (0, (int) FillFunction::Count - 1, (int) f)];
    }

    struct FillProfile
    {
        std::array<float, (size_t) FillFunction::Count> weight {};
        char back = 'S';            // backbeat: S caja, C palmas, I aro / rimshot
        char call = 'T';            // llamada: T timbal / toms, P congas / tambora, B bongo
        bool keepGroove = false;    // las subidas dejan sonar el resto del groove (electronica)
        float procedural = 0.65f;   // parte de los fills construidos (el resto, de la biblioteca)
    };

    FillProfile fillProfile (StyleId s)
    {
        using F = FillFunction;
        using S = StyleId;
        FillProfile p;
        auto w = [&p] (std::initializer_list<std::pair<F, float>> list) { for (const auto& [f, v] : list) p.weight[(size_t) f] = v; };

        switch (s)
        {
            // 4x4: subidas de caja o palmas (de corcheas a semicorcheas y fusas, con
            // crescendo), paradas y redobles cortos (Attack Magazine, MusicRadar).
            case S::House: case S::DeepHouse: case S::Techno: case S::Trance: case S::Hardstyle:
                w ({ { F::Build, 3.0f }, { F::Pickup, 2.0f }, { F::Stop, 1.5f }, { F::HatRoll, 1.0f },
                     { F::KickRun, s == S::Hardstyle ? 2.0f : s == S::Trance ? 1.0f : 0.5f } });
                p.back = 'C';
                p.keepGroove = true;
                break;
            case S::Disco: case S::Synthwave:
                w ({ { F::Toms, 2.0f }, { F::Pickup, 2.0f }, { F::Build, 1.5f }, { F::Stop, 1.0f } });
                break;
            case S::Electro: case S::MiamiBass:
                w ({ { F::Pickup, 2.0f }, { F::Stop, 2.0f }, { F::KickRun, 1.5f }, { F::Linear, 1.0f }, { F::Build, 1.0f } });
                p.keepGroove = true;
                break;
            case S::UKGarage:
                w ({ { F::Pickup, 2.0f }, { F::HatRoll, 2.0f }, { F::Linear, 1.0f }, { F::Stop, 1.0f }, { F::Build, 1.0f } });
                p.keepGroove = true;
                break;
            case S::Dubstep:
                w ({ { F::Stop, 2.0f }, { F::Build, 2.0f }, { F::HatRoll, 1.5f }, { F::Linear, 1.0f } });
                break;
            // Breaks: cortes y reordenaciones del break (edits), subidas de caja.
            case S::DnB: case S::Jungle: case S::Breakbeat:
                w ({ { F::Linear, 3.0f }, { F::Build, 2.0f }, { F::Pickup, 1.5f }, { F::Stop, 1.0f },
                     { F::Toms, s == S::Breakbeat ? 1.0f : 0.3f } });
                break;
            case S::Footwork: case S::JerseyClub:
                w ({ { F::KickRun, 3.0f }, { F::HatRoll, 1.5f }, { F::Stop, 1.0f }, { F::Pickup, 1.0f } });
                p.back = 'C';
                break;
            case S::Amapiano: case S::AfroHouse: case S::Gqom:
                w ({ { F::Call, 3.0f }, { F::Pickup, 1.5f }, { F::HatRoll, 1.0f }, { F::Stop, 1.0f }, { F::Build, 0.5f } });
                p.back = s == S::Amapiano ? 'I' : 'C';
                p.call = 'P';
                p.keepGroove = true;
                break;
            // Hip hop: pocos fills, sobre todo cortes y anacrusas.
            case S::HipHop:
                w ({ { F::Stop, 2.5f }, { F::Pickup, 2.0f }, { F::Linear, 1.0f }, { F::Toms, 0.5f } });
                p.procedural = 0.5f;
                break;
            // Trap y drill: redobles de hats a fusas y tresillos, paradas.
            case S::Trap: case S::UKDrill: case S::Phonk:
                w ({ { F::HatRoll, 3.5f }, { F::Stop, 2.0f }, { F::Triplet, 1.5f }, { F::KickRun, 1.0f }, { F::Pickup, 1.0f } });
                p.keepGroove = true;
                break;
            case S::Reggaeton: case S::Dembow: case S::BrazilianFunk: case S::NeoMambo:
                w ({ { F::Pickup, 2.5f }, { F::Call, 2.0f }, { F::Stop, 1.5f }, { F::Build, s == S::Dembow ? 1.5f : 1.0f } });
                break;
            case S::Dancehall: case S::Reggae:
                w ({ { F::Toms, 2.0f }, { F::Pickup, 2.0f }, { F::Stop, 1.0f }, { F::Call, 0.5f } });
                p.back = 'I';
                break;
            case S::Afrobeats: case S::Soca:
                w ({ { F::Call, 2.5f }, { F::Pickup, 1.5f }, { F::HatRoll, 1.0f }, { F::Stop, 1.0f } });
                p.call = 'P';
                p.keepGroove = true;
                break;
            // Latino: la percusion avisa del cambio (abanico del timbal, repique, chamada).
            case S::Salsa: case S::ChaChaCha:
                w ({ { F::Call, 4.0f }, { F::Pickup, 1.0f } });
                p.call = 'T';
                break;
            case S::Bolero: case S::Bachata:
                w ({ { F::Call, 3.0f }, { F::Pickup, 1.0f } });
                p.call = 'B';
                break;
            case S::Merengue: case S::Cumbia: case S::AfroTraditional:
                w ({ { F::Call, 3.0f }, { F::Pickup, 1.0f }, { F::Stop, s == S::Merengue ? 1.0f : 0.3f } });
                p.call = 'P';
                break;
            case S::Samba:
                w ({ { F::Call, 3.0f }, { F::Stop, 1.5f }, { F::Pickup, 1.0f } });
                p.call = 'T';
                break;
            case S::BossaNova:
                w ({ { F::Pickup, 2.0f }, { F::Toms, 1.0f }, { F::Call, 0.5f } });
                p.back = 'I';
                p.procedural = 0.5f;
                break;
            // Banda: bajadas de toms con crash, anacrusas de caja (Modern Drummer, Gear4music).
            case S::Pop: case S::Rock: case S::Indie:
                w ({ { F::Toms, 3.0f }, { F::Pickup, 2.0f }, { F::Build, 1.0f }, { F::Stop, 0.7f }, { F::Linear, 0.5f } });
                break;
            case S::Punk:
                w ({ { F::Toms, 2.0f }, { F::Build, 2.0f }, { F::Pickup, 1.5f } });
                break;
            case S::Metal:
                w ({ { F::Toms, 2.0f }, { F::KickRun, 2.5f }, { F::Build, 1.5f }, { F::Triplet, 1.0f } });
                break;
            case S::Funk: case S::Afrobeat:
                w ({ { F::Linear, 3.0f }, { F::Pickup, 2.0f }, { F::Toms, 1.0f }, { F::Stop, 1.0f },
                     { F::Call, s == S::Afrobeat ? 1.0f : 0.0f } });
                break;
            // Swing: fills en tresillo y "setups" de kick y caja.
            case S::Jazz: case S::Blues:
                w ({ { F::Triplet, 3.0f }, { F::Pickup, 2.0f }, { F::Toms, s == S::Blues ? 1.5f : 1.0f } });
                break;
            case S::None: case S::Count:
                w ({ { F::Toms, 2.0f }, { F::Pickup, 2.0f }, { F::Build, 1.0f }, { F::Stop, 1.0f }, { F::Linear, 1.0f }, { F::HatRoll, 1.0f } });
                break;
        }

        return p;
    }

    /** Construye un fill de 'steps' semicorcheas con una funcion. */
    struct FillBuilder
    {
        Context& ctx;
        const FillProfile& profile;
        int steps;
        StyleId style;

        int beats() const                  { return juce::jmax (1, steps / 4); }
        std::string blank() const          { return std::string ((size_t) steps, '.'); }
        float I() const                    { return ctx.intensity; }

        const char* pickCell (std::initializer_list<const char*> cells)
        {
            return *(cells.begin() + ctx.pickIndex ((int) cells.size()));
        }

        /** Escribe una celda de 4 pasos en el tiempo b (sin pasarse del final). */
        void put (std::string& line, int b, const char* cell) const
        {
            for (int k = 0; k < 4 && cell[k] != 0; ++k)
            {
                const int i = b * 4 + k;
                if (i < steps)
                    line[(size_t) i] = cell[k];
            }
        }

        /** Las 'x' de una celda en tonos de tom/conga: de agudo a grave a lo largo del fill. */
        std::string pitched (const std::string& rhythm) const
        {
            std::string out = rhythm;
            int count = 0, n = 0;
            for (char c : rhythm) count += (c == 'x' || c == 'X') ? 1 : 0;
            for (auto& c : out)
            {
                if (c != 'x' && c != 'X')
                    continue;
                const float pos = count > 1 ? (float) n / (float) (count - 1) : 0.0f;
                const char p = pos < 0.34f ? 'h' : pos < 0.67f ? 'm' : 'l';
                c = c == 'X' ? (char) (p - 'a' + 'A') : p;
                ++n;
            }
            return out;
        }

        Lines make (FillFunction f)
        {
            Lines l;
            l.name = juce::String ("fill: ") + getFunctionName (f);
            l.crescendo = true;
            l.replaceAll = true;
            const char back = profile.back;

            switch (f)
            {
                case FillFunction::Build:
                {
                    // De corcheas a semicorcheas; al final, fusas si hay intensidad.
                    std::string s = blank();
                    for (int i = 0; i < steps; ++i)
                    {
                        const float pos = (float) i / (float) steps;
                        const bool dense = pos >= 0.5f || I() >= 0.7f || steps <= 4;
                        if (dense || i % 2 == 0)
                            s[(size_t) i] = 'x';
                    }
                    if (I() >= 0.55f && ctx.chance() < 0.6f)
                        for (int i = juce::jmax (0, steps - (ctx.chance() < 0.5f ? 2 : 4)); i < steps; ++i)
                            s[(size_t) i] = 'r';
                    if (steps >= 8 && ctx.chance() < 0.4f)   // acentos sincopados (3+3+2) en la segunda mitad
                        for (int i : { 0, 3, 6 })
                            if (steps / 2 + i < steps && s[(size_t) (steps / 2 + i)] == 'x')
                                s[(size_t) (steps / 2 + i)] = 'X';
                    s.back() = s.back() == 'r' ? 'r' : 'X';
                    l.lines.push_back ({ back, s });
                    l.replaceAll = ! profile.keepGroove;
                    break;
                }

                case FillFunction::Pickup:
                {
                    // Anacrusa: el fill vive en el ultimo tiempo (y algo del anterior).
                    std::string s = blank(), k = blank();
                    put (s, beats() - 1, pickCell ({ "..xx", ".xxx", "x.xx", "xxxX", ".x.X", "f.xx", "..rX", "x.xX" }));
                    if (beats() >= 2 && ctx.chance() < 0.3f + 0.5f * I())
                        put (s, beats() - 2, pickCell ({ "x...", "..x.", "x.x.", "...x", "x..x" }));
                    if (ctx.chance() < 0.45f)
                        put (k, beats() - 1, pickCell ({ "X...", "X..x", "x.x." }));
                    l.lines.push_back ({ back, s });
                    if (k.find_first_not_of ('.') != std::string::npos)
                        l.lines.push_back ({ 'K', k });
                    l.replaceAll = ! profile.keepGroove;
                    break;
                }

                case FillFunction::Toms:
                {
                    // Bajada de la caja a los toms, de agudo a grave (crash al volver).
                    std::string s = blank(), rhythm = blank(), k = blank();
                    // Una idea ritmica que se repite y cambia al final, como la tocaria un bateria
                    const char* idea = I() >= 0.7f && ctx.chance() < 0.3f ? "t-t-" : pickCell ({ "xxxx", "x.xx", "xx.x", "x.x.", "xxx.", "xxxx" });
                    for (int b = 0; b < beats(); ++b)
                    {
                        const char* cell = b == beats() - 1 && beats() > 1 ? "xxxx" : idea;
                        if (b == 0 && beats() > 1 && ctx.chance() < 0.6f)
                            put (s, b, cell);
                        else
                            put (rhythm, b, cell);
                    }
                    const std::string t = pitched (rhythm);
                    if (ctx.chance() < 0.5f) k[0] = 'X';
                    if (I() >= 0.7f && ctx.chance() < 0.5f) k[(size_t) steps - 4] = 'x';
                    l.lines.push_back ({ 'T', t });
                    if (s.find_first_not_of ('.') != std::string::npos) l.lines.push_back ({ back, s });
                    if (k.find_first_not_of ('.') != std::string::npos) l.lines.push_back ({ 'K', k });
                    break;
                }

                case FillFunction::Stop:
                {
                    // Parada: todo calla y un golpe (o kick + caja) cierra antes de volver. Como
                    // mucho los dos ultimos tiempos: un compas entero callado con un golpe al
                    // final sonaba a fill vacio (antes el groove sigue).
                    const int n = juce::jmin (steps, 8);
                    std::string s ((size_t) n, '.'), k ((size_t) n, '.');
                    const int opt = ctx.pickIndex (3);
                    if (opt == 0)      { s.back() = 'X'; }
                    else if (opt == 1) { s[(size_t) n - 2] = 'X'; k[(size_t) n - 2] = 'X'; }
                    else               { k[(size_t) n - 2] = 'x'; k[(size_t) n - 1] = 'x'; s.back() = 'X'; }
                    l.lines.push_back ({ back, s });
                    if (k.find_first_not_of ('.') != std::string::npos) l.lines.push_back ({ 'K', k });
                    l.crescendo = false;
                    break;
                }

                case FillFunction::HatRoll:
                {
                    // Hats a semicorcheas con redobles de fusas o tresillos (trap, drill).
                    std::string h = blank();
                    const char* pulseCell = pickCell ({ "xxxx", "x.x.", "xxx." });
                    const char* rollCell = pickCell ({ "rrrr", "t-t-", "xxrr", "x.rr", "rrxx", "t-xx" });
                    for (int b = 0; b < beats(); ++b)
                    {
                        const bool last = b == beats() - 1;
                        const float pr = last ? 0.85f : 0.25f + 0.45f * I();
                        put (h, b, ctx.chance() < pr ? rollCell : pulseCell);
                    }
                    l.lines.push_back ({ 'H', h });
                    if (ctx.chance() < 0.3f)
                    {
                        std::string o = blank();
                        o[(size_t) steps - 2] = 'X';
                        h[(size_t) steps - 2] = '.';
                        l.lines.front().second = h;
                        l.lines.push_back ({ 'O', o });
                    }
                    l.replaceAll = false;
                    break;
                }

                case FillFunction::Call:
                {
                    // Llamada de percusion: frase sincopada (tresillo 3+3+2, cinquillo) y un
                    // redoble o carrera al final que avisa de la vuelta.
                    std::string p = blank();
                    const char* idea = pickCell ({ "X..X", "..X.", "X.X.", "x.xx", "X..x", "x.X.", "xx.x" });
                    for (int b = 0; b < beats() - 1; ++b)
                        put (p, b, idea);
                    put (p, beats() - 1, style == StyleId::Bachata || style == StyleId::Bolero ? pickCell ({ "rrrr", "xxxx", ".rrr" })
                                       : style == StyleId::Merengue ? pickCell ({ "xxxx", "xxxX", "rrxx" })
                                       : pickCell ({ ".rrr", "rrrX", "xxxx", "x.xX", "..rr" }));
                    const char line = profile.call;
                    l.lines.push_back ({ line, isPitchedLine (line) ? pitched (p) : p });
                    l.replaceAll = ! profile.keepGroove;
                    break;
                }

                case FillFunction::Linear:
                {
                    // Lineal: una voz cada vez (caja, tom, kick), como un paradiddle repartido.
                    std::string s = blank(), t = blank(), k = blank();
                    const char* cell = pickCell ({ "RLRR", "LRLL", "RLLF", "RFLF", "FRLR", "RRLF", "RLFF" });
                    for (int b = 0; b < beats(); ++b)
                    {
                        for (int i = 0; i < 4 && b * 4 + i < steps; ++i)
                        {
                            const int at = b * 4 + i;
                            if (I() < 0.4f && i % 2 == 1)
                                continue;
                            const char v = cell[i];
                            if (v == 'R') s[(size_t) at] = i == 0 ? 'X' : 'x';
                            else if (v == 'L') t[(size_t) at] = 'x';
                            else k[(size_t) at] = 'x';
                        }
                    }
                    s.back() = 'X';
                    t.back() = '.';
                    k.back() = '.';
                    l.lines.push_back ({ back, s });
                    if (t.find_first_not_of ('.') != std::string::npos) l.lines.push_back ({ 'T', pitched (t) });
                    if (k.find_first_not_of ('.') != std::string::npos) l.lines.push_back ({ 'K', k });
                    break;
                }

                case FillFunction::Triplet:
                {
                    // Tresillos (swing, shuffle, trap): de la caja a los toms.
                    std::string s = blank(), rhythm = blank();
                    for (int b = 0; b < beats(); ++b)
                    {
                        const char* cell = I() < 0.4f ? pickCell ({ "x.s.", "x...", "..s." }) : pickCell ({ "t-t-", "t-x.", "x.t-", "x.s." });
                        if (b < beats() / 2 || beats() == 1 || ctx.chance() < 0.4f)
                            put (s, b, cell);
                        else
                            put (rhythm, b, cell);
                    }
                    s.back() = s.back() == '.' ? 'X' : s.back();
                    l.lines.push_back ({ back, s });
                    if (rhythm.find_first_not_of ('.') != std::string::npos) l.lines.push_back ({ 'T', pitched (rhythm) });
                    break;
                }

                case FillFunction::KickRun:
                {
                    // Carrera de kicks: semicorcheas (metal, hardstyle) o el patron de cinco
                    // kicks del jersey club (1, 5, 9, 12, 15), tresillos de footwork.
                    std::string k = blank(), s = blank();
                    if (style == StyleId::JerseyClub && steps >= 16)
                        k = std::string ("X...X...X..X..X.").substr (0, (size_t) steps);
                    else
                        for (int b = 0; b < beats(); ++b)
                            if (b >= beats() / 2 || style == StyleId::Metal)
                                put (k, b, style == StyleId::Footwork ? pickCell ({ "t-t-", "x.t-", "t-x." })
                                                                      : pickCell ({ "xxxx", "x.xx", "xxx.", "X.xx" }));
                    if (style == StyleId::Metal)
                        for (int b = 0; b < beats(); ++b)
                            put (s, b, pickCell ({ "X...", "x.x.", "X..x" }));
                    else
                        s.back() = 'X';
                    l.lines.push_back ({ 'K', k });
                    l.lines.push_back ({ back, s });
                    l.replaceAll = style == StyleId::Metal;
                    break;
                }

                case FillFunction::Count:
                    break;
            }

            return l;
        }
    };

    /** Un fill construido para el genero, o nada si no se puede tocar con lo grabado. */
    std::optional<Lines> proceduralFill (Context& ctx, StyleId style, int steps)
    {
        const auto profile = fillProfile (style);
        FillBuilder builder { ctx, profile, juce::jmax (4, steps), style };

        std::vector<std::pair<FillFunction, float>> options;
        for (int f = 0; f < (int) FillFunction::Count; ++f)
            if (profile.weight[(size_t) f] > 0.0f)
                options.push_back ({ (FillFunction) f, profile.weight[(size_t) f] });

        // Hasta tres intentos: una funcion puede no tener sonidos (toms sin toms...).
        for (int attempt = 0; attempt < 3 && ! options.empty(); ++attempt)
        {
            float total = 0.0f;
            for (const auto& o : options) total += o.second;
            float r = ctx.chance() * total;
            size_t chosen = options.size() - 1;
            for (size_t i = 0; i < options.size(); ++i)
                if ((r -= options[i].second) <= 0.0f) { chosen = i; break; }

            // Se toca entera con lo grabado: una bajada de toms sin toms dejaba un kick y
            // una caja sueltos (sonaba a golpes al azar).
            auto l = builder.make (options[chosen].first);
            if (ctx.coverage (l) >= 0.9)
                return l;
            options.erase (options.begin() + (std::ptrdiff_t) chosen);
        }

        // Un genero de percusion en una grabacion sin ella: mejor un fill de bateria que ninguno
        for (const auto f : { FillFunction::Toms, FillFunction::Build })
        {
            auto l = builder.make (f);
            if (ctx.coverage (l) >= 0.9)
                return l;
        }

        return std::nullopt;
    }

    //==============================================================================
    // Fills reales (Groove MIDI Dataset: 517 fills de un compas tocados por bateristas,
    // ver Source/gen/FillMotifs.h). Para los generos con datos reales, el fill sale de
    // uno de ellos elegido por el contexto (tempo, intensidad, sensacion ternaria o
    // binaria, toms grabados, subestilo) y adaptado a lo grabado: se usa su final si el
    // fill es mas corto, con poca intensidad se quitan fantasmas, se orquesta con los
    // sonidos que hay y conserva parte del desfase humano. Asi no hay que inventar
    // reglas: el fraseo, los acentos y la orquestacion son de bateristas de verdad.

    float motifShare = 0.85f;   // parte de los fills que salen de fills reales (generos con datos)

    struct MotifSource { const char* family; float weight; const char* prefer; };

    /** Fills del Groove MIDI Dataset que encajan con cada genero. */
    std::vector<MotifSource> gmdSources (StyleId s)
    {
        using S = StyleId;
        switch (s)
        {
            case S::Rock: case S::Indie:     return { { "rock", 1.0f, "rock" }, { "funk", 0.2f, "funk/rock" } };
            case S::Punk:                    return { { "rock", 1.0f, "punk" } };
            case S::Metal:                   return { { "rock", 1.0f, "punk" } };
            case S::Pop:                     return { { "funk", 1.0f, "pop" }, { "rock", 0.5f, "rock" } };
            case S::Disco:                   return { { "funk", 1.0f, "soul" } };
            case S::Funk:                    return { { "funk", 1.0f, "funk" } };
            case S::Afrobeat:                return { { "funk", 1.0f, "neworleans" }, { "latin", 0.3f, "afrocuban" } };
            case S::Blues:                   return { { "funk", 1.0f, "purdieshuffle" }, { "jazz", 0.5f, "jazz" } };
            case S::HipHop:                  return { { "hiphop", 1.0f, "hiphop" } };
            case S::Breakbeat:               return { { "hiphop", 1.0f, "hiphop" }, { "funk", 0.5f, "funk" } };
            case S::Jazz:                    return { { "jazz", 1.0f, "jazz" } };
            case S::Reggae: case S::Dancehall: return { { "reggae", 1.0f, "reggae" } };
            case S::Salsa: case S::ChaChaCha: case S::Bolero: return { { "latin", 1.0f, "afrocuban" } };
            case S::Samba: case S::BossaNova: return { { "latin", 1.0f, "samba" }, { "latin", 0.5f, "baiao" } };
            // Sin genero: fills reales de cualquier estilo; los elige el contexto (tempo, densidad).
            case S::None:                    return { { "rock", 1.0f, "rock" }, { "funk", 1.0f, "funk" }, { "hiphop", 0.7f, "hiphop" },
                                                      { "latin", 0.6f, "latin" }, { "reggae", 0.5f, "reggae" }, { "jazz", 0.4f, "jazz" } };
            default:                         return {};
        }
    }

    /** Fills reales que encajan con cada genero: los del GMD de su familia y los suyos de la
        biblioteca MIDI (family = key del estilo). Vacio = el genero no tiene datos. */
    std::vector<MotifSource> motifSources (StyleId s)
    {
        auto out = gmdSources (s);
        static const std::map<juce::String, const char*> withLibrary = []
        {
            std::map<juce::String, const char*> keys;
            for (int m = 0; m < getNumFillMotifs(); ++m)
                if (juce::String (getFillMotif (m).style) == "lib")
                    keys.emplace (getFillMotif (m).family, getFillMotif (m).family);
            return keys;
        }();
        if (s == StyleId::None)
        {
            // Sin genero: tambien los de la biblioteca MIDI de todos los generos (antes solo
            // los del GMD); los elige el contexto (tempo, densidad, instrumentos grabados).
            for (const auto& [key, family] : withLibrary)
                out.push_back ({ family, 0.3f, "lib" });
        }
        else if (withLibrary.count (getStyle (s).key) != 0)
            out.push_back ({ getStyle (s).key, out.empty() ? 1.0f : 0.5f, "lib" });
        return out;
    }

    bool swingFeel (StyleId s)    { return s == StyleId::Jazz || s == StyleId::Blues; }

    /** Fills tocados a su rejilla: los del Groove MIDI Dataset van sin cuantizar (mediana de 17 ms
        fuera de la rejilla, un 44 % a mas de 20 ms) y los grooves si lo estan, asi que encima de un
        loop sonaban a golpes sueltos. Cada tiempo elige la subdivision que mejor explica sus golpes
        (semicorcheas, tresillos o, en los redobles, sextillos y fusas). Posiciones en 1/24 de negra;
        un golpe que cae en el 1 siguiente da -1. */
    std::vector<double> onTheGrid (const std::vector<FillMotifHit>& hits, bool ternary)
    {
        std::vector<double> x;
        for (const auto& h : hits)
            x.push_back ((double) h.pos + (double) h.micro / 100.0);

        // Lo que el bateria iba adelantado o retrasado en todo el fill no es ritmo
        if (! x.empty())
        {
            std::vector<double> off;
            for (double v : x)
                off.push_back (v - 6.0 * std::round (v / 6.0));
            std::nth_element (off.begin(), off.begin() + (std::ptrdiff_t) (off.size() / 2), off.end());
            const double lean = off[off.size() / 2];
            for (auto& v : x)
                v -= lean;
        }

        std::vector<double> out (x.size(), -1.0);
        const auto nearest = [] (double v, double g) { return g * std::round (v / g); };

        for (int beat = 0; beat < 4; ++beat)
        {
            std::vector<size_t> in;
            for (size_t i = 0; i < x.size(); ++i)
                if (x[i] >= beat * 24 - 1.5 && x[i] < (beat + 1) * 24 - 1.5)
                    in.push_back (i);
            if (in.empty())
                continue;

            double bestGrid = 6.0, bestCost = 1.0e9;
            for (const auto& [grid, penalty] : std::initializer_list<std::pair<double, double>>
                 { { 6.0, 0.0 }, { 8.0, ternary ? 0.0 : 2.0 }, { 4.0, 3.0 }, { 3.0, 3.0 } })
            {
                if (grid < 6.0 && in.size() < 5)
                    continue;
                double cost = penalty;
                for (size_t i : in)
                {
                    const double d = x[i] - nearest (x[i], grid);
                    cost += d * d / (double) in.size();
                }
                if (cost < bestCost)
                {
                    bestCost = cost;
                    bestGrid = grid;
                }
            }

            for (size_t i : in)
                if (const double q = nearest (x[i], bestGrid); q >= 0.0 && q < 96.0)
                    out[i] = q;
        }
        return out;
    }

    /** Donde caen de verdad las semicorcheas del loop, en negras: un fill a rejilla pegado a un groove
        con sensacion se notaria como un cambio de baterista. */
    std::array<double, 4> feelOfPattern (const Pattern& p)
    {
        std::array<std::vector<double>, 4> offsets;
        for (const auto& h : p.hits)
        {
            const double step = std::round (h.ppq * 4.0);
            const double off = h.ppq - step / 4.0;
            if (std::abs (off) < 0.07)
                offsets[(size_t) (((long long) step % 4 + 4) % 4)].push_back (off);
        }

        std::array<double, 4> feel {};
        for (size_t i = 0; i < 4; ++i)
            if (offsets[i].size() >= 3)
            {
                std::nth_element (offsets[i].begin(), offsets[i].begin() + (std::ptrdiff_t) (offsets[i].size() / 2), offsets[i].end());
                feel[i] = offsets[i][offsets[i].size() / 2];
            }
        return feel;
    }

    struct PlacedHit { double offset; char line; char pitch; float gain; bool ghost, accent; };
    struct MotifFill { juce::String name; std::vector<PlacedHit> hits; };

    std::optional<MotifFill> motifFill (Context& ctx, StyleId style, double lengthQ)
    {
        const auto sources = motifSources (style);
        if (sources.empty() || lengthQ < 0.9)
            return std::nullopt;

        const float I = ctx.intensity;
        const int beats = juce::jlimit (1, 4, (int) std::round (lengthQ));
        const int from = (4 - beats) * 24;
        const auto* allHits = getFillMotifHits();
        const bool haveToms = ctx.voice ('T').valid();
        const double recBpm = ctx.session.recording.bpm;

        // Que parte de un fill real se puede tocar con lo grabado (sus notas sin instrumento
        // no suenan). Un fill de toms en una grabacion sin toms deja huecos: se eligen fills
        // que se tocan casi enteros con los instrumentos que hay.
        std::map<char, bool> playableLine;
        auto playable = [&] (char line)
        {
            auto it = playableLine.find (line);
            if (it == playableLine.end())
                it = playableLine.emplace (line, ctx.voice (line).valid()).first;
            return it->second;
        };
        auto coverageOf = [&] (int m, int fromPos)
        {
            const auto& f = getFillMotif (m);
            int n = 0, ok = 0;
            for (int k = f.first; k < f.first + f.count; ++k)
                if (allHits[k].pos + 3 >= fromPos)
                {
                    ++n;
                    ok += playable (allHits[k].line) ? 1 : 0;
                }
            return n > 0 ? (double) ok / n : 0.0;
        };

        // Densidad que pide la intensidad, relativa al estilo: con poca, un fill sencillo
        // para ese estilo (percentil 15 de sus fills reales); con mucha, uno denso (85).
        // Un fill "sencillo" de hip hop es mas denso que uno de jazz o de reggae.
        auto densityRange = [] (const char* family)
        {
            static std::map<juce::String, std::pair<float, float>> cache;
            if (auto it = cache.find (family); it != cache.end())
                return it->second;
            std::vector<float> d;
            for (int m = 0; m < getNumFillMotifs(); ++m)
                if (juce::String (getFillMotif (m).family) == family)
                    d.push_back ((float) getFillMotif (m).count / 4.0f);
            std::sort (d.begin(), d.end());
            const auto range = d.empty() ? std::make_pair (1.6f, 5.2f)
                                         : std::make_pair (d[(size_t) (0.15 * (d.size() - 1))], d[(size_t) (0.85 * (d.size() - 1))]);
            return cache[family] = range;
        };

        const bool percussive = ctx.settings.addedPercussion && ! percussionOf (style).empty();

        struct Scored { int index; double score; };
        std::vector<Scored> scored;
        for (int m = 0; m < getNumFillMotifs(); ++m)
        {
            const auto& motif = getFillMotif (m);
            double w = 0.0;
            for (const auto& src : sources)
                if (juce::String (motif.family) == src.family)
                    w = juce::jmax (w, (double) src.weight * (juce::String (motif.style).contains (src.prefer) ? 2.0 : 1.0));
            if (w <= 0.0)
                continue;

            // Solo cuenta lo que va a sonar (las notas sin su instrumento grabado no se tocan).
            int n = 0, all = 0, triplets = 0, first = 96, last = -1, percussion = 0;
            std::array<int, 4> perBeat {};
            std::array<bool, 4> pulse {};
            for (int k = motif.first; k < motif.first + motif.count; ++k)
            {
                const auto& h = allHits[k];
                if (h.pos + 3 < from)
                    continue;
                ++all;
                if (! playable (h.line))
                    continue;
                ++n;
                percussion += std::strchr ("PBWZVA", h.line) != nullptr ? 1 : 0;
                triplets += (h.pos % 6 != 0 && h.pos % 4 == 0) ? 1 : 0;
                ++perBeat[(size_t) juce::jlimit (0, 3, (h.pos + 2) / 24)];
                pulse[(size_t) juce::jlimit (0, 3, (h.pos + 2) / 24)] = pulse[(size_t) juce::jlimit (0, 3, (h.pos + 2) / 24)] || h.line == 'H' || h.line == 'O' || h.line == 'R';
                first = juce::jmin (first, (int) h.pos);
                last = juce::jmax (last, (int) h.pos);
            }
            const double coverage = all > 0 ? (double) n / all : 0.0;
            if (n < 2 || coverage < 0.6)
                continue;

            const double density = (double) n / beats;
            const double tripletShare = (double) triplets / n;
            const auto [lo, hi] = densityRange (motif.family);
            const float targetDensity = lo + (hi - lo) * I;
            double s = w;
            s *= std::exp (-2.0 * std::abs (std::log (juce::jmax (40.0, (double) motif.bpm) / juce::jmax (40.0, recBpm))));   // tempo parecido
            s *= std::exp (-std::abs (density - targetDensity) / 1.5);                                                     // densidad de la intensidad
            s *= swingFeel (style) ? (tripletShare > 0.15 ? 1.0 : 0.4) : (tripletShare > 0.4 ? 0.4 : 1.0);               // sensacion ternaria o binaria
            s *= percussive ? 1.0 + 6.0 * (double) percussion / n : 1.0;                                                     // en su genero, los que llevan percusion
            s *= std::pow (coverage, 4.0);                                                                                  // se toca casi entero con lo grabado

            // Tiene que sonar a frase que lleva al 1: un tiempo vacio, un arranque tardio o un final
            // que se apaga antes de tiempo se oian como golpes sueltos.
            int emptyBeats = 0, pulseBeats = 0;
            for (int b = from / 24; b < 4; ++b)
            {
                emptyBeats += perBeat[(size_t) b] == 0 ? 1 : 0;
                pulseBeats += pulse[(size_t) b] ? 1 : 0;
            }
            s *= std::pow (0.05, emptyBeats);
            s *= first > from + 6 ? 0.3 : 1.0;
            s *= last < 84 ? 0.4 : 1.0;
            s *= beats >= 3 && pulseBeats >= beats ? 0.3 : 1.0;      // con el hat de principio a fin es un groove, no un fill
            scored.push_back ({ m, s });
        }
        if (scored.empty())
            return std::nullopt;

        // Entre los 20 que mejor encajan, al azar segun lo bien que encajan: variedad sin
        // salirse del contexto.
        std::sort (scored.begin(), scored.end(), [] (const Scored& a, const Scored& b) { return a.score > b.score; });
        scored.resize (juce::jmin ((size_t) 20, scored.size()));
        double total = 0.0;
        for (const auto& c : scored) total += c.score;
        double r = ctx.chance() * total;
        int chosen = scored.back().index;
        for (const auto& c : scored)
            if ((r -= c.score) <= 0.0) { chosen = c.index; break; }

        const auto& motif = getFillMotif (chosen);
        std::vector<FillMotifHit> hits;
        for (int k = motif.first; k < motif.first + motif.count; ++k)
            if (allHits[k].pos + 3 >= from)
                hits.push_back (allHits[k]);

        // Variacion, como la de un bateria que no repite igual un fill aprendido: un tiempo se
        // toca con el mismo ritmo en otros tambores. Mas a menudo en las familias con pocos
        // fills grabados (reggae, hip hop, latinos), para que no suenen siempre los mismos.
        auto familySize = [] (const char* family)
        {
            static std::map<juce::String, int> cache;
            if (auto it = cache.find (family); it != cache.end())
                return it->second;
            int n = 0;
            for (int m = 0; m < getNumFillMotifs(); ++m)
                n += juce::String (getFillMotif (m).family) == family ? 1 : 0;
            return cache[family] = n;
        };
        auto tomRank = [] (char pitch) { return pitch == 'h' ? 0 : pitch == 'l' ? 2 : 1; };   // de agudo a grave

        juce::String varied;

        // Los de jazz no: reorquestados se parecen mucho menos a los reales (del 83 % al 69-71 %
        // en BeatShufflerAudit, aun respetando los tresillos).
        const bool jazz = juce::String (motif.family) == "jazz";
        if (beats >= 2 && ! jazz && ctx.chance() < juce::jlimit (0.2, 0.6, 1.0 - familySize (motif.family) / 150.0))
        {
            // Un final de otro fill no se empalma: dos frases de bateristas distintos no hacen una.
            if (haveToms)
            {
                // El mismo ritmo en otros tambores: un tiempo de caja pasa a un tom (en el
                // sitio que deja bajar los toms), o uno de toms pasa a la caja. Solo con toms
                // grabados: sin ellos seria tocar en la caja las notas de un tom.
                const int beat = from <= 24 && ctx.chance() < 0.5 ? 1 : 2;
                int snares = 0, toms = 0, before = -1, after = -1;
                for (const auto& h : hits)
                {
                    const int b = h.pos / 24;
                    if (b == beat && h.level > 0) { snares += h.line == 'S' ? 1 : 0; toms += h.line == 'T' ? 1 : 0; }
                    if (h.line == 'T' && b < beat) before = tomRank (h.pitch);
                    if (h.line == 'T' && b > beat && after < 0) after = tomRank (h.pitch);
                }
                if (snares >= 2 && toms == 0)
                {
                    int rank = before >= 0 ? before : after >= 0 ? after : beat - 1;
                    if (after >= 0) rank = juce::jmin (rank, after);
                    for (auto& h : hits)
                        if (h.pos / 24 == beat && h.line == 'S' && h.level > 0)
                        {
                            h.line = 'T';
                            h.pitch = rank == 0 ? 'h' : rank == 2 ? 'l' : 'm';
                        }
                    varied = " + caja en toms";
                }
                else if (toms >= 2 && snares == 0)
                {
                    for (auto& h : hits)
                        if (h.pos / 24 == beat && h.line == 'T')
                        {
                            h.line = 'S';
                            h.pitch = 0;
                        }
                    varied = " + toms en caja";
                }
            }
        }

        MotifFill fill;
        fill.name = juce::String ("fill real: ") + motif.style + varied;
        const auto grid = onTheGrid (hits, swingFeel (style));
        const auto feel = ctx.base != nullptr ? feelOfPattern (*ctx.base) : std::array<double, 4> {};
        for (size_t i = 0; i < hits.size(); ++i)
        {
            const auto& h = hits[i];
            if (grid[i] < from)
                continue;   // fuera de la zona o en el 1 siguiente, que ya lo toca el loop
            if (h.level == 0 && I < 0.3f && ctx.chance() < 0.6f)
                continue;   // con poca intensidad, menos fantasmas
            const int cell = (int) grid[i];
            const double groove = cell % 6 == 0 ? feel[(size_t) ((cell / 6) % 4)] : 0.0;   // la sensacion del loop
            fill.hits.push_back ({ juce::jmax (0.0, (grid[i] - from) / 24.0 + groove), h.line, h.pitch,
                                   h.level == 2 ? 1.0f : h.level == 1 ? 0.78f : 0.35f, h.level == 0, h.level == 2 });
        }
        return fill;
    }

    //==============================================================================
    // Fills

    /** Coloca un fill del genero que acaba en range.getEnd(). Las lineas 'keep' del
        genero siguen sonando debajo. Devuelve la zona que ocupo. */
    juce::Range<double> applyFill (Context& ctx, Pattern& out, StyleId style, const Lines* skeleton,
                                   juce::Range<double> range, GenerationReport* report)
    {
        const auto& st = getStyle (style);
        const auto& lib = getLibrary (style);
        const int needed = juce::jmax (1, (int) std::round (range.getLength() / stepQ));
        const float I = ctx.intensity;

        // Lineas del groove que siguen sonando debajo del fill (con los sonidos del groove)
        // y las del fill, resueltas como fill: solo con su instrumento grabado.
        auto keepFor = [&] (auto inFill)
        {
            std::set<char> keep;
            if (skeleton != nullptr)
                for (const char* k = st.keep; *k != 0; ++k)
                    if (skeleton->find (*k) != nullptr && ctx.grooveVoice (*k).valid() && ! inFill (*k))
                        keep.insert (*k);
            return keep;
        };
        Context::FillScope fillScope (ctx);

        // 1. Fill real elegido por el contexto (generos con datos de bateristas).
        if (ctx.chance() < motifShare)
            if (auto motif = motifFill (ctx, style, range.getLength()))
            {
                std::set<char> lines;
                for (const auto& h : motif->hits)
                    if (ctx.voice (h.line).valid()) lines.insert (h.line);

                const auto keep = keepFor ([&] (char k) { return lines.count (k) != 0; });
                const auto keepClasses = ctx.grooveClassesOf (keep);
                for (auto it = lines.begin(); it != lines.end();)
                {
                    bool clash = false;
                    for (auto c : ctx.voice (*it).classes) clash = clash || keepClasses.count (c) != 0;
                    it = clash ? lines.erase (it) : std::next (it);
                }

                if (! lines.empty())
                {
                    ctx.removeIf (out, range, [&] (const PatternHit& h) { return keepClasses.count (ctx.classOf (h)) == 0; });
                    GenerationReport::Fill info { range, motif->name, {} };
                    for (const auto& h : motif->hits)
                    {
                        const double q = range.getStart() + h.offset;
                        if (! inZone (q, range))
                            continue;
                        ++info.notes;
                        if (lines.count (h.line) == 0)
                        {
                            ++info.dropped;   // sin su instrumento grabado (o protegido): no suena
                            continue;
                        }
                        const auto& v = ctx.voice (h.line);
                        const StepHit sh { h.offset, h.gain, h.pitch, h.ghost, h.accent, 0 };
                        if (ctx.addFillHit (out, ctx.pick (v, sh), q, h.gain))
                            ++info.played;
                        else
                            ++info.merged;
                        info.otherInstrument += v.cls != fillChainFor (h.line).front() ? 1 : 0;
                    }

                    if (report != nullptr)
                    {
                        for (char c : keep) info.keptLines << c;
                        report->fills.push_back (info);
                    }
                    return range;
                }
            }

        // 2. Fill construido con una funcion del genero, o uno escrito de su biblioteca.
        // De los escritos, la misma duracion pesa mas; los cortos van al final; de los
        // largos se usa su final.
        std::vector<Lines> candidates;
        if (ctx.chance() < fillProfile (style).procedural)
            if (auto built = proceduralFill (ctx, style, needed))
                candidates.push_back (*built);

        if (candidates.empty())
            for (const auto& [f, w] : lib.fills)
            {
                auto l = toLines (*f, w);
                const double cover = ctx.coverage (l);
                if (cover < 0.75)
                    continue;
                l.weight *= (l.length() == needed ? 3.0f : 1.0f) * (float) std::pow (cover, 4.0);
                candidates.push_back (l);
            }

        if (candidates.empty())
            if (auto built = proceduralFill (ctx, style, needed))
                candidates.push_back (*built);

        const auto* fill = ctx.weightedPick (candidates);
        if (fill == nullptr)
            return {};

        // Lineas del groove que no paran durante el fill.
        auto keep = keepFor ([&] (char k) { return fill->find (k) != nullptr; });
        auto keepClasses = ctx.grooveClassesOf (keep);

        // Las lineas del fill que caerian en un sonido protegido no se tocan.
        const auto withoutProtected = [&]
        {
            auto free = ctx.playable (*fill);
            for (auto it = free.begin(); it != free.end();)
            {
                bool clash = false;
                for (auto c : ctx.voice (*it).classes)
                    clash = clash || keepClasses.count (c) != 0;
                it = clash ? free.erase (it) : std::next (it);
            }
            return free;
        };
        auto lines = withoutProtected();

        // En un genero de percusion tocado con una bateria, las lineas que no paran ocupan la caja y el hat y
        // el fill se quedaba sin nada que tocar: cumbia salia sin fill la mitad de las veces. Manda el fill.
        if (lines.empty())
        {
            const auto wanted = ctx.classesOf (ctx.playable (*fill));
            for (auto it = keep.begin(); it != keep.end();)
            {
                bool clash = false;
                for (auto c : ctx.grooveClassesOf ({ *it }))
                    clash = clash || wanted.count (c) != 0;
                it = clash ? keep.erase (it) : std::next (it);
            }
            keepClasses = ctx.grooveClassesOf (keep);
            lines = withoutProtected();
        }

        if (lines.empty())
            return {};

        const int len = fill->length();
        const double skip = len > needed ? (len - needed) * stepQ : 0.0;
        const double start = len > needed ? range.getStart() - skip : range.getEnd() - len * stepQ;

        // Intensidad baja: version sencilla (corcheas en vez de semicorcheas, sin fusas).
        Lines shaped = *fill;
        if (I < 0.35f)
            for (auto& [c, steps] : shaped.lines)
                for (size_t i = 0; i < steps.size(); ++i)
                {
                    if (i % 2 == 1 && steps[i] != '-')
                        steps[i] = '.';
                    if (steps[i] == 'r' || steps[i] == 't')
                        steps[i] = 'x';
                    if (steps[i] == '-')
                        steps[i] = '.';
                }

        // El groove sigue hasta la primera nota: una anacrusa de un tiempo vaciaba el compas entero y sonaba a
        // que se habia parado todo. En una parada ese hueco es lo que se busca.
        double firstNote = range.getEnd();
        for (const auto& [line, steps] : shaped.lines)
            if (lines.count (line) != 0)
                for (size_t i = 0; i < steps.size(); ++i)
                    if (steps[i] != '.' && steps[i] != '-')
                    {
                        firstNote = juce::jmin (firstNote, start + (double) i * stepQ);
                        break;
                    }
        const double fillStart = juce::jmax (range.getStart(), start + skip);
        const bool leavesGap = fill->name.endsWith (getFunctionName (FillFunction::Stop));
        const juce::Range<double> used (leavesGap ? fillStart : juce::jmax (fillStart, firstNote), range.getEnd());

        const auto fillClasses = ctx.classesOf (lines);
        if (fill->replaceAll)
            ctx.removeIf (out, used, [&] (const PatternHit& h) { return keepClasses.count (ctx.classOf (h)) == 0; });
        else
            ctx.removeIf (out, used, [&] (const PatternHit& h) { return fillClasses.count (ctx.classOf (h)) != 0; });

        ctx.placeFill (out, shaped, lines, start, used, fill->crescendo, skip);

        if (report != nullptr)
        {
            juce::String kept;
            for (char c : keep)
                kept << c;
            report->fills.push_back ({ used, fill->name, kept });
        }

        return used;
    }

    void crashAfter (Context& ctx, Pattern& out, StyleId style, double at, juce::Range<double> zone)
    {
        if (! getStyle (style).crashAfterFill || ctx.intensity <= 0.5f || ! ctx.has (DrumClass::Crash))
            return;

        if (at >= ctx.length - 1.0e-9)
            at = 0.0;

        if (inZone (at, zone))
            ctx.add (out, ctx.loudest (DrumClass::Crash), at, 1.0f);
    }

    /** Duracion de un fill de frase segun la intensidad. */
    double phraseFillLength (Context& ctx, bool atEnd)
    {
        const float I = ctx.intensity;
        if (I < 0.4f)  return ctx.beat;
        if (I < 0.75f) return 2.0 * ctx.beat;
        return ctx.chance() < (atEnd ? 0.6f : 0.3f) ? ctx.quartersPerBar : 2.0 * ctx.beat;
    }

    struct Bars
    {
        int first = 0, count = 1, phrase = 1;
    };

    Bars barsOf (const Context& ctx, juce::Range<double> zone)
    {
        Bars b;
        b.first = (int) std::floor (zone.getStart() / ctx.quartersPerBar + 1.0e-9);
        const int end = (int) std::ceil (zone.getEnd() / ctx.quartersPerBar - 1.0e-9);
        b.count = juce::jmax (1, end - b.first);
        b.phrase = b.count >= 4 ? 4 : b.count;
        return b;
    }

    //==============================================================================
    // Variacion con genero: el genero manda compas a compas.

    Pattern genreVariation (Context& ctx, const Pattern& base, juce::Range<double> zone, GenerationReport* report)
    {
        const auto style = ctx.settings.style;
        const auto& st = getStyle (style);
        const float I = ctx.intensity;

        std::vector<Lines> grooves;
        for (const auto& g : getLibrary (style).grooves)
            grooves.push_back (toLines (g));

        std::vector<int> usable;
        for (int i = 0; i < (int) grooves.size(); ++i)
            if (! ctx.playable (grooves[(size_t) i]).empty())
                usable.push_back (i);

        if (usable.empty())
            return base;

        const juce::String fixedChars (st.fixed), coreChars (st.core);
        auto isFree = [&] (char c) { return ! fixedChars.containsChar (c) && ! coreChars.containsChar (c); };

        // 1. Groove principal: los del genero ordenados por parecido a lo que suena; la
        //    intensidad abre el abanico poco a poco (0 % = el mas parecido; 100 % = cualquiera,
        //    segun su peso). Antes saltaba de golpe de "uno de los 3 mas parecidos" a
        //    "cualquiera" al pasar del 30 %.
        int main = usable.front();
        if (usable.size() > 1)
        {
            const auto now = grooveFromPattern (ctx.session, base, "ahora");
            // Los grooves tocados (con tempo) encajan mejor cerca del tempo de la grabacion; a
            // medio o doble tiempo tambien, algo menos (muchos MIDI de reggae estan a doble tiempo).
            const double recBpm = ctx.session.recording.bpm;
            auto tempoFit = [recBpm] (const Lines& g)
            {
                if (g.bpm <= 0.0f || recBpm <= 0.0)
                    return 1.0f;
                double r = std::abs (std::log2 ((double) g.bpm / recBpm));
                r = juce::jmin (r, std::abs (r - 1.0) + 0.15);
                return 0.5f + 0.5f * (float) std::exp (-1.5 * r);
            };
            std::vector<float> score (grooves.size(), 0.0f);
            for (int i : usable)
                score[(size_t) i] = (similarity (now, grooves[(size_t) i]) + 0.04f * grooves[(size_t) i].weight) * tempoFit (grooves[(size_t) i]);
            auto ranked = usable;
            std::sort (ranked.begin(), ranked.end(), [&] (int a, int b) { return score[(size_t) a] > score[(size_t) b]; });
            // Abanico por parecido: con poca intensidad, solo los grooves casi tan parecidos como
            // el mejor; con toda, cualquiera (abre despacio al principio: I al cuadrado). Abrirlo por
            // numero de grooves daba saltos con la biblioteca MIDI (rock: cambio de 0,07 a 0,49 al
            // 25 %). Con pocos grooves (8 o menos), como antes.
            const float top = score[(size_t) ranked.front()], low = score[(size_t) ranked.back()];
            const float threshold = top - I * I * (top - low);
            int open = 0;
            while (open < (int) ranked.size() && score[(size_t) ranked[(size_t) open]] >= threshold - 1.0e-6f)
                ++open;
            open = juce::jmax (open, 1 + (int) std::round (I * (float) (juce::jmin ((int) ranked.size(), 8) - 1)));
            std::vector<Lines> pickable;
            for (int k = 0; k < open; ++k) pickable.push_back (grooves[(size_t) ranked[(size_t) k]]);
            const auto* g = ctx.weightedPick (pickable);
            main = ranked[(size_t) (g - pickable.data())];
        }

        std::vector<int> compat;
        for (int i : usable)
            if (i != main && compatible (grooves[(size_t) main], grooves[(size_t) i]))
                compat.push_back (i);

        // 2. Plan de la frase: que groove lleva cada compas (esqueleto) y de cual
        //    salen los adornos (el mismo donante toda la frase).
        const auto bars = barsOf (ctx, zone);
        std::vector<int> skeleton ((size_t) bars.count, main), decor ((size_t) bars.count, main);

        // Variante en el ultimo compas de la frase desde el 10 % (y en el segundo desde el
        // 60 %), cada vez mas probable: la perilla cambia el resultado de forma continua.
        if (! compat.empty() && I >= 0.1f && bars.phrase > 1)
            for (int b = 0; b < bars.count; ++b)
            {
                const int p = b % bars.phrase;
                const float pr = p == bars.phrase - 1 ? (I - 0.1f) / 0.9f * 0.9f
                               : (p == 1 && bars.phrase == 4 && I >= 0.6f) ? (I - 0.6f) / 0.4f * 0.5f : 0.0f;
                if (ctx.chance() < pr)
                    skeleton[(size_t) b] = compat[(size_t) ctx.pickIndex ((int) compat.size())];
            }

        if (! compat.empty() && I >= 0.3f)
            for (int ph = 0; ph < bars.count; ph += bars.phrase)
            {
                const int donor = ctx.chance() < (I - 0.3f) * 1.2f ? compat[(size_t) ctx.pickIndex ((int) compat.size())] : main;
                for (int b = ph; b < juce::jmin (bars.count, ph + bars.phrase); ++b)
                    decor[(size_t) b] = donor;
            }

        // Ninguna otra linea puede sonar con el sonido de una linea fija (si no hay
        // clave y la cascara cae en el mismo aro, la cascara se calla).
        auto fixedClassesOf = [&] (int b)
        {
            std::set<char> fixedLines;
            for (char c : ctx.playable (grooves[(size_t) skeleton[(size_t) b]]))
                if (fixedChars.containsChar (c))
                    fixedLines.insert (c);
            return ctx.classesOf (fixedLines);
        };

        auto collides = [&] (char c, const std::set<DrumClass>& fixed)
        {
            for (auto cls : ctx.voice (c).classes)
                if (fixed.count (cls) != 0)
                    return true;
            return false;
        };

        auto skeletonLines = [&] (int b)
        {
            const auto fixed = fixedClassesOf (b);
            std::set<char> s;
            for (char c : ctx.playable (grooves[(size_t) skeleton[(size_t) b]]))
                if (fixedChars.containsChar (c) || (coreChars.containsChar (c) && ! collides (c, fixed)))
                    s.insert (c);
            return s;
        };

        auto decorLines = [&] (int b)
        {
            const auto fixed = fixedClassesOf (b);
            std::set<char> s;
            for (char c : ctx.playable (grooves[(size_t) decor[(size_t) b]]))
                if (isFree (c) && ! collides (c, fixed))
                    s.insert (c);
            return s;
        };

        // 3. Quitar en la zona: kick y backbeat siempre (los define el genero), los
        //    sonidos que va a tocar y, con intensidad, lo que el genero no usa.
        std::set<DrumClass> used, fixedClasses;
        for (int b = 0; b < bars.count; ++b)
        {
            const auto sk = skeletonLines (b);
            for (auto c : ctx.classesOf (sk)) used.insert (c);
            for (auto c : ctx.classesOf (decorLines (b))) used.insert (c);
            for (char c : sk)
                if (fixedChars.containsChar (c))
                    for (auto cls : ctx.voice (c).classes)
                        fixedClasses.insert (cls);
        }

        std::set<DrumClass> foreign;
        for (const auto& h : base.hits)
            if (inZone (h.ppq, zone) && used.count (ctx.classOf (h)) == 0)
                foreign.insert (ctx.classOf (h));

        std::set<DrumClass> drop;
        for (auto c : foreign)
            if (I > 0.5f && ctx.chance() < (I - 0.5f) * 2.0f)
                drop.insert (c);

        // El pulso del groove sustituye al grabado: si el groove lleva la cuenta en el ride (o
        // en el shaker), el hat cerrado grabado se calla, como un bateria que pasa al ride; y al
        // reves. Antes sonaban los dos (BeatShufflerAudit, grooves de metal y jazz). El hat
        // abierto no cuenta: suele ser un acento junto al cerrado.
        auto keepsTime = [] (DrumClass c) { return c == DrumClass::ClosedHat || c == DrumClass::Ride || c == DrumClass::Shaker; };
        bool grooveKeepsTime = false;
        for (auto c : used)
            grooveKeepsTime = grooveKeepsTime || keepsTime (c);
        if (grooveKeepsTime)
            for (auto c : foreign)
                if (keepsTime (c))
                    drop.insert (c);

        Pattern out = base;
        ctx.removeIf (out, zone, [&] (const PatternHit& h)
        {
            const auto r = ctx.roleOf (h);
            const auto c = ctx.classOf (h);
            return r == Role::Kick || r == Role::Back || used.count (c) != 0 || drop.count (c) != 0;
        });

        // 4. Colocar compas a compas.
        for (int b = 0; b < bars.count; ++b)
        {
            const int absBar = bars.first + b;
            const double barStart = absBar * ctx.quartersPerBar;
            const auto& sk = grooves[(size_t) skeleton[(size_t) b]];

            ctx.placeBar (out, sk, skeletonLines (b), barStart, absBar, zone, I * 0.5f, st.fixed);
            ctx.placeBar (out, grooves[(size_t) decor[(size_t) b]], decorLines (b), barStart, absBar, zone, I, st.fixed);

            if (report != nullptr)
                report->bars.push_back ({ barStart, skeleton[(size_t) b], decor[(size_t) b], absBar % sk.bars() });
        }

        // 5. Adornos que el genero admite: nunca sobre una linea fija.
        if (I > 0.1f)
        {
            const float amount = (I - 0.1f) / 0.9f;
            const char ghostLine = coreChars.containsChar ('S') ? 'S' : coreChars.containsChar ('C') ? 'C' : 0;

            if (ghostLine != 0 && st.ghostProb > 0.0f && ctx.voice (ghostLine).valid()
                && fixedClasses.count (ctx.voice (ghostLine).cls) == 0)
            {
                const auto& v = ctx.voice (ghostLine);
                for (double q = std::ceil (zone.getStart() / stepQ - 1.0e-9) * stepQ; q < zone.getEnd() - 1.0e-9; q += stepQ)
                {
                    if (ctx.chance() >= st.ghostProb * amount * 0.35f)
                        continue;
                    bool busy = false;
                    for (const auto& h : out.hits)
                        busy = busy || (ctx.roleOf (h) == Role::Back && std::abs (h.ppq - q) < 0.13);
                    if (! busy)
                        ctx.add (out, ctx.pick (v, { 0.0, 0.3f, 0, true, false, 0 }), q, 0.3f);
                }
            }

            const auto& hat = ctx.voice ('H');
            if (! fixedChars.containsChar ('H') && st.rollProb > 0.0f && hat.valid() && fixedClasses.count (hat.cls) == 0)
            {
                for (double bt = std::ceil (zone.getStart() / ctx.beat - 1.0e-9) * ctx.beat; bt < zone.getEnd() - 1.0e-9; bt += ctx.beat)
                {
                    if (ctx.chance() >= st.rollProb * amount * 0.6f)
                        continue;

                    // Solo donde ya hay hats de ese tipo (no inventa una linea nueva).
                    bool hatsHere = false;
                    for (const auto& h : out.hits)
                        hatsHere = hatsHere || (ctx.classOf (h) == hat.cls && h.ppq >= bt - 1.0e-9 && h.ppq < bt + ctx.beat);
                    if (! hatsHere)
                        continue;

                    const double at = bt + (ctx.chance() < 0.5f ? 0.5 : 0.75) * ctx.beat;
                    const bool triplet = ctx.chance() < 0.4f;
                    const int n = triplet ? 3 : 2;
                    for (int k = 0; k < n; ++k)
                    {
                        const double q = at + k * (triplet ? 1.0 / 6.0 : 0.125);
                        if (inZone (q, zone))
                            ctx.add (out, hat.main, q, 0.5f + 0.15f * (float) k);
                    }
                }
            }

            if (ghostLine != 0 && st.flamProb > 0.0f && ctx.voice (ghostLine).valid()
                && fixedClasses.count (ctx.voice (ghostLine).cls) == 0)
            {
                const auto cls = ctx.voice (ghostLine).cls;
                std::vector<std::pair<int, double>> flams;
                for (const auto& h : out.hits)
                    if (ctx.classOf (h) == cls && h.gain >= 0.9f && inZone (h.ppq, zone) && ! ctx.isLocked (h)
                        && ctx.chance() < st.flamProb * amount * 0.5f)
                        flams.push_back ({ h.sliceIndex, h.ppq - 0.03 });
                for (const auto& [slice, q] : flams)
                    if (inZone (q, zone))
                        ctx.add (out, slice, q, 0.4f);
            }
        }

        // 6. Fills al final de cada frase (y del todo), con lo que el genero no deja de tocar.
        if (I >= 0.15f)
            for (int b = 0; b < bars.count; ++b)
            {
                const bool atEnd = b == bars.count - 1;
                const bool phraseEnd = bars.phrase == 4 && b % 4 == 3;
                if (! atEnd && ! phraseEnd)
                    continue;

                if (ctx.chance() >= (atEnd ? 0.35f + 0.6f * I : 0.15f + 0.5f * I))
                    continue;

                const double barEnd = juce::jmin ((bars.first + b + 1) * ctx.quartersPerBar, zone.getEnd());
                const double len = phraseFillLength (ctx, atEnd);
                const juce::Range<double> range (juce::jmax (zone.getStart(), barEnd - len), barEnd);
                if (range.getLength() < stepQ - 1.0e-9)
                    continue;

                if (! applyFill (ctx, out, style, &grooves[(size_t) skeleton[(size_t) b]], range, report).isEmpty())
                    crashAfter (ctx, out, style, barEnd, zone);
            }

        return out;
    }

    //==============================================================================
    // Fill con genero: el fill del genero y, debajo, sus lineas que no paran.

    Pattern genreFill (Context& ctx, const Pattern& base, juce::Range<double> zone, GenerationReport* report)
    {
        const auto style = ctx.settings.style;
        const auto& st = getStyle (style);

        std::vector<Lines> grooves;
        for (const auto& g : getLibrary (style).grooves)
            grooves.push_back (toLines (g));

        // Groove del genero mas parecido a lo que suena.
        const auto now = grooveFromPattern (ctx.session, base, "ahora");
        int best = -1;
        float bestScore = -1.0f;
        for (int i = 0; i < (int) grooves.size(); ++i)
        {
            if (ctx.playable (grooves[(size_t) i]).empty())
                continue;
            const float s = similarity (now, grooves[(size_t) i]) + 0.01f * ctx.chance();
            if (s > bestScore)
            {
                bestScore = s;
                best = i;
            }
        }

        Pattern out = base;
        const Lines* skeleton = best >= 0 ? &grooves[(size_t) best] : nullptr;

        if (skeleton != nullptr)
        {
            std::set<char> keep;
            for (const char* k = st.keep; *k != 0; ++k)
                if (skeleton->find (*k) != nullptr && ctx.voice (*k).valid())
                    keep.insert (*k);

            if (! keep.empty())
            {
                const auto keepClasses = ctx.classesOf (keep);
                ctx.removeIf (out, zone, [&] (const PatternHit& h) { return keepClasses.count (ctx.classOf (h)) != 0; });

                const auto bars = barsOf (ctx, zone);
                for (int b = 0; b < bars.count; ++b)
                {
                    const int absBar = bars.first + b;
                    ctx.placeBar (out, *skeleton, keep, absBar * ctx.quartersPerBar, absBar, zone, 0.0f, st.fixed);
                    if (report != nullptr)
                        report->bars.push_back ({ absBar * ctx.quartersPerBar, best, best, absBar % skeleton->bars() });
                }
            }
        }

        if (applyFill (ctx, out, style, skeleton, zone, report).isEmpty())
            return base;

        crashAfter (ctx, out, style, zone.getEnd(), { zone.getEnd(), zone.getEnd() + ctx.beat });
        return out;
    }

    //==============================================================================
    // Sin genero: varia lo grabado (otros compases grabados, hats, kick,
    // fantasmas, percusion) sin imponer ningun estilo.

    std::vector<int> hitsWhere (const Context& ctx, const Pattern& p, juce::Range<double> zone, std::function<bool (const PatternHit&)> pred)
    {
        std::vector<int> idx;
        for (int i = 0; i < (int) p.hits.size(); ++i)
            if (inZone (p.hits[(size_t) i].ppq, zone) && ! ctx.isLocked (p.hits[(size_t) i]) && pred (p.hits[(size_t) i]))
                idx.push_back (i);
        return idx;
    }

    bool occupied (const Context& ctx, const Pattern& p, double q, std::function<bool (const PatternHit&)> pred, double tolerance = 0.06)
    {
        for (const auto& h : p.hits)
            if (std::abs (h.ppq - q) < tolerance && pred (h))
                return true;
        juce::ignoreUnused (ctx);
        return false;
    }

    void hatVariation (Context& ctx, Pattern& out, juce::Range<double> bar)
    {
        const DrumClass hatCls = ctx.has (DrumClass::ClosedHat) ? DrumClass::ClosedHat : DrumClass::Shaker;
        if (! ctx.has (hatCls))
            return;

        auto isHat = [&] (const PatternHit& h) { return ctx.classOf (h) == hatCls; };
        auto hats = hitsWhere (ctx, out, bar, isHat);
        if (hats.empty())
            return;

        const int option = ctx.pickIndex (4);
        const double beats = std::floor (bar.getLength() / ctx.beat + 1.0e-9);

        if (option == 0 && beats >= 1)
        {
            // Roll de dos fusas antes de un tiempo
            const double bt = bar.getStart() + ctx.pickIndex ((int) beats) * ctx.beat;
            const double at = bt + 0.75 * ctx.beat;
            const int slice = out.hits[(size_t) hats[(size_t) ctx.pickIndex ((int) hats.size())]].sliceIndex;
            for (int k = 0; k < 2; ++k)
                if (inZone (at + k * 0.125, bar) && ! occupied (ctx, out, at + k * 0.125, isHat))
                    ctx.add (out, slice, at + k * 0.125, 0.55f + 0.15f * (float) k);
        }
        else if (option == 1 && ctx.has (DrumClass::OpenHat))
        {
            // Hat abierto en el ultimo contratiempo del compas
            const double at = bar.getEnd() - 0.5 * ctx.beat;
            if (inZone (at, bar))
            {
                ctx.removeIf (out, { at - 0.03, at + 0.03 }, isHat);
                ctx.add (out, ctx.loudest (DrumClass::OpenHat), at, 0.8f);
            }
        }
        else if (option == 2)
        {
            // Quitar o anadir semicorcheas debiles
            std::vector<int> weak;
            for (int i : hats)
            {
                const double inBeat = std::fmod (out.hits[(size_t) i].ppq, ctx.beat);
                if (std::abs (inBeat - 0.25 * ctx.beat) < 0.03 || std::abs (inBeat - 0.75 * ctx.beat) < 0.03)
                    weak.push_back (out.hits[(size_t) i].id);
            }

            if (weak.size() >= 4)
            {
                std::vector<int> gone;
                for (int k = 0; k < 2; ++k)
                    gone.push_back (weak[(size_t) ctx.pickIndex ((int) weak.size())]);
                out = PatternOps::remove (out, gone);
            }
            else if (beats >= 1)
            {
                const double bt = bar.getStart() + ctx.pickIndex ((int) beats) * ctx.beat;
                const int slice = out.hits[(size_t) hats[0]].sliceIndex;
                for (double f : { 0.25, 0.75 })
                    if (inZone (bt + f * ctx.beat, bar) && ! occupied (ctx, out, bt + f * ctx.beat, isHat))
                        ctx.add (out, slice, bt + f * ctx.beat, 0.6f);
            }
        }
        else
        {
            // Otro acento: contratiempos fuertes o tiempos fuertes
            const bool offbeats = ctx.chance() < 0.5f;
            for (int i : hats)
            {
                auto& h = out.hits[(size_t) i];
                const double inBeat = std::fmod (h.ppq, ctx.beat);
                const bool onOff = std::abs (inBeat - 0.5 * ctx.beat) < 0.03;
                h.gain = juce::jlimit (0.0f, 2.0f, h.gain * (onOff == offbeats ? 1.15f : 0.8f));
            }
        }
    }

    void kickVariation (Context& ctx, Pattern& out, juce::Range<double> bar)
    {
        auto isKick = [&] (const PatternHit& h) { return ctx.roleOf (h) == Role::Kick; };
        auto isBack = [&] (const PatternHit& h) { return ctx.roleOf (h) == Role::Back && h.gain > 0.6f; };

        auto kicks = hitsWhere (ctx, out, bar, isKick);
        std::vector<int> movable;
        for (int i : kicks)
            if (std::abs (out.hits[(size_t) i].ppq - bar.getStart()) > 0.03)
                movable.push_back (i);

        const int option = ctx.pickIndex (3);
        if (option == 0 && ! movable.empty())
        {
            auto& h = out.hits[(size_t) movable[(size_t) ctx.pickIndex ((int) movable.size())]];
            const double delta = (ctx.chance() < 0.5f ? -1.0 : 1.0) * (ctx.chance() < 0.7f ? 0.25 : 0.5);
            const double q = h.ppq + delta;
            if (inZone (q, bar) && std::abs (q - bar.getStart()) > 0.03
                && ! occupied (ctx, out, q, isKick, 0.1) && ! occupied (ctx, out, q, isBack, 0.13))
                h.ppq = q;
        }
        else if (option == 1 && ! kicks.empty())
        {
            const double beats = std::floor (bar.getLength() / ctx.beat + 1.0e-9);
            if (beats >= 1)
            {
                const double q = bar.getStart() + ctx.pickIndex ((int) beats) * ctx.beat + 0.75 * ctx.beat;
                if (inZone (q, bar) && ! occupied (ctx, out, q, isKick, 0.1) && ! occupied (ctx, out, q, isBack, 0.13))
                    ctx.add (out, out.hits[(size_t) kicks[0]].sliceIndex, q, 0.75f);
            }
        }
        else if (movable.size() >= 2)
        {
            out = PatternOps::remove (out, { out.hits[(size_t) movable[(size_t) ctx.pickIndex ((int) movable.size())]].id });
        }
    }

    void ghostNotes (Context& ctx, Pattern& out, juce::Range<double> bar)
    {
        // Sonido del backbeat: el tipo mas usado entre caja/palmas.
        std::map<DrumClass, int> count;
        for (const auto& h : out.hits)
            if (ctx.roleOf (h) == Role::Back && ! ctx.isLocked (h))
                ++count[ctx.classOf (h)];
        if (count.empty())
            return;

        const auto cls = std::max_element (count.begin(), count.end(), [] (auto& a, auto& b) { return a.second < b.second; })->first;
        const int slice = ctx.softest (cls);
        if (slice < 0)
            return;

        const int n = 1 + (ctx.intensity > 0.7f ? 1 : 0);
        for (int k = 0; k < n; ++k)
        {
            const int steps = (int) std::floor (bar.getLength() / stepQ + 1.0e-9);
            if (steps <= 0)
                return;
            const int s = ctx.pickIndex (steps);
            if (s % 2 == 0)
                continue;   // solo en "e" y "a"
            const double q = bar.getStart() + s * stepQ;
            if (! occupied (ctx, out, q, [&] (const PatternHit& h) { return ctx.roleOf (h) == Role::Back; }, 0.26))
                ctx.add (out, slice, q, 0.3f);
        }
    }

    void rotatePerc (Context& ctx, Pattern& out, juce::Range<double> bar)
    {
        const double shift = (ctx.chance() < 0.5f ? -0.5 : 0.5) * ctx.beat;
        for (int i : hitsWhere (ctx, out, bar, [&] (const PatternHit& h) { return ctx.roleOf (h) == Role::Perc; }))
        {
            auto& h = out.hits[(size_t) i];
            double q = h.ppq - bar.getStart() + shift;
            q = std::fmod (q + bar.getLength(), bar.getLength());
            h.ppq = bar.getStart() + q;
        }
    }

    Pattern neutralVariation (Context& ctx, const Pattern& base, juce::Range<double> zone, GenerationReport* report)
    {
        const float I = ctx.intensity;
        const double qpb = ctx.quartersPerBar;
        const auto orig = PatternOps::makeOriginal (ctx.session.recording, ctx.slices);
        const int recBars = juce::jmax (1, (int) std::round (ctx.length / qpb));
        const auto bars = barsOf (ctx, zone);

        Pattern out = base;

        for (int b = 0; b < bars.count; ++b)
        {
            const int absBar = bars.first + b;
            const double barStart = absBar * qpb;
            const auto bar = zone.getIntersectionWith ({ barStart, barStart + qpb });
            if (bar.isEmpty())
                continue;

            // a. Partes de otro compas grabado (hats y percusion; con mas intensidad, el kick)
            if (recBars >= 2 && I >= 0.3f && ctx.chance() < 0.35f * I)
            {
                int other = ctx.pickIndex (recBars - 1);
                if (other >= absBar % recBars)
                    ++other;

                std::set<Role> roles { Role::HatClosed, Role::HatOpen, Role::Perc };
                if (I >= 0.5f && ctx.chance() < 0.5f)
                    roles.insert (Role::Kick);

                ctx.removeIf (out, bar, [&] (const PatternHit& h) { return roles.count (ctx.roleOf (h)) != 0; });
                for (const auto& h : orig.hits)
                {
                    if (roles.count (ctx.roleOf (h)) == 0 || ctx.isLocked (h))
                        continue;
                    const double rel = h.ppq - other * qpb;
                    if (rel >= -1.0e-9 && rel < qpb - 1.0e-9 && inZone (barStart + rel, bar))
                        ctx.add (out, h.sliceIndex, barStart + rel, h.gain);
                }
            }

            if (ctx.chance() < 0.25f + 0.5f * I)
                hatVariation (ctx, out, bar);

            if (I >= 0.2f && ctx.chance() < 0.2f + 0.6f * I)
                kickVariation (ctx, out, bar);

            if (I >= 0.35f && ctx.chance() < 0.3f + 0.5f * I)
                ghostNotes (ctx, out, bar);

            if (I >= 0.5f && ctx.chance() < 0.5f * I)
                rotatePerc (ctx, out, bar);

            if (report != nullptr)
                report->bars.push_back ({ barStart, -1, -1, 0 });
        }

        // Fills de frase con los sonidos grabados
        if (I >= 0.2f)
            for (int b = 0; b < bars.count; ++b)
            {
                const bool atEnd = b == bars.count - 1;
                const bool phraseEnd = bars.phrase == 4 && b % 4 == 3;
                if ((! atEnd && ! phraseEnd) || ctx.chance() >= (atEnd ? 0.3f + 0.6f * I : 0.1f + 0.5f * I))
                    continue;

                const double barEnd = juce::jmin ((bars.first + b + 1) * qpb, zone.getEnd());
                const double len = phraseFillLength (ctx, atEnd);
                const juce::Range<double> range (juce::jmax (zone.getStart(), barEnd - len), barEnd);
                if (range.getLength() >= stepQ - 1.0e-9
                    && ! applyFill (ctx, out, StyleId::None, nullptr, range, report).isEmpty())
                    crashAfter (ctx, out, StyleId::None, barEnd, zone);
            }

        return out;
    }

    Pattern neutralFill (Context& ctx, const Pattern& base, juce::Range<double> zone, GenerationReport* report)
    {
        Pattern out = base;
        if (applyFill (ctx, out, StyleId::None, nullptr, zone, report).isEmpty())
            return base;

        // Intensidad alta: kick que empuja en cada tiempo y crash al volver al principio.
        if (ctx.intensity > 0.6f && ctx.has (DrumClass::Kick))
        {
            bool fillHasKick = false;
            for (const auto& h : out.hits)
                fillHasKick = fillHasKick || (inZone (h.ppq, zone) && ctx.roleOf (h) == Role::Kick);
            if (! fillHasKick)
                for (double q = std::ceil (zone.getStart() / ctx.beat - 1.0e-9) * ctx.beat; q < zone.getEnd() - 1.0e-9; q += ctx.beat)
                    ctx.add (out, ctx.loudest (DrumClass::Kick), q, 0.85f);
        }

        if (ctx.intensity > 0.65f && std::abs (zone.getEnd() - ctx.length) < 1.0e-6 && ctx.has (DrumClass::Crash))
            ctx.add (out, ctx.loudest (DrumClass::Crash), 0.0, 1.0f);

        return out;
    }

    //==============================================================================
    // Sin genero: fusion con coherencia. No sigue las reglas de ningun genero, pero
    // tampoco tira golpes al azar (eso es Caos): mantiene los apoyos de lo grabado
    // (el kick del 1 y el backbeat, donde esten) y mezcla lineas de grooves de
    // CUALQUIER genero que compartan esos apoyos: el pulso de hats de uno, las sincopas
    // de kick de otro, la percusion de un tercero. Con mas intensidad (riesgo), mas
    // lineas cambiadas y transformaciones: desplazar una linea, agrupar el pulso en
    // 3+3+2, medio o doble tiempo, otro instrumento para el pulso y huecos al final de
    // la frase. La frase tiene forma (A A A B; con mucho riesgo, A B A C).

    struct Donor { const Lines* lines; StyleId style; };

    Pattern freeVariation (Context& ctx, const Pattern& base, juce::Range<double> zone, GenerationReport* report)
    {
        const float risk = ctx.intensity;
        const double qpb = ctx.quartersPerBar;
        const auto bars = barsOf (ctx, zone);

        // 1. Apoyos de lo grabado.
        const auto now = grooveFromPattern (ctx.session, base, "ahora");
        const auto back = backSteps (now);
        bool kickOnOne = false;
        if (const auto* k = now.find ('K'))
            kickOnOne = ! k->empty() && (*k)[0] != '.';

        // 2. Grooves de todos los generos que comparten esos apoyos.
        static std::vector<std::pair<StyleId, Lines>> all;
        if (all.empty())
            for (int s = 1; s < (int) StyleId::Count; ++s)
                for (const auto& g : getLibrary ((StyleId) s).grooves)
                    all.push_back ({ (StyleId) s, toLines (g) });

        std::vector<Donor> donors;
        for (const auto& [style, g] : all)
        {
            if (g.length() > 16 * 4)
                continue;
            const auto gb = backSteps (g);
            const bool sameBack = back.empty() ? true : gb == back;
            const auto* gk = g.find ('K');
            const bool sameKick = ! kickOnOne || (gk != nullptr && ! gk->empty() && (*gk)[0] != '.');
            if (sameBack && sameKick)
                donors.push_back ({ &g, style });
        }
        if (donors.empty())
            return neutralVariation (ctx, base, zone, report);

        // 3. Que lineas se cambian: pulso, kick, percusion (de donantes distintos).
        struct Swap { char kind; Donor donor; char line; };
        auto pickDonorFor = [&] (std::initializer_list<char> lines, StyleId avoid) -> std::optional<std::pair<Donor, char>>
        {
            for (int attempt = 0; attempt < 24; ++attempt)
            {
                const auto& d = donors[(size_t) ctx.pickIndex ((int) donors.size())];
                if (d.style == avoid && donors.size() > 1)
                    continue;
                for (char l : lines)
                    if (d.lines->find (l) != nullptr && ctx.voice (l).valid())
                        return std::make_pair (d, l);
            }
            return std::nullopt;
        };

        std::vector<Swap> swaps;
        StyleId used = StyleId::None;
        const int count = risk < 0.35f ? 1 : risk < 0.7f ? 2 : 3;
        const char kinds[] = { 'H', 'K', 'P' };
        int start = ctx.pickIndex (2);   // a veces el kick primero
        for (int i = 0; i < 3 && (int) swaps.size() < count; ++i)
        {
            const char kind = kinds[(start + i) % 3];
            const auto found = kind == 'H' ? pickDonorFor ({ 'H', 'Z', 'R', 'O' }, used)
                             : kind == 'K' ? pickDonorFor ({ 'K' }, used)
                                           : pickDonorFor ({ 'P', 'B', 'W', 'T', 'A', 'V', 'I' }, used);
            if (found)
            {
                swaps.push_back ({ kind, found->first, found->second });
                used = found->first.style;
            }
        }
        if (swaps.empty())
            return neutralVariation (ctx, base, zone, report);

        auto roleMatches = [&] (char kind, const PatternHit& h)
        {
            const auto r = ctx.roleOf (h);
            switch (kind)
            {
                case 'H': return r == Role::HatClosed || r == Role::HatOpen || (r == Role::Cymbal && ctx.classOf (h) == DrumClass::Ride);
                case 'K': return r == Role::Kick;
                default:  return r == Role::Perc || r == Role::Tom;
            }
        };

        // 4. Forma de la frase: compases "A" con la fusion; el ultimo de cada frase (y con
        //    mucho riesgo, tambien el segundo) lleva una transformacion mas.
        Pattern out = base;
        const int phrase = juce::jmax (1, bars.phrase);
        enum class Tx { None, Shift, Grouping, Half, Double, Swap, Space };
        auto pickTx = [&]
        {
            std::vector<Tx> options { Tx::Space, Tx::Half };
            if (risk >= 0.45f) { options.push_back (Tx::Shift); options.push_back (Tx::Double); options.push_back (Tx::Swap); }
            if (risk >= 0.6f)  { options.push_back (Tx::Grouping); }
            return options[(size_t) ctx.pickIndex ((int) options.size())];
        };
        const Tx txB = pickTx(), txC = pickTx();
        const Tx txAll = risk >= 0.8f && ctx.chance() < 0.5f ? pickTx() : Tx::None;   // mucho riesgo: toda la frase

        // Cuantos compases llevan la fusion: con poco riesgo, primero el final de la frase
        // (A A A B); con 0 %, ninguno (lo grabado tal cual); desde el 35 %, todos. Antes la
        // fusion entraba en todos los compases ya con 0 % (cambiaba el 31 % del patron).
        std::vector<bool> fused ((size_t) juce::jmax (0, bars.count), false);
        {
            std::vector<int> inPhrase { phrase - 1 };   // posiciones en la frase, de la que mas pide variacion a la que menos
            for (int p = 1; p < phrase - 1; p += 2) inPhrase.push_back (p);
            for (int p = 2; p < phrase - 1; p += 2) inPhrase.push_back (p);
            if (phrase > 1) inPhrase.push_back (0);
            std::vector<int> order;
            for (int p : inPhrase)
                for (int b = 0; b < bars.count; ++b)
                    if (b % phrase == p) order.push_back (b);
            const double want = juce::jlimit (0.0, 1.0, risk / 0.35) * (double) order.size();
            const int n = (int) want + (ctx.chance() < want - std::floor (want) ? 1 : 0);
            for (int k = 0; k < juce::jmin (n, (int) order.size()); ++k)
                fused[(size_t) order[(size_t) k]] = true;
        }

        for (int b = 0; b < bars.count; ++b)
        {
            const int absBar = bars.first + b;
            const double barStart = absBar * qpb;
            const auto bar = zone.getIntersectionWith ({ barStart, barStart + qpb });
            if (bar.isEmpty())
                continue;

            for (const auto& sw : swaps)
            {
                if (! fused[(size_t) b])
                    break;
                ctx.removeIf (out, bar, [&] (const PatternHit& h)
                {
                    if (! roleMatches (sw.kind, h)) return false;
                    if (sw.kind == 'K' && kickOnOne && std::abs (h.ppq - barStart) < 0.03) return false;   // el kick del 1 se queda
                    return true;
                });
                ctx.placeBar (out, *sw.donor.lines, { sw.line }, barStart, absBar, bar, risk * 0.6f);
                if (sw.kind == 'K' && kickOnOne && ctx.has (DrumClass::Kick))
                    ctx.add (out, ctx.voice ('K').main, barStart, 1.0f);
            }

            // Transformacion del compas (desde el 15 % de riesgo)
            const int p = b % phrase;
            Tx tx = txAll;
            if (phrase > 1 && p == phrase - 1) tx = txB;
            else if (phrase == 4 && p == 1 && risk >= 0.7f) tx = txC;
            if (tx == Tx::None || risk < 0.15f)
                continue;

            const char kind = swaps.front().kind == 'K' && swaps.size() > 1 ? swaps[1].kind : swaps.front().kind;
            auto lineHits = [&]
            {
                std::vector<int> idx;
                for (int i = 0; i < (int) out.hits.size(); ++i)
                    if (inZone (out.hits[(size_t) i].ppq, bar) && ! ctx.isLocked (out.hits[(size_t) i]) && roleMatches (kind, out.hits[(size_t) i])
                        && ! (kind == 'K' && std::abs (out.hits[(size_t) i].ppq - barStart) < 0.03))
                        idx.push_back (i);
                return idx;
            };

            switch (tx)
            {
                case Tx::Shift:      // la linea una semicorchea mas tarde (otra conversacion con el backbeat)
                    for (int i : lineHits())
                    {
                        auto& h = out.hits[(size_t) i];
                        h.ppq = barStart + std::fmod (h.ppq - barStart + stepQ, qpb);
                    }
                    break;
                case Tx::Half:       // medio tiempo: se queda un golpe de cada dos
                {
                    auto idx = lineHits();
                    std::sort (idx.begin(), idx.end(), [&] (int a, int c) { return out.hits[(size_t) a].ppq < out.hits[(size_t) c].ppq; });
                    std::vector<int> gone;
                    for (size_t k = 1; k < idx.size(); k += 2)
                        gone.push_back (out.hits[(size_t) idx[k]].id);
                    out = PatternOps::remove (out, gone);
                    break;
                }
                case Tx::Double:     // doble tiempo: cada golpe de la linea se repite una semicorchea despues
                {
                    std::vector<std::pair<int, double>> extra;
                    for (int i : lineHits()) extra.push_back ({ out.hits[(size_t) i].sliceIndex, out.hits[(size_t) i].ppq + stepQ });
                    for (const auto& [slice, q] : extra)
                        if (inZone (q, bar) && ! occupied (ctx, out, q, [&] (const PatternHit& h) { return roleMatches (kind, h); }, 0.1))
                            ctx.add (out, slice, q, 0.6f);
                    break;
                }
                case Tx::Grouping:   // pulso agrupado 3+3+2 (acentos que cruzan el compas)
                {
                    const auto idx = lineHits();
                    if (idx.empty()) break;
                    const int slice = out.hits[(size_t) idx.front()].sliceIndex;
                    std::vector<int> gone;
                    for (int i : idx) gone.push_back (out.hits[(size_t) i].id);
                    out = PatternOps::remove (out, gone);
                    for (int s : { 0, 3, 6, 8, 11, 14 })
                        if (s * stepQ < qpb - 1.0e-9 && inZone (barStart + s * stepQ, bar))
                            ctx.add (out, slice, barStart + s * stepQ, (s == 0 || s == 8) ? 0.95f : 0.75f);
                    break;
                }
                case Tx::Swap:       // el pulso en otro instrumento (ride, shaker, cencerro)
                {
                    DrumClass to = DrumClass::Count;
                    for (auto c : { DrumClass::Ride, DrumClass::Shaker, DrumClass::Cowbell, DrumClass::Tambourine })
                        if (ctx.has (c) && to == DrumClass::Count) to = c;
                    if (to == DrumClass::Count) break;
                    const int slice = ctx.loudest (to);
                    for (int i : lineHits()) out.hits[(size_t) i].sliceIndex = slice;
                    break;
                }
                case Tx::Space:      // hueco: la segunda mitad del compas sin esa linea
                {
                    std::vector<int> gone;
                    for (int i : lineHits())
                        if (out.hits[(size_t) i].ppq - barStart >= qpb * 0.5 - 1.0e-6) gone.push_back (out.hits[(size_t) i].id);
                    out = PatternOps::remove (out, gone);
                    break;
                }
                case Tx::None: break;
            }

            if (report != nullptr)
                report->bars.push_back ({ barStart, -1, -1, 0 });
        }

        // 5. Coherencia: dos golpes del mismo papel a menos de una fusa, se queda el primero
        //    (salvo el hat, que puede hacer redobles), y la densidad dentro de lo razonable.
        {
            std::sort (out.hits.begin(), out.hits.end(), [] (const PatternHit& a, const PatternHit& b) { return a.ppq < b.ppq; });
            std::vector<int> gone;
            std::map<int, double> last;
            for (const auto& h : out.hits)
            {
                if (! inZone (h.ppq, zone)) continue;
                const int role = (int) ctx.roleOf (h);
                const auto it = last.find (role);
                if (it != last.end() && h.ppq - it->second < 0.124 && role != (int) Role::HatClosed && ! ctx.isLocked (h))
                    gone.push_back (h.id);
                else
                    last[role] = h.ppq;
            }
            out = PatternOps::remove (out, gone);

            // Como mucho 1,5 veces los golpes de antes: fuera los hats y percusiones mas suaves
            // (nunca el kick ni el backbeat).
            int before = 0;
            for (const auto& h : base.hits) before += inZone (h.ppq, zone) ? 1 : 0;
            std::vector<std::pair<float, int>> weak;
            int inside = 0;
            for (const auto& h : out.hits)
                if (inZone (h.ppq, zone))
                {
                    ++inside;
                    const auto r = ctx.roleOf (h);
                    if (! ctx.isLocked (h) && r != Role::Kick && r != Role::Back)
                        weak.push_back ({ h.gain * (float) ctx.slices[(size_t) h.sliceIndex].velocity, h.id });
                }
            const int limit = (int) std::ceil (1.5 * before);
            if (inside > limit)
            {
                std::sort (weak.begin(), weak.end());
                std::vector<int> drop;
                for (size_t k = 0; k < weak.size() && inside - (int) drop.size() > limit; ++k)
                    drop.push_back (weak[k].second);
                out = PatternOps::remove (out, drop);
            }
        }

        // 6. Fills de frase: reales, de cualquier estilo que encaje con el tempo y la densidad.
        if (risk >= 0.2f)
            for (int b = 0; b < bars.count; ++b)
            {
                const bool atEnd = b == bars.count - 1;
                const bool phraseEnd = bars.phrase == 4 && b % 4 == 3;
                if ((! atEnd && ! phraseEnd) || ctx.chance() >= (atEnd ? 0.3f + 0.6f * risk : 0.1f + 0.5f * risk))
                    continue;
                const double barEnd = juce::jmin ((bars.first + b + 1) * qpb, zone.getEnd());
                const double len = phraseFillLength (ctx, atEnd);
                const juce::Range<double> range (juce::jmax (zone.getStart(), barEnd - len), barEnd);
                if (range.getLength() >= stepQ - 1.0e-9 && ! applyFill (ctx, out, StyleId::None, nullptr, range, report).isEmpty())
                    crashAfter (ctx, out, StyleId::None, barEnd, zone);
            }

        return out;
    }

    //==============================================================================
    Pattern chaos (Context& ctx, const Pattern& base, juce::Range<double> zone)
    {
        const float I = ctx.intensity;
        Pattern out = base;

        int existing = 0;
        for (const auto& h : base.hits)
            if (inZone (h.ppq, zone) && ! ctx.isLocked (h))
                ++existing;

        std::vector<int> pool;
        for (const auto& r : ctx.roleSlices)
            pool.insert (pool.end(), r.begin(), r.end());

        if (pool.empty())
            return base;

        const int target = existing > 0 ? juce::jmax (1, (int) std::round (existing * (0.6f + 0.9f * I)))
                                         : juce::jmax (1, (int) std::round (zone.getLength() / stepQ * 0.3));

        // Posiciones con peso metrico: los tiempos fuertes salen mas a menudo.
        std::vector<std::pair<double, float>> grid;
        for (double q = std::ceil (zone.getStart() / stepQ - 1.0e-9) * stepQ; q < zone.getEnd() - 1.0e-9; q += stepQ)
        {
            const double inBeat = std::fmod (q, ctx.beat);
            const float w = inBeat < 1.0e-6 ? 3.0f : std::abs (inBeat - ctx.beat * 0.5) < 1.0e-6 ? 2.0f : 1.0f;
            grid.push_back ({ q, w });
        }

        if (I >= 0.5f)
            for (double q = std::ceil (zone.getStart() / (1.0 / 6.0) - 1.0e-9) * (1.0 / 6.0); q < zone.getEnd() - 1.0e-9; q += 1.0 / 6.0)
                if (std::abs (q / stepQ - std::round (q / stepQ)) > 1.0e-6)
                    grid.push_back ({ q, 0.6f });

        if (grid.empty())
            return base;

        float totalWeight = 0.0f;
        for (const auto& g : grid) totalWeight += g.second;

        ctx.removeAll (out, zone);

        for (int k = 0; k < target; ++k)
        {
            float r = ctx.chance() * totalWeight;
            double q = grid.back().first;
            for (const auto& [pos, w] : grid)
                if ((r -= w) <= 0.0f) { q = pos; break; }

            const int slice = pool[(size_t) ctx.pickIndex ((int) pool.size())];
            const float gain = I > 0.5f ? 0.5f + 0.7f * ctx.chance() : 1.0f;
            ctx.add (out, slice, q, gain);
        }

        // Para que siga siendo musical: kick al principio de cada compas de la zona.
        if (I < 0.8f && ctx.has (Role::Kick))
            for (double b = std::ceil (zone.getStart() / ctx.quartersPerBar - 1.0e-9) * ctx.quartersPerBar;
                 b < zone.getEnd() - 1.0e-9; b += ctx.quartersPerBar)
                ctx.add (out, ctx.loudest (DrumClass::Kick), b, 1.0f);

        return out;
    }

    //==============================================================================
    // Cambio garantizado: una variacion que deja el ritmo casi igual (el genero manda
    // y su groove es el mismo que ya sonaba) recibe adornos que el genero admite, hasta
    // que el ritmo cambie de verdad. Las lineas fijas del genero no se tocan; en las de
    // nucleo solo se anaden golpes; en las libres, tambien se quitan o se mueven.

    using RhythmSet = std::set<std::pair<int, int>>;

    RhythmSet rhythmOf (const Session& s, const Pattern& p, juce::Range<double> zone)
    {
        RhythmSet r;
        for (const auto& h : p.hits)
            if (juce::isPositiveAndBelow (h.sliceIndex, (int) s.slices.size()) && h.gain > 0.0f && inZone (h.ppq, zone))
                r.insert ({ (int) getRole (s.slices[(size_t) h.sliceIndex].cls), (int) std::lround (h.ppq * 12.0) });   // semicorchea y tresillo
        return r;
    }

    double distanceOf (const RhythmSet& a, const RhythmSet& b)
    {
        if (a.empty() && b.empty())
            return 0.0;
        int inter = 0;
        for (const auto& x : a)
            inter += (int) b.count (x);
        return 1.0 - (double) inter / (double) ((int) a.size() + (int) b.size() - inter);
    }

    void ensureChange (Context& ctx, const Pattern& base, Pattern& out, juce::Range<double> zone, double target)
    {
        const auto& st = getStyle (ctx.settings.style);
        const bool genre = isGenre (ctx.settings.style);
        const juce::String fixedChars (st.fixed), coreChars (st.core);

        // Que puede hacer cada tipo de sonido: 0 nada (linea fija), 1 solo anadir (nucleo), 2 todo.
        std::map<DrumClass, int> freedom;
        for (const char* c = st.fixed; *c != 0; ++c)
            for (auto cls : ctx.voice (*c).classes) freedom[cls] = 0;
        for (const char* c = st.core; *c != 0; ++c)
            for (auto cls : ctx.voice (*c).classes) if (freedom.count (cls) == 0) freedom[cls] = 1;
        auto level = [&] (DrumClass c) { const auto it = freedom.find (c); return ctx.settings.isLocked (c) ? 0 : it != freedom.end() ? it->second : 2; };

        const auto baseRhythm = rhythmOf (ctx.session, base, zone);
        auto enough = [&] { return distanceOf (rhythmOf (ctx.session, out, zone), baseRhythm) >= target; };
        if (enough())
            return;

        const double qpb = ctx.quartersPerBar;
        const int firstBar = (int) std::ceil (zone.getStart() / qpb - 1.0e-9);
        const int lastBar = (int) std::floor (zone.getEnd() / qpb + 1.0e-9) - 1;
        if (lastBar < firstBar)
            return;

        const auto& hat = ctx.voice ('H');
        const DrumClass hatCls = hat.valid() ? hat.cls : DrumClass::Count;
        // Sin genero con poca intensidad: el kick y el backbeat son los apoyos de lo grabado,
        // asi que los adornos solo tocan hats y percusion.
        const bool keepAnchors = ! genre && ctx.intensity < 0.3f;
        const char backLine = coreChars.containsChar ('C') && ! coreChars.containsChar ('S') ? 'C' : 'S';
        const auto& back = ctx.voice (backLine);

        // Sobre todo al final de las frases (compas 2 y 4), como un musico.
        auto pickBar = [&]
        {
            std::vector<int> bars;
            for (int b = firstBar; b <= lastBar; ++b)
            {
                bars.push_back (b);
                if ((b - firstBar) % 2 == 1) bars.push_back (b);
                if ((b - firstBar) % 4 == 3) bars.push_back (b);
            }
            return bars[(size_t) ctx.pickIndex ((int) bars.size())];
        };

        auto hatsIn = [&] (double from, double to)
        {
            std::vector<int> idx;
            for (int i = 0; i < (int) out.hits.size(); ++i)
                if (ctx.classOf (out.hits[(size_t) i]) == hatCls && out.hits[(size_t) i].ppq >= from - 1.0e-9 && out.hits[(size_t) i].ppq < to - 1.0e-9)
                    idx.push_back (i);
            return idx;
        };

        for (int attempt = 0; attempt < 12 && ! enough(); ++attempt)
        {
            const int bar = pickBar();
            const double b0 = bar * qpb;
            const int op = ctx.pickIndex (6);

            if (op == 0 && hatCls != DrumClass::Count && level (hatCls) >= 1 && ! hatsIn (b0, b0 + qpb).empty())
            {
                // Redoble de hat (dos fusas o un tresillo) antes de un tiempo.
                const int beatsInBar = juce::jmax (1, (int) std::round (qpb / ctx.beat));
                const double at = b0 + ctx.pickIndex (beatsInBar) * ctx.beat + 0.75 * ctx.beat;
                const bool triplet = ctx.chance() < 0.4f;
                for (int k = 0; k < (triplet ? 3 : 2); ++k)
                {
                    const double q = at + k * (triplet ? 1.0 / 6.0 : 0.125);
                    if (inZone (q, zone))
                        ctx.add (out, hat.main, q, 0.5f + 0.15f * (float) k);
                }
            }
            else if (op == 1 && ctx.has (DrumClass::OpenHat) && level (DrumClass::OpenHat) >= 1)
            {
                // Hat abierto en el ultimo contratiempo del compas (el cerrado de ahi se quita
                // si su linea lo permite).
                const double at = b0 + qpb - 0.5 * ctx.beat;
                if (inZone (at, zone))
                {
                    if (hatCls != DrumClass::Count && level (hatCls) == 2)
                        ctx.removeIf (out, { at - 0.03, at + 0.03 }, [&] (const PatternHit& h) { return ctx.classOf (h) == hatCls; });
                    ctx.add (out, ctx.loudest (DrumClass::OpenHat), at, 0.8f);
                }
            }
            else if (op == 2 && ! keepAnchors && back.valid() && level (back.cls) >= 1 && (! genre || st.ghostProb > 0.0f))
            {
                // Nota fantasma de caja en una semicorchea debil libre.
                const double q = b0 + (ctx.pickIndex ((int) std::round (qpb / stepQ) / 2) * 2 + 1) * stepQ;
                if (inZone (q, zone) && ! occupied (ctx, out, q, [&] (const PatternHit& h) { return ctx.roleOf (h) == Role::Back; }, 0.13))
                    ctx.add (out, ctx.softest (back.cls), q, 0.3f);
            }
            else if (op == 3 && ! keepAnchors && ctx.has (DrumClass::Kick) && level (DrumClass::Kick) >= 1)
            {
                // Anacrusa de kick en la ultima semicorchea del compas.
                const double q = b0 + qpb - stepQ;
                if (inZone (q, zone) && ! occupied (ctx, out, q, [&] (const PatternHit& h) { return ctx.roleOf (h) == Role::Kick || ctx.roleOf (h) == Role::Back; }, 0.1))
                    ctx.add (out, ctx.voice ('K').main, q, 0.7f);
            }
            else if (op == 4 && hatCls != DrumClass::Count && level (hatCls) == 2)
            {
                // Quitar dos semicorcheas debiles de hat (deja respirar el groove).
                std::vector<int> weak;
                for (int i : hatsIn (b0, b0 + qpb))
                {
                    const double inBeat = std::fmod (out.hits[(size_t) i].ppq - b0, ctx.beat);
                    if (std::abs (inBeat - 0.25 * ctx.beat) < 0.03 || std::abs (inBeat - 0.75 * ctx.beat) < 0.03)
                        weak.push_back (out.hits[(size_t) i].id);
                }
                if (weak.size() >= 3)
                    out = PatternOps::remove (out, { weak[(size_t) ctx.pickIndex ((int) weak.size())] });
            }
            else if (op == 5)
            {
                // Percusion libre desplazada media parte (otra conversacion con el groove).
                std::vector<int> perc;
                for (int i : hitsWhere (ctx, out, { b0, b0 + qpb }, [&] (const PatternHit& h) { return ctx.roleOf (h) == Role::Perc && level (ctx.classOf (h)) == 2; }))
                    perc.push_back (i);
                const double shift = (ctx.chance() < 0.5f ? -0.5 : 0.5) * ctx.beat;
                for (int i : perc)
                {
                    auto& h = out.hits[(size_t) i];
                    double q = std::fmod (h.ppq - b0 + shift + qpb, qpb);
                    h.ppq = b0 + q;
                }
            }
        }
    }
}

//==============================================================================
juce::Range<double> PatternGenerator::getTargetZone (const Session& session, const GeneratorSettings& settings,
                                                     double zoneStart, double zoneEnd)
{
    const double length = session.recording.lengthInQuarters();
    juce::Range<double> zone = zoneEnd > zoneStart ? juce::Range<double> (juce::jmax (0.0, zoneStart), juce::jmin (length, zoneEnd))
                                                   : juce::Range<double> (0.0, length);

    if (settings.mode == GenMode::Fill)
    {
        const double beat = 4.0 / juce::jmax (1, session.recording.denominator);
        const double fillLength = settings.fillLength == FillLength::OneBeat  ? beat
                                : settings.fillLength == FillLength::TwoBeats ? 2.0 * beat
                                                                              : session.recording.quartersPerBar();
        zone.setStart (juce::jmax (zone.getStart(), zone.getEnd() - fillLength));
    }

    return zone;
}

Pattern PatternGenerator::generate (const Session& session, const Pattern& base, const GeneratorSettings& settings,
                                    double zoneStart, double zoneEnd, juce::uint32 seed, GenerationReport* report)
{
    if (! session.recording.isValid() || session.slices.empty())
        return base;

    Context ctx (session, settings, seed, &base);
    const auto zone = getTargetZone (session, settings, zoneStart, zoneEnd);

    if (zone.getLength() <= 0.0)
        return base;

    const bool genre = isGenre (settings.style);

    switch (settings.mode)
    {
        case GenMode::Variation:
        {
            auto out = genre ? genreVariation (ctx, base, zone, report) : freeVariation (ctx, base, zone, report);
            ensureChange (ctx, base, out, zone, minimumChange (settings));
            return out;
        }
        case GenMode::Fill:      return genre ? genreFill (ctx, base, zone, report) : neutralFill (ctx, base, zone, report);
        case GenMode::Chaos:     return chaos (ctx, base, zone);
        case GenMode::Count:     break;
    }

    return base;
}

void PatternGenerator::setRealFillShare (float share)
{
    motifShare = juce::jlimit (0.0f, 1.0f, share);
}

double PatternGenerator::rhythmDistance (const Session& session, const Pattern& a, const Pattern& b, juce::Range<double> zone)
{
    return distanceOf (rhythmOf (session, a, zone), rhythmOf (session, b, zone));
}

double PatternGenerator::minimumChange (const GeneratorSettings& settings)
{
    const float I = juce::jlimit (0.0f, 1.0f, settings.intensity);
    switch (settings.mode)
    {
        case GenMode::Variation: return 0.03 + 0.2 * I;
        case GenMode::Fill:      return 0.1;
        case GenMode::Chaos:     return 0.15;
        case GenMode::Count:     break;
    }
    return 0.0;
}

Pattern PatternGenerator::generateDistinct (const Session& session, const Pattern& base, const GeneratorSettings& settings,
                                            double zoneStart, double zoneEnd, juce::uint32 seed,
                                            const std::vector<Pattern>& avoid, GenerationReport* report)
{
    const auto zone = getTargetZone (session, settings, zoneStart, zoneEnd);
    const double target = minimumChange (settings);
    juce::Random seeds ((juce::int64) seed);

    Pattern best = base;
    GenerationReport bestReport;
    double bestScore = -1.0;

    // Hasta 10 tiradas: gana la primera que cambia lo bastante y no se parece a las
    // recientes; si ninguna, la que mas se aleja de la que mas se le parece.
    for (int attempt = 0; attempt < 10; ++attempt)
    {
        GenerationReport r;
        auto p = generate (session, base, settings, zoneStart, zoneEnd, attempt == 0 ? seed : (juce::uint32) seeds.nextInt(), &r);
        const auto rp = rhythmOf (session, p, zone);
        const double fromBase = distanceOf (rp, rhythmOf (session, base, zone));
        double fromRecent = 1.0;
        for (const auto& a : avoid)
            fromRecent = juce::jmin (fromRecent, distanceOf (rp, rhythmOf (session, a, zone)));

        const double score = juce::jmin (fromBase / juce::jmax (1.0e-6, target), fromRecent / juce::jmax (1.0e-6, 0.75 * target));
        if (score > bestScore)
        {
            bestScore = score;
            best = std::move (p);
            bestReport = std::move (r);
        }
        if (score >= 1.0)
            break;
    }

    if (report != nullptr)
        *report = std::move (bestReport);
    return best;
}

DrumClass PatternGenerator::classForLine (const Session& session, const GeneratorSettings& settings, char line)
{
    Context ctx (session, settings, 0);
    const auto& v = ctx.voice (line);
    return v.valid() ? v.cls : DrumClass::Count;
}

} // namespace bs
