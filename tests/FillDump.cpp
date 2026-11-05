// Saca los fills del generador sobre un loop real para poder leerlos: rejilla de semicorcheas del
// compas anterior y del compas del fill, de donde sale cada fill y medidas de lo que le pasa.
//
// Uso: BeatShufflerFillDump <loop.wav> [--tiradas N] [--muestras N] [--genero key] [--largo 1|2|4]
//      [--intensidad 0.6] [--separacion fast|hq]

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/AudioFileLoader.h"
#include "dsp/DrumAnalyzer.h"
#include "dsp/AddedKit.h"
#include "gen/PatternGenerator.h"
#include "model/Pattern.h"
#include <iostream>
#include <map>
#include <sstream>

using namespace bs;

namespace
{
    char lineOf (DrumClass c)
    {
        switch (c)
        {
            case DrumClass::Kick:      return 'K';
            case DrumClass::Snare:     return 'S';
            case DrumClass::ClosedHat: return 'H';
            case DrumClass::OpenHat:   return 'O';
            case DrumClass::Tom:       return 'T';
            case DrumClass::Ride:      return 'R';
            case DrumClass::Crash:     return 'Y';
            default:                   return 'P';
        }
    }

    /** Una fila por instrumento: X fuerte, x normal, o fantasma; ~ fuera de la semicorchea. */
    void printGrid (const Session& s, const Pattern& p, double from, double to)
    {
        const int cells = (int) std::llround ((to - from) * 4.0);
        std::map<char, std::string> rows;
        for (const char c : { 'Y', 'R', 'O', 'H', 'T', 'P', 'S', 'K' })
            rows[c] = std::string ((size_t) cells, '.');

        for (const auto& h : p.hits)
        {
            if (h.ppq < from - 1.0e-6 || h.ppq >= to - 1.0e-6)
                continue;
            const double at = (h.ppq - from) * 4.0;
            const int cell = juce::jlimit (0, cells - 1, (int) std::llround (at));
            const bool off = std::abs (at - cell) > 0.12;
            auto& row = rows[lineOf (s.slices[(size_t) h.sliceIndex].cls)];
            row[(size_t) cell] = off ? '~' : h.gain >= 0.9f ? 'X' : h.gain >= 0.5f ? 'x' : 'o';
        }

        std::string ruler;
        for (int i = 0; i < cells; ++i)
            ruler += i % 4 == 0 ? (char) ('1' + (i / 4) % 9) : ' ';
        std::cout << "      " << ruler << "\n";
        for (const char c : { 'Y', 'R', 'O', 'H', 'T', 'P', 'S', 'K' })
            if (rows[c].find_first_not_of ('.') != std::string::npos)
                std::cout << "    " << c << " " << rows[c] << "\n";
    }

    struct Stats
    {
        int fills = 0, real = 0, library = 0, built = 0, written = 0, none = 0;
        double notes = 0, played = 0, dropped = 0, realFills = 0;
        double hits = 0, emptyBeats = 0, longestGap = 0, kickOnly = 0;
        int startsLate = 0, endsEmpty = 0, tooThin = 0;
        std::map<juce::String, int> names;
        std::vector<double> offGrid;     // ms hasta la semicorchea o el tresillo mas cercano
    };
}

int main (int argc, char* argv[])
{
    if (argc < 2)
    {
        std::cout << "Uso: BeatShufflerFillDump <loop.wav> [--tiradas N] [--muestras N] [--genero key] [--largo 1|2|4] [--intensidad 0.6] [--separacion fast|hq]\n";
        return 1;
    }


    int rolls = 100, samples = 2, length = 2;
    float intensity = 0.6f;
    bool withToms = true;
    juce::String onlyGenre, mode ("fast");
    for (int i = 2; i + 1 < argc; i += 2)
    {
        const juce::String k (argv[i]), v (argv[i + 1]);
        if (k == "--tiradas") rolls = v.getIntValue();
        else if (k == "--muestras") samples = v.getIntValue();
        else if (k == "--genero") onlyGenre = v;
        else if (k == "--largo") length = v.getIntValue();
        else if (k == "--intensidad") intensity = v.getFloatValue();
        else if (k == "--separacion") mode = v;
        else if (k == "--toms") withToms = v.getIntValue() != 0;
    }

    const juce::File file (argv[1]);
    Session session;
    juce::String source;
    const AudioFileLoader::Context context { 120.0, 44100.0, 4, 4 };
    if (const auto error = AudioFileLoader::load (file, context, session.recording, source); error.isNotEmpty())
    {
        std::cout << error << "\n";
        return 1;
    }

    AnalysisOptions options;
    options.separation = mode == "hq" ? SeparationMode::HQ : SeparationMode::Fast;
    auto result = DrumAnalyzer::analyze (session.recording, options);
    session.slices = result.slices;
    session.recording.layers = result.layers;
    session.pattern = PatternOps::makeOriginal (session.recording, session.slices);
    if (withToms)
        AddedKit::attach (session, TomSource::Made, PercSource::Made);

    std::map<char, int> kit;
    for (const auto& s : session.slices)
        ++kit[lineOf (s.cls)];
    std::cout << file.getFileName() << ": " << session.recording.bars << " compases a " << session.recording.bpm << " BPM, golpes:";
    for (const auto& [c, n] : kit)
        std::cout << " " << c << "=" << n;
    std::cout << "\n\nOriginal:\n";
    printGrid (session, session.pattern, 0.0, session.recording.lengthInQuarters());

    const double end = session.recording.lengthInQuarters();
    const double barStart = end - session.recording.quartersPerBar();

    std::cout << "\n| Genero | Reales | Construidos | Escritos | Sin fill | Notas sin instrumento | Golpes por tiempo | Tiempos vacios | Hueco mayor (negras) | No empieza en la zona | Acaba sin golpe | Casi vacios | Fuera de rejilla (ms, mediana) | Mas de 15 ms |\n|---|---|---|---|---|---|---|---|---|---|---|---|---|---|\n";

    juce::String samplesText;
    for (int id = 0; id < (int) StyleId::Count; ++id)
    {
        const auto style = (StyleId) id;
        if (getPendingReason (style) != nullptr)
            continue;
        if (onlyGenre.isNotEmpty() && juce::String (getStyle (style).key) != onlyGenre)
            continue;

        GeneratorSettings g;
        g.style = style;
        g.mode = GenMode::Fill;
        g.intensity = intensity;
        g.fillLength = length == 1 ? FillLength::OneBeat : length == 2 ? FillLength::TwoBeats : FillLength::OneBar;

        Stats st;
        for (int r = 0; r < rolls; ++r)
        {
            GenerationReport report;
            const auto seed = (juce::uint32) (1000 + r * 7919);
            const auto out = PatternGenerator::generate (session, session.pattern, g, 0.0, 0.0, seed, &report);
            const auto zone = PatternGenerator::getTargetZone (session, g, 0.0, 0.0);
            ++st.fills;

            if (report.fills.empty())
            {
                ++st.none;
                continue;
            }

            const auto& f = report.fills.back();
            const bool real = f.name.startsWith ("fill real");
            const bool built = ! real && f.name.startsWith ("fill:");
            st.real += real ? 1 : 0;
            st.built += built ? 1 : 0;
            st.written += ! real && ! built ? 1 : 0;
            ++st.names[real ? juce::String ("real") : f.name];

            if (real)
            {
                st.notes += f.notes;
                st.played += f.played;
                st.dropped += f.dropped;
                st.realFills += 1;
            }

            // Lo que suena en la zona
            std::vector<double> at;
            for (const auto& h : out.hits)
                if (h.ppq >= zone.getStart() - 1.0e-6 && h.ppq < zone.getEnd() - 1.0e-6)
                    at.push_back (h.ppq);
            std::sort (at.begin(), at.end());

            const double msPerQuarter = 60000.0 / session.recording.bpm;
            for (double q : at)
            {
                const double x16 = std::abs (q * 4.0 - std::round (q * 4.0)) / 4.0;
                const double x3 = std::abs (q * 3.0 - std::round (q * 3.0)) / 3.0;
                st.offGrid.push_back (juce::jmin (x16, x3) * msPerQuarter);
            }

            const double beats = zone.getLength();
            st.hits += (double) at.size() / beats;
            int empty = 0;
            for (double b = zone.getStart(); b < zone.getEnd() - 1.0e-6; b += 1.0)
                empty += std::none_of (at.begin(), at.end(), [&] (double q) { return q >= b - 0.02 && q < b + 0.98; }) ? 1 : 0;
            st.emptyBeats += empty;

            double gap = 0.0, last = zone.getStart();
            for (double q : at)
            {
                gap = juce::jmax (gap, q - last);
                last = q;
            }
            gap = juce::jmax (gap, zone.getEnd() - last);
            st.longestGap += gap;
            st.startsLate += at.empty() || at.front() > zone.getStart() + 0.27 ? 1 : 0;
            st.endsEmpty += at.empty() || at.back() < zone.getEnd() - 0.52 ? 1 : 0;
            st.tooThin += (double) at.size() / beats < 1.0 ? 1 : 0;

            if (r < samples)
            {
                std::cout.flush();
                samplesText << "\n### " << getStyle (style).key << " tirada " << r << ": " << f.name
                            << " (notas " << f.notes << ", suenan " << f.played << ", sin instrumento " << f.dropped << ", siguen " << f.keptLines << ")\n";
                std::streambuf* old = std::cout.rdbuf();
                std::ostringstream text;
                std::cout.rdbuf (text.rdbuf());
                printGrid (session, out, barStart - session.recording.quartersPerBar() < 0.0 ? barStart : barStart - session.recording.quartersPerBar(), end);
                std::cout.rdbuf (old);
                samplesText << text.str();
            }
        }

        const double n = juce::jmax (1, st.fills - st.none);
        std::cout << "| " << getStyle (style).key << " | " << st.real << " | " << st.built << " | " << st.written << " | " << st.none
                  << " | " << juce::String (st.notes > 0 ? 100.0 * st.dropped / st.notes : 0.0, 1) << " %"
                  << " | " << juce::String (st.hits / n, 1)
                  << " | " << juce::String (st.emptyBeats / n, 2)
                  << " | " << juce::String (st.longestGap / n, 2)
                  << " | " << juce::String (100.0 * st.startsLate / n, 0) << " %"
                  << " | " << juce::String (100.0 * st.endsEmpty / n, 0) << " %"
                  << " | " << juce::String (100.0 * st.tooThin / n, 0) << " %";
        std::sort (st.offGrid.begin(), st.offGrid.end());
        const auto over = std::count_if (st.offGrid.begin(), st.offGrid.end(), [] (double v) { return v > 15.0; });
        std::cout << " | " << juce::String (st.offGrid.empty() ? 0.0 : st.offGrid[st.offGrid.size() / 2], 1)
                  << " | " << juce::String (100.0 * (double) over / juce::jmax<size_t> (1, st.offGrid.size()), 0) << " % |" << std::endl;
    }

    std::cout << samplesText;
    return 0;
}
