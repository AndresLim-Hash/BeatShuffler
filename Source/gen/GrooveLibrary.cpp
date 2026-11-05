#include "gen/GrooveLibrary.h"
#include <array>
#include <bitset>
#include <map>
#include <string>

namespace bs
{

int lineLength (const char* steps)
{
    int n = 0;
    while (steps[n] != 0)
        ++n;
    return n;
}

int grooveBars (const GrooveTemplate& g)
{
    int len = 16;
    for (const auto& l : g.lines)
        len = juce::jmax (len, lineLength (l.steps));
    return juce::jmax (1, len / 16);
}

double feelOffset (const GrooveFeel& feel, char line, int step, double offset)
{
    double shift = 0.0;
    const int inBeat = ((step % 4) + 4) % 4;
    if (inBeat == 2 && feel.swing8 > 0.0f)
    {
        // La corchea a contratiempo: recta (0,5) o de swing ('s', un sexto mas tarde).
        const double rel = offset - step * 0.25;
        shift = feel.swing8 - (rel > 0.15 ? 0.5 + 1.0 / 6.0 : 0.5);
    }
    else if (inBeat % 2 == 1)
    {
        shift = feel.swing16;
    }

    for (const char* p = feel.lag; *p != 0; ++p)
        if (*p == line && (p[1] == '+' || p[1] == '-'))
        {
            shift += std::atoi (p + 1) / 1000.0;
            break;
        }

    return juce::jmax (0.0, offset + shift);
}

GrooveFeel feelAtTempo (const GrooveFeel& feel, float grooveBpm, double bpm)
{
    GrooveFeel out = feel;
    if (feel.swing8 < 0.58f || grooveBpm <= 0.0f || bpm <= 0.0)
        return out;
    const double ratio = feel.swing8 / juce::jmax (0.01, 1.0 - (double) feel.swing8);
    const double adapted = juce::jlimit (1.0, 3.5, ratio + 0.01 * ((double) grooveBpm - bpm));
    out.swing8 = (float) (adapted / (1.0 + adapted));
    out.swing16 = feel.swing16 * (float) ((out.swing8 - 0.5) / juce::jmax (0.01, (double) feel.swing8 - 0.5));   // la 'e' sigue al tresillo
    return out;
}

std::vector<StepHit> parseLine (const char* steps)
{
    std::vector<StepHit> hits;
    constexpr double step = 0.25;

    for (int i = 0; steps[i] != 0; ++i)
    {
        const double at = i * step;
        const char c = steps[i];

        switch (c)
        {
            case 'X': hits.push_back ({ at, 1.0f, 0, false, true, i }); break;
            case 'x': hits.push_back ({ at, 0.8f, 0, false, false, i }); break;
            case 'g': hits.push_back ({ at, 0.35f, 0, true, false, i }); break;
            case 's': hits.push_back ({ at + (i % 4 == 2 ? 1.0 / 6.0 : 0.0), 0.75f, 0, false, false, i }); break;
            case 'r':
                hits.push_back ({ at, 0.6f, 0, false, false, i });
                hits.push_back ({ at + step * 0.5, 0.75f, 0, false, false, i });
                break;
            case 'f':
                hits.push_back ({ at - 0.03, 0.4f, 0, true, false, i });
                hits.push_back ({ at, 1.0f, 0, false, true, i });
                break;
            case 't':
                for (int k = 0; k < 3; ++k)
                    hits.push_back ({ at + k * (2.0 * step / 3.0), 0.65f + 0.1f * (float) k, 0, false, false, i });
                break;
            case 'h': case 'm': case 'l':
                hits.push_back ({ at, 0.8f, c, false, false, i });
                break;
            case 'H': case 'M': case 'L':
                hits.push_back ({ at, 1.0f, (char) (c - 'A' + 'a'), false, true, i });
                break;
            default:
                break;   // '.' y '-'
        }
    }

    return hits;
}

//==============================================================================
// Fills. Cada uno tiene la duracion de sus lineas: 4 = 1 tiempo, 8 = 2, 16 = 1 compas.
namespace
{
   #include "gen/LibraryGrooves.inc"

    const std::vector<FillTemplate>& fills()
    {
        static const std::vector<FillTemplate> list = {
            // 1 tiempo
            { "snare4",     { { 'S', "xxxx" } } },
            { "snare32x4",  { { 'S', "rrrr" } } },
            { "snareTrip4", { { 'S', "t-t-" } } },
            { "flam4",      { { 'S', "f.f." } }, false },
            { "kickSnare4", { { 'K', "X.X." }, { 'S', ".X.X" } } },
            { "tom4",       { { 'T', "hmll" } } },
            { "hatRoll4",   { { 'H', "rrrr" } }, true, false },
            { "hatTrip4",   { { 'H', "t-t-" } }, true, false },
            { "openHat4",   { { 'H', "x..." }, { 'O', "..X." } }, false, false },
            { "stop4",      { { 'S', "...X" } }, false },
            { "perc4",      { { 'P', "hhml" } } },
            { "bongo4",     { { 'B', "hhml" } } },
            { "timbal4",    { { 'T', "hhrr" } } },
            { "dembow4",    { { 'K', "X..." }, { 'S', "x.xx" } } },

            // 2 tiempos
            { "snare8",     { { 'S', "x.x.xxxx" } } },
            { "snare8b",    { { 'S', "xxxxxxrr" } } },
            { "roundKit8",  { { 'S', "xx......" }, { 'T', "..hhmmll" } } },
            { "tom8",       { { 'T', "hhmmllll" } } },
            { "kickSnare8", { { 'K', "X.X.X.X." }, { 'S', ".X.X.XXX" } } },
            { "trapHats8",  { { 'H', "t-t-t-t-" }, { 'K', "X......x" } }, true, false },
            { "kickRoll8",  { { 'K', "x.x.xxxx" } }, true, false },
            { "break8",     { { 'K', "......X." }, { 'S', "......XX" } }, false },
            { "perc8",      { { 'P', "hhmmhhll" } } },
            { "bongo8",     { { 'B', "hmhmhlhL" } } },
            { "alegre8",    { { 'P', "h.hh.h.L" } } },
            { "timbalRoll8",{ { 'T', "h.h.rrrr" } } },
            { "tambora8",   { { 'P', "....rrxL" } } },
            { "dembow8",    { { 'K', "X...X..." }, { 'S', "x.xxx.xx" } } },
            { "clapRoll8",  { { 'K', "X...X..." }, { 'C', "xxxxxxxx" } } },
            { "amen8",      { { 'K', "X.X...X." }, { 'S', "x.x.xX.x" } }, false },

            // 1 compas
            { "build16",    { { 'K', "X...X...X...X..." }, { 'S', "x...x...x.x.xxxx" } } },
            { "snareRoll16",{ { 'S', "x.x.x.x.xxxxrrrr" } } },
            { "rockFill16", { { 'K', "X.......X......." }, { 'S', "....x.x.xx......" }, { 'T', "..........hhmmll" } } },
            { "tomRun16",   { { 'S', "x.x............." }, { 'T', "....hhhhmmmmllll" } } },
            { "trap16",     { { 'H', "x.x.t-t-rrrrt-t-" } }, true, false },
            { "dnb16",      { { 'K', "X.........X....." }, { 'S', "x.x.xx.xx.xxrrrr" } } },
            { "funk16",     { { 'K', "X..x..x...x....." }, { 'S', "....x..g.g.gx..X" } }, false },
            { "abanico16",  { { 'P', "x.x.xx.xrrrrX..." }, { 'W', "x...x...x......." } } },
            { "timbales16", { { 'T', "h.hhm.mml.lll.rr" } } },
            { "conga16",    { { 'P', "h.h.m.m.hhmml.lL" } } },
            { "reggaeton16",{ { 'K', "X...X...X...X..." }, { 'S', "...X..X.x.xxxxxx" } } },
            { "merengue16", { { 'Z', "x.xxx.xxx.xxx.xx" }, { 'P', "..x...x.rrrrX..." } } },
            { "alegre16",   { { 'P', "h.hh.lh.hhl.h.hL" } } },                                  // el tambor grave improvisa
            { "mambo16",    { { 'P', "x.hl..hlx.hlrrxL" }, { 'W', "x...x...x...x..." } } },     // conga, tambora y cencerro
            { "majao16",    { { 'B', "H.h.h.hhm.m.lll." } } },                                  // el bongo se suelta
            { "timbal16",   { { 'T', "....h.h.hhm.mllL" } } },                                  // remate de frase en el timbal
            { "timbalDembow16", { { 'K', "X...X...X...X..." }, { 'A', "x..x..x.x..x.xxx" } } }, // linea de timbal que recuerda a la clave
            { "bolero16",   { { 'P', "x.x.x.x.xxxxxxxX" } } },

            // Redobles de Pocket Operations ("Drum Roll"), un compas
            { "poRoll2",    { { 'K', "............x.x." }, { 'S', "x.xxx.x.xxxx...." } } },
            { "poRoll4",    { { 'K', "x.....x.....x..." }, { 'S', "...xx..xx......x" }, { 'Y', "x.....x.....x..." } } },
            { "poRoll7",    { { 'T', "..hm..mm..ll.l.." }, { 'S', "x...x...x...x..." } } },
            { "poRoll8",    { { 'T', "..h.m...m.mm..ll" }, { 'S', "x......x....x..." } } },
            { "poRoll9",    { { 'T', "..h.m.....m.l.l." }, { 'S', "xx....x.xx......" } } },
            { "poRoll10",   { { 'T', "..hh..mm..mm..ll" }, { 'S', "xx..xx..xx..xx.." } } },
            { "poRoll11",   { { 'T', ".h..m..m..l..hll" }, { 'S', "x..x..x..x..x..." }, { 'K', "..x..x..x..x...." } } },
            { "poRoll13",   { { 'T', ".h...m...m...l.." }, { 'S', "x...x...x...x..." }, { 'K', "..xx..xx..xx..xx" } } },
            { "poRoll14",   { { 'T', "lllmmmmmmhhhhmml" } } },
            { "poRoll15",   { { 'T', ".h.l...l.h.l...l" }, { 'S', "x...x...x...x..." } } },
            { "poRoll16",   { { 'S', "xx....xx....xx.." }, { 'K', "..x.x.....x...x." }, { 'Y', "....x.....x....." } } },
            { "poRoll17",   { { 'T', "..hh....mm......" }, { 'S', "xx..x.xx..x.xxxx" }, { 'Y', "....x.....x....." } } },
            { "poRoll18",   { { 'S', "x.....x........." }, { 'K', "..x.x...x.x...x." }, { 'Y', "x.....x.....x..." } } },
            { "poRoll19",   { { 'S', "xx....xx....xx.." }, { 'K', "..x.x...x.x...x." }, { 'Y', "..x.x...x.x...x." } } },
            { "poRoll20",   { { 'T', "..h.h.m.......ml" }, { 'S', "x.......x.x..x.." }, { 'K', ".x.x.x.x.x.xx..." }, { 'Y', "........x......." } } },
        };
        return list;
    }

    const FillTemplate* fill (const char* name)
    {
        for (const auto& f : fills())
            if (juce::String (f.name) == name)
                return &f;
        jassertfalse;
        return &fills().front();
    }

    using F = std::vector<std::pair<const FillTemplate*, float>>;

    F kitFills()
    {
        return { { fill ("snare8"), 2.0f }, { fill ("roundKit8"), 2.0f }, { fill ("tom8"), 2.0f }, { fill ("snare4"), 1.5f },
                 { fill ("rockFill16"), 2.0f }, { fill ("tomRun16"), 1.0f }, { fill ("flam4"), 1.0f }, { fill ("tom4"), 1.5f },
                 { fill ("poRoll7"), 1.0f }, { fill ("poRoll8"), 1.0f }, { fill ("poRoll9"), 1.0f }, { fill ("poRoll10"), 1.0f },
                 { fill ("poRoll11"), 1.0f }, { fill ("poRoll15"), 1.0f }, { fill ("poRoll17"), 1.0f } };
    }

    //  1...2...3...4...   referencia de posiciones (semicorcheas)
    //  K4 = kick a negras (four on the floor)
    constexpr const char* K4 = "X...X...X...X...";
    constexpr const char* BB = "....X.......X...";   // backbeat en 2 y 4
    constexpr const char* H8 = "x.x.x.x.x.x.x.x.";
    constexpr const char* H16 = "xxxxxxxxxxxxxxxx";
    constexpr const char* OFF = "..x...x...x...x.";  // contratiempos (hat abierto)
    constexpr const char* DEMBOW = "...X..X....X..X.";

    std::vector<StyleLibrary> buildLibraries()
    {
        std::vector<StyleLibrary> libs ((size_t) StyleId::Count);
        using S = StyleId;

        // Sin genero: solo fills neutros (los grooves salen de lo grabado).
        libs[(size_t) S::None].fills = kitFills();
        for (const char* f : { "hatRoll4", "hatTrip4", "openHat4", "perc4", "perc8", "kickSnare4", "snare8b", "stop4" })
            libs[(size_t) S::None].fills.push_back ({ fill (f), 1.0f });

        //==============================================================================
        // ELECTRONICA

        libs[(size_t) S::House] = {
            {
                { "Classic House",   { { 'K', K4 }, { 'C', BB }, { 'O', OFF }, { 'H', "...g...g...g...g" } }, 2.5f },
                { "House 2",         { { 'K', K4 }, { 'S', BB }, { 'H', H16 }, { 'O', "..x..x....x..x.." } }, 1.5f },
                { "Brit House",      { { 'K', K4 }, { 'C', BB }, { 'H', "xx.xxx.xxx.xxx.x" }, { 'O', OFF } }, 1.5f },
                { "French House",    { { 'K', K4 }, { 'C', BB }, { 'Z', "xxx.x.xxxxx.x.xx" }, { 'H', H16 }, { 'O', ".x.x.x.x.x.x.x.x" } }, 0.8f },
                { "Chicago Jack",    { { 'K', K4 }, { 'S', BB }, { 'H', "xx.xxx.xxx.xxx.x" }, { 'O', OFF } } },
                { "Tech House Roll", { { 'K', K4 }, { 'C', BB }, { 'O', OFF }, { 'Z', "gxgxgxgxgxgxgxgx" }, { 'I', ".......x.......x" } }, 1.5f },
                { "Garage House",    { { 'K', "X...X...X...X..x" }, { 'C', "....X..g....X..." }, { 'O', OFF }, { 'P', "...x..x....x.x.." } } },
                { "Dirty House",     { { 'K', "X.x.X...X.x.X..x" }, { 'S', BB }, { 'C', "..x.x...x.x.x..." }, { 'H', "..........x....x" }, { 'O', "..x.......x...x." } }, 0.6f, "dirty" },
            },
            F { { fill ("build16"), 3.0f }, { fill ("clapRoll8"), 3.0f }, { fill ("snare8b"), 2.0f }, { fill ("snare4"), 2.0f },
                { fill ("hatRoll4"), 1.0f }, { fill ("openHat4"), 1.0f }, { fill ("snareRoll16"), 1.0f }, { fill ("perc8"), 1.0f } }
        };

        libs[(size_t) S::DeepHouse] = {
            {
                { "Deep House",      { { 'K', K4 }, { 'C', BB }, { 'H', ".x.....x.x......" }, { 'O', OFF } }, 2.0f },
                { "Slow Deep House", { { 'K', K4 }, { 'C', BB }, { 'Z', H16 }, { 'H', "x...x...x...x..." }, { 'O', "..xx..xx.xx.x..." } }, 1.5f },
                { "Deep Shuffle",    { { 'K', K4 }, { 'C', BB }, { 'H', OFF }, { 'R', H8 }, { 'P', "......x.......x." } }, 1.5f },
                { "Deeper House",    { { 'K', K4 }, { 'C', ".x.......x......" }, { 'T', "..m....m..m....." }, { 'Z', "...x....x......." }, { 'O', "..x...x...xx..x." } }, 0.8f, "deeper" },
            },
            F { { fill ("clapRoll8"), 2.0f }, { fill ("snare4"), 2.0f }, { fill ("perc8"), 2.0f }, { fill ("openHat4"), 2.0f },
                { fill ("hatRoll4"), 1.0f }, { fill ("build16"), 1.0f }, { fill ("perc4"), 1.0f } }
        };

        libs[(size_t) S::Techno] = {
            {
                { "Techno",     { { 'K', "X...X...X...X.x." }, { 'S', BB }, { 'H', ".........x......" }, { 'O', OFF } }, 1.5f },
                { "Berlin",     { { 'K', K4 }, { 'H', OFF }, { 'C', "....x.......x..." }, { 'R', H8 } }, 2.0f },
                { "Detroit",    { { 'K', K4 }, { 'C', BB }, { 'H', "gxXxgxXxgxXxgxXx" } } },
                { "Hypnotic",   { { 'K', "X...X...X...X.x." }, { 'I', "...x..x....x..x." }, { 'H', OFF }, { 'P', "......x.......x." } } },
                { "Industrial", { { 'K', "X..xX...X..xX..." }, { 'S', BB }, { 'H', H8 }, { 'O', "..............x." } } },
                { "Minimal",    { { 'K', K4 }, { 'I', ".......x..x....." }, { 'O', OFF }, { 'Z', "gxgxgxgxgxgxgxgx" } } },
            },
            F { { fill ("build16"), 3.0f }, { fill ("snare8"), 2.0f }, { fill ("hatRoll4"), 2.0f }, { fill ("perc8"), 2.0f },
                { fill ("snare4"), 1.0f }, { fill ("snare32x4"), 1.0f }, { fill ("clapRoll8"), 1.0f } }
        };

        libs[(size_t) S::Trance] = {
            {
                { "Classic Trance", { { 'K', K4 }, { 'C', BB }, { 'O', OFF }, { 'H', H16 } }, 2.0f },
                { "Uplifting",      { { 'K', K4 }, { 'S', BB }, { 'O', "..X...X...X...X." }, { 'R', H8 } }, 1.5f },
                { "Psytrance",      { { 'K', K4 }, { 'C', "....x.......x..." }, { 'O', OFF }, { 'H', "gxxxgxxxgxxxgxxx" } } },
                { "Tech Trance",    { { 'K', K4 }, { 'C', BB }, { 'O', OFF }, { 'Z', "x.xxx.xxx.xxx.xx" } } },
            },
            F { { fill ("snareRoll16"), 3.0f }, { fill ("build16"), 3.0f }, { fill ("clapRoll8"), 2.0f }, { fill ("snare8b"), 2.0f },
                { fill ("snare32x4"), 1.0f } }
        };

        libs[(size_t) S::Hardstyle] = {
            {
                { "Hardstyle", { { 'K', K4 }, { 'C', BB }, { 'O', OFF } }, 2.0f },
                { "Rawstyle",  { { 'K', K4 }, { 'S', BB }, { 'O', OFF }, { 'H', H16 } } },
                { "Euphoric",  { { 'K', K4 }, { 'C', BB }, { 'O', OFF }, { 'R', H8 } } },
            },
            F { { fill ("build16"), 3.0f }, { fill ("snareRoll16"), 2.0f }, { fill ("kickRoll8"), 2.0f }, { fill ("clapRoll8"), 2.0f } }
        };

        libs[(size_t) S::Disco] = {
            {
                { "Disco",     { { 'K', K4 }, { 'S', BB }, { 'H', "xx.xxx.xxx.xxx.x" }, { 'O', OFF } }, 2.0f },
                { "Disco Pop", { { 'K', K4 }, { 'S', BB }, { 'O', OFF }, { 'H', "x...x...x...x..." } }, 1.5f },
                { "Nu-Disco",  { { 'K', K4 }, { 'C', BB }, { 'O', OFF }, { 'Z', H16 } } },
            },
            F { { fill ("snare8"), 3.0f }, { fill ("tom8"), 2.0f }, { fill ("roundKit8"), 2.0f }, { fill ("snare4"), 2.0f },
                { fill ("build16"), 1.0f }, { fill ("openHat4"), 1.0f } }
        };

        libs[(size_t) S::Electro] = {
            {
                { "Electro 1",       { { 'K', "X.....x.........X.....x...x...x." }, { 'S', BB } }, 1.5f },
                { "Electro 2",       { { 'K', "X.....x.........X.........x..x.." }, { 'S', BB } } },
                { "Electro 3",       { { 'K', "X.....x....x....X.....x....x.x.." }, { 'S', BB } } },
                { "Electro 4",       { { 'K', "X.....x...x..x.." }, { 'S', BB } } },
                { "Siberian Nights", { { 'K', "X.....x........." }, { 'S', BB }, { 'H', "x.xxx.xxx.xxx.xx" } } },
                { "Planet Rock",     { { 'K', "X.....x.........X.....x...x..x.." }, { 'S', BB }, { 'C', BB }, { 'H', "x.xxx.xxx.xxxxxx" }, { 'W', "x.x.x.xx.x.xx.x." } }, 2.0f },
                { "New Wave",        { { 'K', "X.....x.xx......" }, { 'S', BB }, { 'H', H16 }, { 'O', "..x............." }, { 'Z', "....x.......x..." } } },
            },
            F { { fill ("kickSnare8"), 2.0f }, { fill ("snare8"), 2.0f }, { fill ("break8"), 1.0f }, { fill ("snare4"), 1.0f },
                { fill ("clapRoll8"), 1.0f }, { fill ("snare32x4"), 1.0f } }
        };

        libs[(size_t) S::MiamiBass] = {
            {
                { "Miami Bass",      { { 'K', "X.....x...x..x.." }, { 'S', BB }, { 'H', "x.xxx.xxx.xxx.xx" } }, 2.0f },
                { "Rock the Planet", { { 'K', "X..x..x........." }, { 'S', BB }, { 'H', "x.xxx.xxx.xxxxxx" } } },
                { "Most Wanted",     { { 'K', "X.....x.xx.....x..x...x.xx......" }, { 'S', BB }, { 'C', BB },
                                       { 'H', "x.x.x.x.x.x.x.x.x...x.x.x.x.x.x." }, { 'O', "..................x............." } } },
                { "Inna Club",       { { 'K', "..x....x..x....x" }, { 'S', BB }, { 'C', BB }, { 'O', H8 } }, 0.6f },
            },
            F { { fill ("kickSnare8"), 2.0f }, { fill ("snare8"), 2.0f }, { fill ("kickRoll8"), 2.0f }, { fill ("stop4"), 1.0f },
                { fill ("snare32x4"), 1.0f } }
        };

        libs[(size_t) S::UKGarage] = {
            {
                { "2-Step",       { { 'K', "X.........X....." }, { 'S', BB }, { 'H', OFF }, { 'P', "...x.......x...." } }, 2.0f },
                { "UK Garage A",  { { 'K', "X.........x....." }, { 'C', BB }, { 'H', "..xx..x...x...xx" }, { 'I', ".x.....x.....x.." }, { 'T', ".....m.....m...." } }, 1.5f },
                { "UK Garage B",  { { 'K', "X.........x....." }, { 'C', BB }, { 'H', OFF }, { 'I', ".......x.....x.." }, { 'T', ".....m.....m...." } }, 1.5f },
                { "Skippy",       { { 'K', "X......x..X....." }, { 'S', BB }, { 'H', "x.xx.xx.x.xx.xx." }, { 'O', "..............x." } } },
                { "Shuffle Bass", { { 'K', "X.........X..x.." }, { 'S', "....X..g....X..." }, { 'H', "x.xx.xx.x.xx.xx." } } },
                { "Speed Garage", { { 'K', K4 }, { 'S', BB }, { 'O', OFF }, { 'H', "...x...x...x...x" } }, 0.8f, "speed" },
            },
            F { { fill ("snare8"), 2.0f }, { fill ("perc8"), 2.0f }, { fill ("kickSnare4"), 2.0f }, { fill ("openHat4"), 2.0f },
                { fill ("snare4"), 1.0f } }
        };

        libs[(size_t) S::Dubstep] = {
            {
                { "Dubstep A",  { { 'K', "X.........x....." }, { 'S', "........X......." }, { 'H', ".xx...x....x..x." }, { 'O', "....x........x.." } }, 2.0f },
                { "Dubstep B",  { { 'K', "X..x..x...x....." }, { 'S', "........X......." }, { 'H', ".xx...x....x..x." }, { 'O', "....x........x.." } }, 1.5f },
                { "Halftime",   { { 'K', "X......x..x....." }, { 'S', "........X......." }, { 'H', H8 } } },
                { "Ratcheted",  { { 'K', "X..x....X..x...." }, { 'S', "....X.......X..x" }, { 'H', "xx...xxxxx.xxx.x" }, { 'O', "......x........." } }, 0.7f, "ratchet" },
            },
            F { { fill ("snareRoll16"), 2.0f }, { fill ("snare32x4"), 2.0f }, { fill ("snare8b"), 2.0f }, { fill ("hatTrip4"), 1.0f },
                { fill ("kickSnare8"), 1.0f } }
        };

        libs[(size_t) S::DnB] = {
            {
                { "Two-Step",  { { 'K', "X.........X....." }, { 'S', BB }, { 'H', H8 } }, 2.5f },
                { "DnB 1",     { { 'K', "X..x...x.xx....xX.x....xxxx....." }, { 'S', BB }, { 'H', H8 } } },
                { "DnB 2",     { { 'K', "X......x.x.x...xX..........x...." }, { 'S', BB }, { 'H', "x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.xx" } } },
                { "DnB 3",     { { 'K', "X.........x....." }, { 'S', BB }, { 'H', H16 }, { 'O', "......xxxx......" } } },
                { "Rollers",   { { 'K', "X.......X.X....." }, { 'S', BB }, { 'H', H16 } } },
                { "Jump Up",   { { 'K', "X..X......X....." }, { 'S', "....X..g....X..g" }, { 'H', "x.xxx.xxx.xxx.xx" } } },
                { "DnB 4",     { { 'K', "X.....x.............x.....x....." }, { 'S', "....X.....x.x.......X.......X..." }, { 'H', H8 }, { 'O', "x..............................." } }, 0.8f, "dnb4" },
                { "Halftime",  { { 'K', "X.........X....." }, { 'S', "........X......." }, { 'H', H8 } }, 0.8f, "half" },
            },
            F { { fill ("dnb16"), 3.0f }, { fill ("snare8b"), 3.0f }, { fill ("snareRoll16"), 2.0f }, { fill ("snare32x4"), 2.0f },
                { fill ("amen8"), 1.0f }, { fill ("tom8"), 1.0f } }
        };

        libs[(size_t) S::Jungle] = {
            {
                { "Amen",     { { 'K', "X.X.......XX....X.X.......XX....X.X.......x.....X.X.......x....." },
                                { 'S', "....X..x.x..X..x....X..x.x..X..x.......x.x..X..x.x..x..x.x....x." },
                                { 'I', "..............................................x................." },
                                { 'H', "x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x...x.x." },
                                { 'Y', "..........................................................x....." } }, 2.5f },
                { "Amen A",   { { 'K', "X.X.......XX...." }, { 'S', "....X..x.x..X..x" }, { 'H', H8 } }, 1.5f },
                { "Jungle A", { { 'K', "X.X.......x....." }, { 'S', "....X..x.x....x." }, { 'H', H8 }, { 'O', "x..............." } } },
                { "Jungle B", { { 'K', ".XX.......x....." }, { 'S', ".x..X..x.x....x." }, { 'H', H8 } } },
                { "Think",    { { 'K', "X......XX.....X." }, { 'S', BB }, { 'H', H8 } } },
            },
            F { { fill ("amen8"), 3.0f }, { fill ("snareRoll16"), 2.0f }, { fill ("snare32x4"), 2.0f }, { fill ("dnb16"), 2.0f },
                { fill ("snare8b"), 1.0f } }
        };

        libs[(size_t) S::Breakbeat] = {
            {
                { "Standard Break 1", { { 'K', "X.........x....." }, { 'S', BB }, { 'H', H8 } }, 2.0f },
                { "Standard Break 2", { { 'K', "X.x.......x....." }, { 'S', BB }, { 'H', "x.x.x.xxx.x...x." } }, 1.5f },
                { "Rolling Break",    { { 'K', "X......x..x....." }, { 'S', BB }, { 'H', H8 } } },
                { "Think",            { { 'K', "X......XX.....X." }, { 'S', BB }, { 'H', H8 } } },
                { "Apache",           { { 'K', "X.....X.X......." }, { 'S', BB }, { 'P', "x.xxx.xxx.xxx.xx" }, { 'H', H8 } } },
                { "The Big Beat",     { { 'K', "X..x..x.x.......X.x...x.xx......" }, { 'S', BB }, { 'H', "....x.......x...x.x.x.x.x...x.x." },
                                        { 'O', "..........x....................." }, { 'W', H8 } } },
                { "Funky Drummer",    { { 'K', "X.x...x...x..x.." }, { 'S', "....X..x.x.xX..x" }, { 'H', "xxxxxxx.xxxxx.xx" }, { 'O', ".......x.....x.." } }, 1.0f, "funky" },
                { "Standard Break 3", { { 'K', "X.x...x...x....." }, { 'S', "....X..x.x..X..." }, { 'H', H8 } }, 1.0f, "sb3" },
            },
            F { { fill ("amen8"), 3.0f }, { fill ("funk16"), 2.0f }, { fill ("snare8"), 2.0f }, { fill ("kickSnare8"), 2.0f },
                { fill ("tom8"), 1.0f }, { fill ("stop4"), 1.0f }, { fill ("poRoll16"), 1.0f }, { fill ("poRoll19"), 1.0f } }
        };

        libs[(size_t) S::Footwork] = {
            {
                { "Footwork A", { { 'K', "X..x..x.X..x..x." }, { 'C', "............X..." }, { 'H', "..x.......x....." }, { 'I', H16 } }, 2.0f },
                { "Footwork B", { { 'K', "X..x..x.X..x..x.X.....x........." }, { 'C', "............X..." }, { 'S', BB },
                                  { 'H', "..x...xx..x...x.x.xxx.xxx.xxx.xx" }, { 'I', H16 } } },
            },
            F { { fill ("hatTrip4"), 2.0f }, { fill ("snare32x4"), 2.0f }, { fill ("clapRoll8"), 1.0f }, { fill ("kickRoll8"), 1.0f } }
        };

        libs[(size_t) S::JerseyClub] = {
            {
                { "Jersey Club",  { { 'K', "X...X...X..X..X." }, { 'C', BB }, { 'P', "...........x.x.x" } }, 2.0f },
                { "Jersey Bounce",{ { 'K', "X...X...X..X..X." }, { 'S', BB }, { 'O', OFF } } },
                { "Jersey Hats",  { { 'K', "X...X...X..X..X." }, { 'C', BB }, { 'H', H8 }, { 'P', "...........x.x.x" } } },
            },
            F { { fill ("kickRoll8"), 2.0f }, { fill ("clapRoll8"), 2.0f }, { fill ("snare4"), 1.0f }, { fill ("stop4"), 1.0f } }
        };

        libs[(size_t) S::Synthwave] = {
            {
                { "Synthwave",   { { 'K', "X.......X......." }, { 'S', BB }, { 'H', H16 }, { 'O', ".............x.." } }, 2.0f },
                { "80s Gated",   { { 'K', "X.......X.x....." }, { 'S', BB }, { 'H', H8 } }, 1.5f },
                { "Bleu Monday", { { 'K', "X.......X......." }, { 'S', BB }, { 'C', BB }, { 'O', OFF }, { 'H', "x..xx..xx..xx..x" } } },
            },
            F { { fill ("tom8"), 3.0f }, { fill ("roundKit8"), 2.0f }, { fill ("tomRun16"), 2.0f }, { fill ("snare8"), 2.0f },
                { fill ("poRoll14"), 1.0f } }
        };

        libs[(size_t) S::Amapiano] = {
            {
                { "Amapiano",        { { 'K', K4 }, { 'Z', "gxXxgxXxgxXxgxXx" }, { 'O', OFF }, { 'I', BB }, { 'P', "L..l..L...L..l.." } }, 2.0f },
                { "Amapiano Sparse", { { 'K', "X.......X......." }, { 'Z', "gxXxgxXxgxXxgxXx" }, { 'O', OFF }, { 'I', BB }, { 'P', "L.....l.L..l...." } } },
            },
            F { { fill ("perc8"), 2.0f }, { fill ("snare32x4"), 2.0f }, { fill ("hatTrip4"), 1.0f }, { fill ("perc4"), 1.0f } }
        };

        libs[(size_t) S::AfroHouse] = {
            {
                { "Afro House",  { { 'K', K4 }, { 'C', BB }, { 'Z', H16 }, { 'P', "..h..h.l..h..hm." }, { 'O', OFF } }, 2.0f },
                { "Afro Tribal", { { 'K', K4 }, { 'I', "x..x..x...x.x..." }, { 'P', "l.h.l.hhl.h.l.hh" }, { 'Z', "x.xxx.xxx.xxx.xx" } } },
            },
            F { { fill ("perc8"), 3.0f }, { fill ("perc4"), 2.0f }, { fill ("clapRoll8"), 1.0f }, { fill ("build16"), 1.0f } }
        };

        libs[(size_t) S::Gqom] = {
            {
                { "Gqom 3-Step", { { 'K', "X.....x.....x..." }, { 'C', BB }, { 'T', "..l...l...l...l." } }, 2.0f },
                { "Gqom Broken", { { 'K', "X..x...x..x..x.." }, { 'C', "........X......." }, { 'O', OFF } } },
                { "Sgubhu",      { { 'K', K4 }, { 'C', BB }, { 'T', "l..l..l.l..l..l." } } },
            },
            F { { fill ("tom8"), 2.0f }, { fill ("perc8"), 2.0f }, { fill ("stop4"), 1.0f } }
        };

        //==============================================================================
        // HIP HOP Y URBANO

        libs[(size_t) S::HipHop] = {
            {
                { "Boom Bap",      { { 'K', "X.........X....." }, { 'S', BB }, { 'H', H8 } }, 2.5f },
                { "Impeach",       { { 'K', "X......XX.....x." }, { 'S', BB }, { 'H', "x.x.x.xxx...x.x." }, { 'O', "..........x....." } }, 2.0f },
                { "Funky Drummer", { { 'K', "X.x...x...x..x.." }, { 'S', "....X..x.x.xX..x" }, { 'H', "xxxxxxx.xxxxx.xx" }, { 'O', ".......x.....x.." } }, 1.5f },
                { "Levee",         { { 'K', "XX.....x..XX....X.x.......XX...x" }, { 'S', BB }, { 'H', H8 } }, 1.5f },
                { "Think",         { { 'K', "X......XX.....X." }, { 'S', BB }, { 'H', H8 } } },
                { "Lazy Swing",    { { 'K', "X..x......X..x.." }, { 'S', "....X...g...X..." }, { 'H', H8 } } },
                { "Hip Hop 1",     { { 'K', "X.....xx...x..x.X......x...x...." }, { 'S', BB }, { 'H', H8 } } },
                { "Hip Hop 3",     { { 'K', "X.x.....x.x.....X.x.....xx.x...." }, { 'S', BB }, { 'H', H8 } } },
                { "Hip Hop 5",     { { 'K', "X.x....xx.x....x" }, { 'S', BB }, { 'H', H8 } } },
                { "Hip Hop 7",     { { 'K', "X......x..x..x.x" }, { 'S', BB }, { 'H', H8 } } },
                { "Hip Hop 8",     { { 'K', "X..x....x.xx...." }, { 'S', BB }, { 'H', "xx.xx.xxxx.xx.xx" }, { 'O', ".....x.......x.." } } },
                { "Back to Cali",  { { 'K', "X.....x.........X.....x...x..x.." }, { 'S', BB }, { 'C', "....x.x.x...x.x.x...x.x.x...x..." },
                                     { 'H', "x.x.x.x.x.x.x.x.x.x.x.x.x.x...x." }, { 'O', "............................x..." } } },
                { "Snoop Styles",  { { 'K', "X..x..x...x....." }, { 'S', BB }, { 'C', BB }, { 'I', "..x..x..x..x...." }, { 'O', "x..x..x...x....." } } },
                { "The Groove",    { { 'K', "X..x...x...x..x.X..x...x...x...." }, { 'S', BB }, { 'H', "x.x.x.x.x.x.x.x.x.x.x.x.x.x.xx.." },
                                     { 'O', ".......x..............x...xxx.x." }, { 'Z', "....x.......x..." } } },
            },
            F { { fill ("stop4"), 3.0f }, { fill ("kickSnare4"), 2.0f }, { fill ("snare4"), 1.0f }, { fill ("funk16"), 2.0f },
                { fill ("kickSnare8"), 2.0f }, { fill ("break8"), 2.0f }, { fill ("poRoll18"), 1.0f } }
        };

        libs[(size_t) S::Trap] = {
            {
                { "Trap",         { { 'K', "X.....x.....x..." }, { 'S', "........X......." }, { 'H', H8 } }, 2.0f },
                { "Atlanta",      { { 'K', "X......x..X....." }, { 'S', "........X......." }, { 'H', "x.x.x.x.x.x.rrx." } }, 2.0f },
                { "Triplet Flow", { { 'K', "X.....x...X....." }, { 'S', "........X......." }, { 'H', "x.x.t-x.x.x.t-x." } }, 1.5f },
                { "Rage",         { { 'K', "X.......X.x....." }, { 'S', "........X......." }, { 'H', H8 }, { 'O', "......x........x" } } },
                { "Bounce",       { { 'K', "X..X......X....." }, { 'S', "........X......g" }, { 'H', "xxxxxxxxrrxxxxrr" } } },
            },
            F { { fill ("hatTrip4"), 3.0f }, { fill ("hatRoll4"), 3.0f }, { fill ("trap16"), 2.0f }, { fill ("kickRoll8"), 2.0f },
                { fill ("trapHats8"), 2.0f }, { fill ("stop4"), 2.0f }, { fill ("snare32x4"), 1.0f } }
        };

        // Caja en el 3 del primer compas y en el 4 del segundo; hats 3+3+2.
        libs[(size_t) S::UKDrill] = {
            {
                { "UK Drill",   { { 'K', "X......x..x.....X.........x..x.." }, { 'S', "........X...................X..." }, { 'H', "x..x..x.x..x..x." } }, 2.0f },
                { "Drill Slide",{ { 'K', "X..........x....X......x..x....." }, { 'S', "........X.................g.X..." }, { 'H', "x..x..x.x..x..x." } } },
                { "Drill Open", { { 'K', "X.......x.......X.....x...x....." }, { 'S', "........X...................X..." }, { 'H', "x..x..x.x..x..x." },
                                  { 'O', "...............x...............x" } } },
            },
            F { { fill ("hatTrip4"), 3.0f }, { fill ("hatRoll4"), 2.0f }, { fill ("trap16"), 2.0f }, { fill ("kickRoll8"), 1.0f } }
        };

        libs[(size_t) S::Phonk] = {
            {
                { "Memphis Phonk", { { 'K', "X......x..x....." }, { 'S', "........X......." }, { 'O', "...x.......x...." }, { 'W', "x..x..x.x..x..x." }, { 'H', H8 } }, 1.5f, "memphis" },
                { "Drift Phonk",   { { 'K', K4 }, { 'C', BB }, { 'H', H8 }, { 'W', "x..x..x...x..x.." } }, 2.0f, "drift" },
                { "Drift Phonk 2", { { 'K', K4 }, { 'C', BB }, { 'O', OFF }, { 'W', "x.xx.x.xx.x.x.xx" } }, 1.0f, "drift" },
            },
            F { { fill ("hatTrip4"), 2.0f }, { fill ("hatRoll4"), 2.0f }, { fill ("stop4"), 1.0f }, { fill ("snare32x4"), 1.0f } }
        };

        libs[(size_t) S::Reggaeton] = {
            {
                { "Dembow",      { { 'K', K4 }, { 'S', DEMBOW }, { 'H', H8 } }, 3.0f },
                { "Perreo",      { { 'K', K4 }, { 'S', "...X..X....X..XX" }, { 'H', H16 }, { 'P', "..x.......x....." } }, 1.5f },
                { "Old School",  { { 'K', "X..xX...X..xX..." }, { 'S', DEMBOW }, { 'Z', H8 } } },
                { "Moombahton",  { { 'K', K4 }, { 'S', "...x..x.x..x..x." }, { 'O', OFF } }, 1.0f, "moomba" },
                { "Reggaeton 3", { { 'K', "X.......X......." }, { 'S', "x..x..x.x..x..x." }, { 'H', "x..x..x.x..x..x." } }, 0.7f, "r3" },
            },
            F { { fill ("reggaeton16"), 3.0f }, { fill ("dembow8"), 3.0f }, { fill ("dembow4"), 2.0f }, { fill ("snare8b"), 1.0f },
                { fill ("tom4"), 1.0f }, { fill ("timbalDembow16"), 2.0f } }
        };

        libs[(size_t) S::Dembow] = {
            {
                { "Dembow Dominicano", { { 'K', K4 }, { 'S', DEMBOW }, { 'Z', H16 }, { 'O', OFF } }, 2.0f },
                { "Dembow Tambora",    { { 'K', K4 }, { 'S', DEMBOW }, { 'Z', "x.xxx.xxx.xxx.xx" }, { 'P', "x.hl..hlx.hl..hL" } }, 1.5f },
                { "Dembow Callejero",  { { 'K', K4 }, { 'S', DEMBOW }, { 'H', "xxxxrrxxxxxxrrxx" } } },
            },
            F { { fill ("dembow8"), 3.0f }, { fill ("reggaeton16"), 2.0f }, { fill ("snare8b"), 2.0f }, { fill ("dembow4"), 2.0f } }
        };

        libs[(size_t) S::BrazilianFunk] = {
            {
                { "Tamborzao",     { { 'K', "X..X..X...X..X.." }, { 'S', "....X..x..x.X..." }, { 'P', "x.xx.x.xx.x.xx.x" } }, 2.0f },
                { "Mandelao",      { { 'K', "X..X..X.X..X..X." }, { 'C', BB }, { 'H', H8 } } },
                { "Funk 150",      { { 'K', "X..x..X...X.x..." }, { 'S', "....x..X..x.X..x" }, { 'Z', H16 } } },
                { "Beat Bruxaria", { { 'K', "X..X......X..X.." }, { 'S', "........X......." }, { 'H', "x..x..x..x..x..x" } } },
            },
            F { { fill ("kickSnare8"), 3.0f }, { fill ("perc8"), 2.0f }, { fill ("snare8"), 2.0f }, { fill ("stop4"), 2.0f },
                { fill ("kickRoll8"), 2.0f } }
        };

        libs[(size_t) S::Dancehall] = {
            {
                { "Dancehall",        { { 'K', "X..x....X..x...." }, { 'C', BB }, { 'I', OFF }, { 'H', H8 }, { 'O', "..............x." } }, 2.0f },
                { "Dem Bow Riddim",   { { 'K', K4 }, { 'S', DEMBOW }, { 'H', H8 } }, 1.0f, "dembow" },
                { "Modern Dancehall", { { 'K', "X..x..x...x..x.." }, { 'C', BB }, { 'H', H16 } } },
            },
            F { { fill ("snare8"), 2.0f }, { fill ("tom4"), 2.0f }, { fill ("dembow4"), 1.0f }, { fill ("stop4"), 1.0f } }
        };

        libs[(size_t) S::Reggae] = {
            {
                { "One Drop",  { { 'K', "........X......." }, { 'I', "........X......." }, { 'H', H8 } }, 2.5f },
                { "Two Drop",  { { 'K', "X.......X......." }, { 'I', "........X......." }, { 'H', H8 } }, 1.5f },
                { "Half Drop", { { 'K', "X..............." }, { 'S', "........X......." }, { 'H', H8 } } },
                { "Steppers",  { { 'K', K4 }, { 'S', "........X......." }, { 'H', H8 }, { 'O', "..............x." } }, 1.5f },
            },
            F { { fill ("snareTrip4"), 2.0f }, { fill ("tom4"), 2.0f }, { fill ("flam4"), 2.0f }, { fill ("snare8"), 1.0f },
                { fill ("tom8"), 1.0f } }
        };

        libs[(size_t) S::Afrobeats] = {
            {
                { "Afrobeats 3+3+2", { { 'K', "X..x..x.X..x..x." }, { 'C', BB }, { 'Z', "gxgxgxgxgxgxgxgx" } }, 2.0f },
                { "Afrobeats",       { { 'K', "X.....x.X......." }, { 'C', BB }, { 'I', "...x..x....x..x." }, { 'Z', "gxXxgxXxgxXxgxXx" } }, 1.5f },
                { "Afroswing",       { { 'K', "X......x..X....." }, { 'C', BB }, { 'H', "x..x..x.x..x..x." } } },
            },
            F { { fill ("perc8"), 2.0f }, { fill ("perc4"), 2.0f }, { fill ("snare4"), 1.0f }, { fill ("hatTrip4"), 1.0f } }
        };

        libs[(size_t) S::Soca] = {
            {
                { "Soca",       { { 'K', K4 }, { 'S', "...x..x....x..x." }, { 'H', "xxx.xxx.xxx.xxx." }, { 'O', "...x...x...x...x" } }, 2.0f },
                { "Power Soca", { { 'K', K4 }, { 'C', BB }, { 'H', "xxx.xxx.xxx.xxx." }, { 'O', "...x...x...x...x" }, { 'W', H8 } } },
            },
            F { { fill ("snare8"), 2.0f }, { fill ("tom8"), 2.0f }, { fill ("build16"), 1.0f } }
        };

        //==============================================================================
        // LATINO
        // Salsa y son: un compas = dos de corcheas (cut time). Clave 2-3 y 3-2 no
        // se mezclan (familias distintas). Kick = bajo anticipado (2& y 4),
        // tumbao = slap en 2 y abiertos en 4 y 4&, martillo con abierto en 4 y 8.
        libs[(size_t) S::Salsa] = {
            {
                { "Salsa 2-3",         { { 'V', "..x.x...x..x..x." }, { 'K', "...x..x....x..x." }, { 'P', "..H...ll..H...ll" },
                                         { 'A', "x.x.xx.xx.xx.x.x" }, { 'Z', H16 } }, 2.0f, "23" },
                { "Salsa 2-3 Campana", { { 'V', "..x.x...x..x..x." }, { 'K', "...x..x....x..x." }, { 'P', "..H...ll..H...ll" },
                                         { 'W', "X.x.X.x.X.x.X.x." }, { 'B', "hmhLhmhLhmhLhmhL" } }, 1.5f, "23" },
                { "Salsa 3-2",         { { 'V', "x..x..x...x.x..." }, { 'K', "...x..x....x..x." }, { 'P', "..H...ll..H...ll" },
                                         { 'A', "x.xx.x.xx.x.xx.x" }, { 'Z', H16 } }, 1.5f, "32" },
                { "Salsa 3-2 Campana", { { 'V', "x..x..x...x.x..." }, { 'K', "...x..x....x..x." }, { 'P', "..H...ll..H...ll" },
                                         { 'W', "X.x.X.x.X.x.X.x." }, { 'B', "hmhLhmhLhmhLhmhL" } }, 1.0f, "32" },
            },
            F { { fill ("timbalRoll8"), 3.0f }, { fill ("timbales16"), 2.0f }, { fill ("perc8"), 2.0f }, { fill ("perc4"), 2.0f },
                { fill ("timbal4"), 2.0f }, { fill ("conga16"), 1.0f } }
        };

        // Cha-cha-cha (4/4 normal): campana a negras, guiro 1, 2, 2&, 3, 4, 4&,
        // tumbao con slap en 2 y abiertos en 4 y 4&.
        libs[(size_t) S::ChaChaCha] = {
            {
                { "Cha-cha-cha",      { { 'W', "X...x...X...x..." }, { 'Z', "x...x.x.x...x.x." }, { 'P', "....H.......l.l." }, { 'K', "........x......." } }, 2.0f },
                { "Cha-cha (bombo)",  { { 'W', "X...x...X...x..." }, { 'Z', "x...x.x.x...x.x." }, { 'P', "....H.......l.l." }, { 'K', "......x........." } } },
                { "Cha-cha bateria",  { { 'W', "X...x...X...x..." }, { 'H', "x...x.x.x...x.x." }, { 'Z', "x...x.x.x...x.x." }, { 'P', "....H.......l.l." }, { 'K', "........x......." } } },
            },
            F { { fill ("perc4"), 2.0f }, { fill ("perc8"), 2.0f }, { fill ("timbalRoll8"), 2.0f }, { fill ("timbal4"), 1.0f } }
        };

        libs[(size_t) S::Bolero] = {
            {
                { "Bolero Clasico", { { 'K', "X.......X.....x." }, { 'I', "....x.......x..." }, { 'P', "X.x.x.x.X.x.x.x." }, { 'Z', H8 } }, 2.0f },
                { "Bolero Son",     { { 'K', "X.....x.X......." }, { 'I', "......x.....x..." }, { 'P', "L.h.l.h.L.h.l.h." }, { 'Z', H8 } } },
                { "Bolero Lento",   { { 'K', "X..............." }, { 'I', "........x......." }, { 'P', "x...x.x.x...x.x." }, { 'Z', H8 } } },
            },
            F { { fill ("bolero16"), 3.0f }, { fill ("perc8"), 3.0f }, { fill ("perc4"), 2.0f }, { fill ("bongo4"), 1.0f } }
        };

        libs[(size_t) S::Merengue] = {
            {
                { "Merengue Clasico", { { 'K', K4 }, { 'Z', "x.xxx.xxx.xxx.xx" }, { 'P', "x.hl..hlx.hl..hL" } }, 2.0f },
                { "Merengue Calle",   { { 'K', K4 }, { 'Z', H16 }, { 'P', "..x.x.xx..x.x.xX" }, { 'W', "x...x...x...x..." } } },
                { "Apambichao",       { { 'K', "X.......X......." }, { 'Z', "x.xxx.xxx.xxx.xx" }, { 'P', "..xx..xx..xx..xL" } }, 1.0f, "pambiche" },
            },
            F { { fill ("merengue16"), 3.0f }, { fill ("mambo16"), 3.0f }, { fill ("tambora8"), 3.0f }, { fill ("perc4"), 2.0f }, { fill ("perc8"), 1.0f } }
        };

        // Bachata: derecho (bongo con acentos en 1 y 3, grave en 4; guira 1, 2, 2&, 3, 4, 4&)
        // y mambo (campana y guira corrida).
        libs[(size_t) S::Bachata] = {
            {
                { "Derecho",   { { 'B', "H.h.h.h.H.h.L.h." }, { 'Z', "X...x.x.X...x.x." }, { 'K', "X.......X......." } }, 2.0f, "derecho" },
                { "Derecho 2", { { 'B', "h.m.h.L.h.m.h.L." }, { 'Z', "X...x.x.X...x.x." }, { 'K', "X.......X......." } }, 1.0f, "derecho" },
                { "Mambo",     { { 'W', "X.x.X.x.X.x.X.x." }, { 'Z', "x.xxx.xxx.xxx.xx" }, { 'K', K4 } }, 1.0f, "mambo" },
            },
            F { { fill ("bongo8"), 3.0f }, { fill ("majao16"), 3.0f }, { fill ("bongo4"), 2.0f }, { fill ("perc8"), 1.0f } }
        };

        libs[(size_t) S::Cumbia] = {
            {
                { "Cumbia",          { { 'K', "X.......X......." }, { 'I', OFF }, { 'Z', "x.xxx.xxx.xxx.xx" }, { 'P', "h.hh..h.h.hh..hl" } }, 2.0f },
                { "Cumbia a negras", { { 'K', K4 }, { 'I', OFF }, { 'Z', "x.xxx.xxx.xxx.xx" } } },
            },
            F { { fill ("alegre8"), 3.0f }, { fill ("alegre16"), 3.0f }, { fill ("timbal16"), 2.0f }, { fill ("perc8"), 2.0f }, { fill ("perc4"), 2.0f }, { fill ("tambora8"), 1.0f } }
        };

        libs[(size_t) S::BossaNova] = {
            {
                { "Bossa Nova",     { { 'K', "X..xX..xX..xX..x" }, { 'I', "x..x..x...x..x.." }, { 'R', H16 } }, 2.0f, "32" },
                { "Bossa Nova 2-3", { { 'K', "X..xX..xX..xX..x" }, { 'I', "..x..x..x..x..x." }, { 'R', H16 } }, 1.0f, "23" },
            },
            F { { fill ("perc4"), 2.0f }, { fill ("tom4"), 1.0f }, { fill ("snare4"), 1.0f } }
        };

        libs[(size_t) S::Samba] = {
            {
                { "Samba",           { { 'K', "x..xX..xx..xX..x" }, { 'Z', "XxxxXxxxXxxxXxxx" }, { 'I', "x..x..x.x..x..x." } }, 2.0f },
                { "Samba Tamborim",  { { 'K', "x..xX..xx..xX..x" }, { 'P', "x.xx.x.x.xx.x.x." }, { 'H', OFF } } },
            },
            F { { fill ("snareRoll16"), 2.0f }, { fill ("perc8"), 2.0f }, { fill ("perc4"), 1.0f } }
        };

        libs[(size_t) S::NeoMambo] = {
            {
                { "Mambo Calle",   { { 'K', K4 }, { 'S', "..X...X...X...X." }, { 'H', H16 }, { 'P', "x..x..x.x..x..x." } }, 2.0f },
                { "Mambo Palmas",  { { 'K', K4 }, { 'C', "....X..x....X..x" }, { 'Z', "x.xxx.xxx.xxx.xx" }, { 'P', OFF } } },
                { "Mambo Campana", { { 'K', "X..xX...X..xX..." }, { 'S', DEMBOW }, { 'H', H8 }, { 'W', H8 } } },
            },
            F { { fill ("perc8"), 3.0f }, { fill ("dembow8"), 2.0f }, { fill ("snare8b"), 2.0f }, { fill ("perc4"), 2.0f } }
        };

        //==============================================================================
        // ROCK, POP, FUNK Y OTROS

        libs[(size_t) S::Pop] = {
            {
                { "Basic Pop",   { { 'K', "X.......X.X....." }, { 'S', BB }, { 'H', H8 } }, 2.0f },
                { "Billie Jean", { { 'K', "X.......X......." }, { 'S', BB }, { 'H', H8 } }, 1.5f },
                { "Motown",      { { 'K', "X.x.X.x.X.x.X.x." }, { 'S', BB }, { 'Z', "....x.......x..." }, { 'H', H8 } } },
                { "Pop 1",       { { 'K', "XX.x...x..x....." }, { 'S', BB }, { 'C', BB }, { 'H', H16 }, { 'O', "x..x..x.xx......" } }, 0.7f },
                { "Ballad",      { { 'K', "X.......x......." }, { 'S', "........X......." }, { 'H', H8 } }, 0.8f, "half" },
            },
            kitFills()
        };

        libs[(size_t) S::Rock] = {
            {
                { "Rock 1",         { { 'K', "X......XX.x....." }, { 'S', BB }, { 'H', H8 }, { 'Y', "X..............." } }, 1.5f },
                { "Rock 3",         { { 'K', "X......XX.x....." }, { 'S', BB }, { 'H', H8 }, { 'O', "..............x." } } },
                { "Rock Beat",      { { 'K', "X.......X.X....." }, { 'S', BB }, { 'H', H8 } }, 2.0f },
                { "Back Beat",      { { 'K', "X.......X......." }, { 'S', BB }, { 'H', H8 }, { 'Y', "X..............." } } },
                { "Driving Ride",   { { 'K', "X.x...x.X.x...x." }, { 'S', BB }, { 'R', H8 } } },
                { "Stomp Clap",     { { 'K', "X.X.....X.X....." }, { 'C', BB } }, 0.7f },
                { "Rock 4",         { { 'K', "X......XX.x....." }, { 'S', "....X.......X.xx" }, { 'H', H8 }, { 'O', "..............x." } }, 0.7f, "rock4" },
                { "Half-time Rock", { { 'K', "X.......x......." }, { 'S', "........X......." }, { 'H', H8 } }, 0.8f, "half" },
            },
            kitFills()
        };

        libs[(size_t) S::Indie] = {
            {
                { "Be My Baby",  { { 'K', "X.....xX........" }, { 'S', "....X.......f..." }, { 'H', H8 } }, 1.5f },
                { "Motorik",     { { 'K', "X...X...X.X.X..." }, { 'S', BB }, { 'H', H8 } }, 1.5f },
                { "Dance Punk",  { { 'K', K4 }, { 'S', BB }, { 'O', OFF }, { 'H', "x...x...x...x..." } } },
                { "Surf Garage", { { 'K', "X.x.....X.x....." }, { 'S', BB }, { 'H', H16 } } },
                { "Floor Tom",   { { 'K', "X.......X......." }, { 'S', BB }, { 'T', "l.l.l.l.l.l.l.l." } } },
            },
            F { { fill ("tomRun16"), 2.0f }, { fill ("roundKit8"), 2.0f }, { fill ("snare8"), 2.0f }, { fill ("flam4"), 2.0f },
                { fill ("tom8"), 1.0f }, { fill ("poRoll10"), 1.0f } }
        };

        libs[(size_t) S::Punk] = {
            {
                { "Punk",   { { 'K', "X.......X.x....." }, { 'S', BB }, { 'H', H8 } }, 2.0f, "beat" },
                { "Punk 2", { { 'K', "X.x.....X.x....." }, { 'S', BB }, { 'H', H8 } }, 1.0f, "beat" },
                { "D-Beat", { { 'K', "X.x.....X.x....." }, { 'S', BB }, { 'Y', H8 } }, 1.0f, "dbeat" },
                { "Skank",  { { 'K', K4 }, { 'S', OFF }, { 'R', "x...x...x...x..." } }, 1.5f, "skank" },
            },
            F { { fill ("snare8"), 3.0f }, { fill ("tom8"), 2.0f }, { fill ("roundKit8"), 2.0f }, { fill ("snareRoll16"), 1.0f },
                { fill ("snare4"), 2.0f } }
        };

        libs[(size_t) S::Metal] = {
            {
                { "Doble bombo",  { { 'K', H16 }, { 'S', BB }, { 'Y', "X...x...X...x..." } }, 2.0f, "double" },
                { "Galope",       { { 'K', "X.xxX.xxX.xxX.xx" }, { 'S', BB }, { 'Y', "X...x...X...x..." } }, 1.0f, "double" },
                { "Thrash",       { { 'K', K4 }, { 'S', OFF }, { 'R', H8 } }, 1.5f, "thrash" },
                { "Blast Beat",   { { 'K', H8 }, { 'S', ".x.x.x.x.x.x.x.x" }, { 'Y', H8 } }, 0.8f, "blast" },
                { "Breakdown",    { { 'K', "X..x..X.X..x..X." }, { 'S', "........X......." }, { 'Y', "X.......X......." } }, 1.0f, "half" },
            },
            F { { fill ("tomRun16"), 2.0f }, { fill ("tom8"), 2.0f }, { fill ("kickSnare8"), 2.0f }, { fill ("snare8"), 2.0f },
                { fill ("poRoll14"), 1.0f }, { fill ("poRoll13"), 1.0f } }
        };

        libs[(size_t) S::Funk] = {
            {
                { "Funky Drummer",     { { 'K', "X.x...x...x..x.." }, { 'S', "....X..x.x.xX..x" }, { 'H', "xxxxxxx.xxxxx.xx" }, { 'O', ".......x.....x.." } }, 2.0f },
                { "Cold Sweat",        { { 'K', "X.......x.x.......x.....x.x...x." }, { 'S', "....X..x......x..x..X..x.x..X..." }, { 'H', H8 } }, 1.5f },
                { "I Got You",         { { 'K', "X.........x.......x...x...x...x." }, { 'S', BB }, { 'H', H8 } } },
                { "Funky President",   { { 'K', "X..x...x.xx....." }, { 'S', BB }, { 'H', H8 } } },
                { "Get Up",            { { 'K', "X.........x...x." }, { 'S', "....X.xx.x..x..x" }, { 'H', "x.x.x.xxx.x.x.xx" } } },
                { "Mother Popcorn",    { { 'K', "X.x.......x.......x...x...x...x." }, { 'S', "....X..x.x....x..x.xxx.x.x.xxx.x" }, { 'H', "x...x...x...x..." } } },
                { "Use Me",            { { 'K', "X...X.......X..." }, { 'S', "..x.x.xx.xx.X.xx" }, { 'H', "x.x.xxxxxxx.xxxx" } } },
                { "Express Yourself",  { { 'K', "X..x....x..x..x.X..x....x..x..x." }, { 'S', "....X..x.x.x.x.x....X..x.x.xx..." }, { 'H', H16 } } },
                { "Respect Yourself",  { { 'K', K4 }, { 'S', "....X.....x.x.......X...x.x.x..." }, { 'H', H8 } } },
                { "Papa Was Too",      { { 'K', "X......xx.x....x" }, { 'S', BB }, { 'H', "....x...x.x.x.xx" }, { 'Y', "....x..........." } } },
                { "Impeach",           { { 'K', "X......XX.....x." }, { 'S', BB }, { 'H', "x.x.x.xxx...x.x." }, { 'O', "..........x....." } } },
            },
            F { { fill ("funk16"), 3.0f }, { fill ("snare8"), 2.0f }, { fill ("kickSnare8"), 2.0f }, { fill ("poRoll9"), 1.0f },
                { fill ("poRoll11"), 1.0f }, { fill ("stop4"), 1.0f } }
        };

        // Tony Allen: bombo en 1, 1e, 3, 3e; caja en 1a, 2e, 2&, 4e, 4&.
        libs[(size_t) S::Afrobeat] = {
            {
                { "Tony Allen",     { { 'K', "XX......XX......" }, { 'S', "...x.xx......xx." }, { 'H', "x.xxx.xxx.xxx.xx" } }, 2.0f },
                { "Expensive Shit", { { 'K', "...x..x.......x." }, { 'S', "xx.x.x..xx..xx.." }, { 'H', "x.xxx.xxx.xxx.xx" } } },
            },
            F { { fill ("funk16"), 2.0f }, { fill ("snare8"), 2.0f }, { fill ("perc8"), 1.0f } }
        };

        // Swing: 's' en el "y" cae en el tercer tresillo (spang-a-lang).
        libs[(size_t) S::Jazz] = {
            {
                { "Swing",     { { 'R', "X...x.s.X...x.s." }, { 'H', "....x.......x..." }, { 'K', "g...g...g...g..." }, { 'S', "......g.......g." } }, 2.0f },
                { "Two Feel",  { { 'R', "X...x.s.X...x.s." }, { 'H', "....x.......x..." }, { 'K', "x.......x......." } } },
            },
            F { { fill ("snareTrip4"), 2.0f }, { fill ("snare4"), 1.0f }, { fill ("tom4"), 1.0f }, { fill ("flam4"), 1.0f } }
        };

        libs[(size_t) S::Blues] = {
            {
                { "Shuffle",       { { 'K', "X.......X......." }, { 'S', BB }, { 'H', "x.s.x.s.x.s.x.s." } }, 2.0f },
                { "Texas Shuffle", { { 'K', K4 }, { 'S', BB }, { 'R', "x.s.x.s.x.s.x.s." } } },
            },
            F { { fill ("snareTrip4"), 2.0f }, { fill ("snare4"), 1.0f }, { fill ("tom8"), 1.0f }, { fill ("flam4"), 1.0f } }
        };

        libs[(size_t) S::AfroTraditional] = {
            {
                { "Gahu",    { { 'K', "X...X...X...X.x." }, { 'I', "..xx..xx..xx..xx" }, { 'W', "x..x..x...x...x." } }, 1.0f, "gahu" },
                { "Shiko",   { { 'K', "X...x.x.X...x.x." }, { 'I', "..xx..xx..xx..xx" }, { 'W', "x...x.x...x.x..." } }, 1.0f, "shiko" },
                { "Bouton",  { { 'K', "X.......x.x...x." }, { 'I', "...x..x.....x..." }, { 'H', "x.xxx.x.x.x.x.x." } }, 1.0f, "bouton" },
                { "Soukous", { { 'K', "X...X...X...X.x." }, { 'I', "x..x..x.x..x..x." }, { 'W', "x..x..x..xx....." } }, 1.0f, "soukous" },
            },
            F { { fill ("perc8"), 2.0f }, { fill ("perc4"), 2.0f }, { fill ("conga16"), 1.0f } }
        };

        // Grooves tocados de la biblioteca MIDI (tools/midilib/exportar.py), con su tempo y su
        // sensacion. Solo los que tienen todas las lineas fijas del genero y, si todos los
        // grooves escritos del genero comparten al menos 3 golpes de esa linea en cada compas
        // (el kick a negras del house), tambien esos golpes: es su identidad. Con menos golpes
        // en comun (rock: kick en el 1) no es una regla del genero sino de sus grooves escritos.
        auto cellsOf = [] (const std::string& bar)
        {
            std::bitset<16> b;
            for (size_t i = 0; i < 16 && i < bar.size(); ++i)
                b[i] = bar[i] != '.' && bar[i] != '-';
            return b;
        };

        std::array<std::map<char, std::bitset<16>>, (size_t) StyleId::Count> identity;
        for (int s = 1; s < (int) StyleId::Count; ++s)
            for (const char* c = getStyle ((StyleId) s).fixed; *c != 0; ++c)
            {
                std::bitset<16> common;
                common.set();
                for (const auto& g : libs[(size_t) s].grooves)
                {
                    bool has = false;
                    for (const auto& l : g.lines)
                        if (l.instrument == *c)
                        {
                            has = true;
                            const std::string steps (l.steps);
                            for (size_t b = 0; b + 16 <= steps.size(); b += 16)
                                common &= cellsOf (steps.substr (b, 16));
                        }
                    if (! has)
                        common.reset();
                }
                identity[(size_t) s][*c] = libs[(size_t) s].grooves.empty() || common.count() < 3 ? std::bitset<16>() : common;
            }

        for (const auto& lg : libraryGrooves)
        {
            const auto id = findStyle (lg.style);
            if (id == S::None)
                continue;
            bool ok = true;
            for (const char* c = getStyle (id).fixed; *c != 0 && ok; ++c)
            {
                const GrooveLine* line = nullptr;
                for (const auto& l : lg.groove.lines)
                    if (l.instrument == *c) line = &l;
                ok = line != nullptr;
                if (! ok)
                    break;
                const auto need = identity[(size_t) id][*c];
                const std::string steps (line->steps);
                for (size_t b = 0; b + 16 <= steps.size(); b += 16)
                    ok = ok && (cellsOf (steps.substr (b, 16)) & need) == need;
            }
            if (ok)
                libs[(size_t) id].grooves.push_back (lg.groove);
        }

        return libs;
    }
}

const std::vector<FillTemplate>& allFills()
{
    return fills();
}

const StyleLibrary& getLibrary (StyleId style)
{
    static const auto libs = buildLibraries();
    return libs[(size_t) juce::jlimit (0, (int) StyleId::Count - 1, (int) style)];
}

} // namespace bs
