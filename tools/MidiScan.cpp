// Escanea una biblioteca de archivos MIDI de bateria (por ejemplo la carpeta MIDI de
// EZdrummer) y escribe un indice con lo que hay en cada archivo: formato, pistas,
// resolucion, tempo y compas (de los eventos del archivo), duracion, notas, canales,
// velocidades, cuanto cae en la rejilla y una huella del contenido para encontrar
// duplicados. Tambien un histograma de notas por biblioteca (primer nivel de carpetas)
// para deducir su mapa de bateria. No modifica nada de la biblioteca.
//
//   BeatShufflerMidiScan <carpeta MIDI> <indice.tsv> [notas.tsv]

#include <juce_audio_basics/juce_audio_basics.h>
#include <iostream>
#include <map>

namespace
{
    struct Summary
    {
        int files = 0, ok = 0, empty = 0;
        std::map<int, juce::int64> notes;      // nota -> golpes
        std::map<int, juce::int64> channels;   // canal (1..16) -> golpes
    };

    juce::String clean (const juce::String& s)
    {
        return s.replaceCharacters ("\t\r\n", "   ");
    }
}

int main (int argc, char** argv)
{
    if (argc < 3)
    {
        std::cout << "Uso: BeatShufflerMidiScan <carpeta MIDI> <indice.tsv> [notas.tsv]\n";
        return 1;
    }

    const juce::File root (juce::String::fromUTF8 (argv[1]));
    const juce::File out (juce::String::fromUTF8 (argv[2]));
    const juce::File notesOut = argc > 3 ? juce::File (juce::String::fromUTF8 (argv[3])) : out.getSiblingFile ("notas.tsv");

    juce::FileOutputStream index (out);
    if (! index.openedOk() || ! index.setPosition (0) || ! index.truncate().wasOk())
    {
        std::cout << "No se puede escribir " << out.getFullPathName() << "\n";
        return 1;
    }
    index << "ruta\tbiblioteca\tbytes\tformato\tpistas\ttpq\ttempo\tcambiosTempo\tcompas\tcambiosCompas\tnegras\tnotas\tnotasDistintas\tcanales\t"
             "velMin\tvelMax\tvelDistintas\tenSemicorchea\tenTresillo\thuella\n";

    std::map<juce::String, Summary> byLibrary;
    int total = 0;

    for (const auto& entry : juce::RangedDirectoryIterator (root, true, "*.mid;*.midi", juce::File::findFiles))
    {
        const auto file = entry.getFile();
        const auto rel = file.getRelativePathFrom (root).replaceCharacter ('\\', '/');
        const auto library = rel.upToFirstOccurrenceOf ("/", false, false);
        auto& sum = byLibrary[library];
        ++sum.files;
        if (++total % 10000 == 0)
            std::cout << "  " << total << " archivos...\n";

        juce::FileInputStream in (file);
        juce::MidiFile midi;
        int format = 0;
        if (! in.openedOk() || ! midi.readFrom (in, true, &format))
        {
            index << clean (rel) << "\t" << clean (library) << "\t" << (juce::int64) file.getSize() << "\terror\n";
            continue;
        }
        ++sum.ok;

        const int tpq = midi.getTimeFormat() > 0 ? midi.getTimeFormat() : 0;
        double tempo = 0.0, firstSig = 0.0;
        int tempoChanges = 0, sigChanges = 0, sigNum = 0, sigDen = 0;
        double lastTick = 0.0;
        int notes = 0, velMin = 128, velMax = 0, onGrid = 0, onTriplet = 0;
        std::set<int> distinctNotes, distinctVel;
        int channelMask = 0;
        std::vector<std::pair<juce::int64, int>> content;   // (tick en 1/96 de negra, nota)

        for (int t = 0; t < midi.getNumTracks(); ++t)
            for (const auto* e : *midi.getTrack (t))
            {
                const auto& m = e->message;
                lastTick = juce::jmax (lastTick, m.getTimeStamp());
                if (m.isTempoMetaEvent())
                {
                    const double bpm = 60.0 / juce::jmax (1.0e-6, m.getTempoSecondsPerQuarterNote());
                    if (tempo <= 0.0) tempo = bpm;
                    else if (std::abs (bpm - tempo) > 0.01) ++tempoChanges;
                }
                else if (m.isTimeSignatureMetaEvent())
                {
                    int n = 0, d = 0;
                    m.getTimeSignatureInfo (n, d);
                    if (sigNum == 0) { sigNum = n; sigDen = d; firstSig = m.getTimeStamp(); }
                    else if (n != sigNum || d != sigDen) ++sigChanges;
                }
                else if (m.isNoteOn() && m.getVelocity() > 0)
                {
                    ++notes;
                    const int note = m.getNoteNumber();
                    distinctNotes.insert (note);
                    distinctVel.insert (m.getVelocity());
                    velMin = juce::jmin (velMin, (int) m.getVelocity());
                    velMax = juce::jmax (velMax, (int) m.getVelocity());
                    channelMask |= 1 << (m.getChannel() - 1);
                    ++sum.notes[note];
                    ++sum.channels[m.getChannel()];
                    if (tpq > 0)
                    {
                        const double q = m.getTimeStamp() / tpq;
                        const double s16 = q * 4.0, t8 = q * 6.0;
                        onGrid += std::abs (s16 - std::round (s16)) < 0.08 ? 1 : 0;      // a menos de ~1/50 de negra
                        onTriplet += std::abs (t8 - std::round (t8)) < 0.12 ? 1 : 0;
                        content.push_back ({ (juce::int64) std::llround (q * 96.0), note });
                    }
                }
            }
        juce::ignoreUnused (firstSig);

        if (notes == 0)
            ++sum.empty;

        // Huella del contenido: las notas y su sitio (a 1/96 de negra), desde la primera.
        std::sort (content.begin(), content.end());
        juce::int64 hash = 1469598103934665603LL;
        const auto origin = content.empty() ? 0 : content.front().first;
        for (const auto& [tick, note] : content)
        {
            hash = (hash ^ (tick - origin)) * 1099511628211LL;
            hash = (hash ^ note) * 1099511628211LL;
        }

        juce::String chans;
        for (int c = 0; c < 16; ++c)
            if ((channelMask >> c) & 1) chans << (chans.isEmpty() ? "" : ",") << (c + 1);

        index << clean (rel) << "\t" << clean (library) << "\t" << (juce::int64) file.getSize() << "\t" << format << "\t" << midi.getNumTracks() << "\t" << tpq << "\t"
              << juce::String (tempo, 2) << "\t" << tempoChanges << "\t" << (sigNum > 0 ? juce::String (sigNum) + "/" + juce::String (sigDen) : juce::String ("-")) << "\t" << sigChanges << "\t"
              << juce::String (tpq > 0 ? lastTick / tpq : 0.0, 3) << "\t" << notes << "\t" << (int) distinctNotes.size() << "\t" << (chans.isEmpty() ? juce::String ("-") : chans) << "\t"
              << (notes > 0 ? velMin : 0) << "\t" << velMax << "\t" << (int) distinctVel.size() << "\t"
              << juce::String (notes > 0 ? (double) onGrid / notes : 0.0, 3) << "\t" << juce::String (notes > 0 ? (double) onTriplet / notes : 0.0, 3) << "\t"
              << juce::String::toHexString (hash) << "\n";
    }

    // Histograma de notas y canales por biblioteca.
    juce::FileOutputStream nh (notesOut);
    if (nh.openedOk() && nh.setPosition (0) && nh.truncate().wasOk())
    {
        nh << "biblioteca\tarchivos\tleidos\tvacios\tcanales\tnotas (nota:golpes, de mas a menos)\n";
        for (const auto& [lib, s] : byLibrary)
        {
            std::vector<std::pair<juce::int64, int>> sorted;
            for (const auto& [n, c] : s.notes) sorted.push_back ({ c, n });
            std::sort (sorted.rbegin(), sorted.rend());
            juce::String notesText, chText;
            for (const auto& [c, n] : sorted) notesText << n << ":" << c << " ";
            for (const auto& [ch, c] : s.channels) chText << ch << ":" << c << " ";
            nh << clean (lib) << "\t" << s.files << "\t" << s.ok << "\t" << s.empty << "\t" << chText.trim() << "\t" << notesText.trim() << "\n";
        }
    }

    int ok = 0, files = 0;
    for (const auto& [lib, s] : byLibrary) { ok += s.ok; files += s.files; }
    std::cout << "MIDI: " << files << " archivos, " << ok << " leidos, " << (files - ok) << " con error, " << (int) byLibrary.size() << " bibliotecas\n";
    return 0;
}
