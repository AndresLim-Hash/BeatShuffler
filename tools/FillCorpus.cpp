// Convierte los fills de entrenamiento del Groove MIDI Dataset (Gillick et al., 2019;
// Google LLC, CC BY 4.0) en la biblioteca de motivos del plugin y saca estadisticas de
// como son los fills de cada estilo.
//
// Uso: BeatShufflerFillCorpus <carpeta groove> <Source/gen/FillMotifs.inc> [docs/FILLS_DATOS.md]
//
// Solo usa la parte de entrenamiento: las partes de prueba y validacion quedan para
// comparar (tests/Audit.cpp, seccion "fills") con fills reales que el plugin no tiene.

#include "../tests/GmdFills.h"
#include <iostream>
#include <set>

namespace
{
    /** Las mismas familias que la auditoria (las que no se distinguen se juntan). */
    juce::String coarse (const juce::String& f)
    {
        if (f == "punk" || f == "country") return "rock";
        if (f == "soul" || f == "gospel") return "funk";
        return f;
    }

    struct Stats
    {
        int fills = 0, hits = 0, triplets = 0, fusas = 0, ghosts = 0, accents = 0, landing = 0, snareRolls = 0, withToms = 0, startsOnOne = 0;
        int tomPairs = 0, tomDown = 0;
        std::array<int, 4> perBeat {};
        std::map<char, int> lines;
        double bpm = 0;
    };
}

int main (int argc, char** argv)
{
    if (argc < 3)
    {
        std::cout << "Uso: BeatShufflerFillCorpus <carpeta groove> <FillMotifs.inc> [estadisticas.md]\n";
        return 1;
    }

    const auto fills = gmd::load (juce::File (argv[1]));
    std::map<juce::String, Stats> stats;
    juce::String inc;
    inc << "// Generado por tools/FillCorpus.cpp a partir de la parte de entrenamiento del\n"
        << "// Groove MIDI Dataset (Gillick, Roberts, Engel, Eck y Bamman, 2019; Google LLC,\n"
        << "// licencia CC BY 4.0, https://magenta.tensorflow.org/datasets/groove).\n"
        << "// Cada golpe: { posicion en 1/24 de negra (0-95), linea, tono de tom, nivel, micro }.\n\n";

    juce::String hitsText, motifsText;
    int first = 0, count = 0;
    for (const auto& f : fills)
    {
        auto& st = stats[coarse (f.family)];
        ++st.fills;
        st.bpm += f.bpm;
        st.landing += f.landing ? 1 : 0;
        bool toms = false, onOne = false;
        int snare = 0, run = 0, bestRun = 0, last = -100;
        char prevTom = 0;
        for (const auto& h : f.hits)
        {
            ++st.hits;
            ++st.lines[h.line];
            st.perBeat[(size_t) juce::jlimit (0, 3, h.pos / 24)]++;
            st.triplets += (h.pos % 6 != 0 && h.pos % 4 == 0) ? 1 : 0;
            st.fusas += (h.pos % 6 != 0 && h.pos % 3 == 0) ? 1 : 0;
            st.ghosts += h.level == 0 ? 1 : 0;
            st.accents += h.level == 2 ? 1 : 0;
            toms = toms || h.line == 'T';
            onOne = onOne || h.pos < 3;
            if (h.line == 'S') { ++snare; run = h.pos - last <= 6 ? run + 1 : 1; bestRun = juce::jmax (bestRun, run); last = h.pos; }
            if (h.line == 'T' && h.pitch != 0)
            {
                if (prevTom != 0) { ++st.tomPairs; st.tomDown += (h.pitch == prevTom || prevTom == 'h' || (prevTom == 'm' && h.pitch == 'l')) ? 1 : 0; }
                prevTom = h.pitch;
            }
        }
        st.withToms += toms ? 1 : 0;
        st.startsOnOne += onOne ? 1 : 0;
        st.snareRolls += (f.hits.size() >= 6 && snare >= 0.7 * (double) f.hits.size() && bestRun >= 6) ? 1 : 0;

        if (f.split != "train")
            continue;

        for (const auto& h : f.hits)
            hitsText << "    { " << h.pos << ", '" << juce::String::charToString (h.line) << "', " << (h.pitch != 0 ? "'" + juce::String::charToString (h.pitch) + "'" : juce::String ("0"))
                     << ", " << h.level << ", " << h.micro << " },\n";
        motifsText << "    { \"" << coarse (f.family) << "\", \"" << f.style << "\", " << juce::String (f.bpm, 1) << "f, " << (f.landing ? "true" : "false")
                   << ", " << first << ", " << (int) f.hits.size() << " },\n";
        first += (int) f.hits.size();
        ++count;
    }

    inc << "static const FillMotifHit motifHits[] = {\n" << hitsText << "};\n\n"
        << "static const FillMotif motifs[] = {\n" << motifsText << "};\n";
    juce::File (argv[2]).replaceWithText (inc);
    std::cout << count << " motivos de entrenamiento escritos en " << argv[2] << "\n";

    juce::String md;
    md << "# Como son los fills reales de cada estilo\n\nDatos: Groove MIDI Dataset, " << (int) fills.size()
       << " fills de un compas en 4/4 tocados por bateristas profesionales (todas las partes). Generado por `tools/FillCorpus.cpp`.\n\n"
       << "| Familia | Fills | BPM medio | Golpes por fill | Golpes por tiempo (1/2/3/4) | Caja | Toms | Kick | Hats | Platos | Con toms | Tresillos | Fusas | Fantasmas | Acentos | Toms bajando | Redoble de caja | Empieza en el 1 |\n"
       << "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|\n";
    auto pct = [] (double a, double b) { return juce::String (juce::roundToInt (100.0 * a / juce::jmax (1.0, b))) + " %"; };
    auto dec = [] (double v) { return juce::String (v, 1); };
    for (const auto& [fam, st] : stats)
    {
        const double n = juce::jmax (1, st.fills), h = juce::jmax (1, st.hits);
        auto share = [&] (std::initializer_list<char> ls)
        {
            int c = 0;
            for (char l : ls) { const auto it = st.lines.find (l); c += it != st.lines.end() ? it->second : 0; }
            return pct (c, h);
        };
        md << "| " << fam << " | " << st.fills << " | " << juce::roundToInt (st.bpm / n) << " | " << dec (st.hits / n) << " | "
           << dec (st.perBeat[0] / n) << " / " << dec (st.perBeat[1] / n) << " / " << dec (st.perBeat[2] / n) << " / " << dec (st.perBeat[3] / n)
           << " | " << share ({ 'S', 'I' }) << " | " << share ({ 'T' }) << " | " << share ({ 'K' }) << " | " << share ({ 'H', 'O' }) << " | " << share ({ 'R', 'Y' })
           << " | " << pct (st.withToms, n) << " | " << pct (st.triplets, h) << " | " << pct (st.fusas, h) << " | " << pct (st.ghosts, h) << " | " << pct (st.accents, h)
           << " | " << (st.tomPairs > 0 ? pct (st.tomDown, st.tomPairs) : juce::String ("-")) << " | " << pct (st.snareRolls, n) << " | " << pct (st.startsOnOne, n) << " |\n";
    }
    if (argc > 3)
        juce::File (argv[3]).replaceWithText (md);
    std::cout << md;
    return 0;
}
