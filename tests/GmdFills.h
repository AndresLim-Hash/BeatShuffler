#pragma once

// Lector de los fills del Groove MIDI Dataset (Gillick et al., 2019; Google LLC,
// CC BY 4.0): fills reales tocados por bateristas en una bateria electronica Roland
// TD-11. Lo usan tools/FillCorpus.cpp (biblioteca de motivos del plugin) y
// tests/Audit.cpp (comparar los fills del dado con fills reales que no vio).

#include <juce_audio_basics/juce_audio_basics.h>
#include <map>
#include <vector>

namespace gmd
{
    /** Un golpe de un fill: posicion en 1/24 de negra dentro de su compas (0..95: caben
        fusas, tresillos de corchea y de semicorchea), linea (K S I T H O R Y), tono de
        tom (h m l), nivel (0 fantasma, 1 normal, 2 acento) y adelanto o retraso real
        en centesimas de 1/24 de negra. */
    struct Hit
    {
        int pos = 0;
        char line = 'S';
        char pitch = 0;
        int level = 1;
        int micro = 0;
    };

    struct Fill
    {
        juce::String style, family, split, file;
        double bpm = 120.0;
        std::vector<Hit> hits;      // ordenados por posicion
        bool landing = false;       // toca algo justo en el 1 siguiente (fuera del compas)
    };

    /** Linea de cada nota (mapa del dataset: el Roland usa algunas notas distintas al GM). */
    inline bool lineOf (int note, char& line, char& pitch)
    {
        pitch = 0;
        switch (note)
        {
            case 36: line = 'K'; return true;
            case 38: case 40: line = 'S'; return true;
            case 37: line = 'I'; return true;                              // aro / cross-stick
            case 48: case 50: line = 'T'; pitch = 'h'; return true;
            case 45: case 47: line = 'T'; pitch = 'm'; return true;
            case 43: case 58: line = 'T'; pitch = 'l'; return true;
            case 42: case 22: line = 'H'; return true;
            case 44: line = 'H'; return true;                              // pedal del hat
            case 46: case 26: line = 'O'; return true;
            case 49: case 55: case 57: case 52: line = 'Y'; return true;
            case 51: case 59: case 53: line = 'R'; return true;
            default: return false;
        }
    }

    /** Familia de estilo para comparar (los subestilos del dataset se agrupan). */
    inline juce::String familyOf (const juce::String& style)
    {
        const auto top = style.upToFirstOccurrenceOf ("/", false, false);
        if (style == "funk/rock") return "rock";
        if (top == "neworleans") return "funk";
        if (top == "afrocuban") return "latin";
        if (top == "pop") return "soul";
        return top;
    }

    inline std::vector<Fill> load (const juce::File& root)
    {
        std::vector<Fill> fills;
        juce::StringArray lines;
        root.getChildFile ("info.csv").readLines (lines);
        if (lines.isEmpty())
            return fills;

        const auto header = juce::StringArray::fromTokens (lines[0], ",", "\"");
        const int cStyle = header.indexOf ("style"), cBpm = header.indexOf ("bpm"), cType = header.indexOf ("beat_type"),
                  cMidi = header.indexOf ("midi_filename"), cSplit = header.indexOf ("split"), cSig = header.indexOf ("time_signature");

        for (int i = 1; i < lines.size(); ++i)
        {
            const auto p = juce::StringArray::fromTokens (lines[i], ",", "\"");
            if (p.size() <= std::max ({ cStyle, cBpm, cType, cMidi, cSplit, cSig }) || p[cType] != "fill" || p[cSig] != "4-4")
                continue;

            juce::FileInputStream in (root.getChildFile (p[cMidi]));
            juce::MidiFile midi;
            if (! in.openedOk() || ! midi.readFrom (in))
                continue;
            const double tpq = midi.getTimeFormat() > 0 ? (double) midi.getTimeFormat() : 480.0;

            struct Note { double q; int pitch, vel; };
            std::vector<Note> notes;
            for (int t = 0; t < midi.getNumTracks(); ++t)
                for (const auto* e : *midi.getTrack (t))
                    if (e->message.isNoteOn() && e->message.getVelocity() > 0)
                        notes.push_back ({ e->message.getTimeStamp() / tpq, e->message.getNoteNumber(), e->message.getVelocity() });
            if (notes.empty())
                continue;
            std::sort (notes.begin(), notes.end(), [] (const Note& a, const Note& b) { return a.q < b.q; });

            // El fill es el ultimo compas; lo que cae justo en el 1 siguiente es la llegada.
            const double last = notes.back().q;
            const double end = 4.0 * std::ceil ((last - 0.15) / 4.0);
            const double start = end - 4.0;

            Fill f;
            f.style = p[cStyle];
            f.family = familyOf (f.style);
            f.split = p[cSplit];
            f.file = p[cMidi];
            f.bpm = p[cBpm].getDoubleValue();

            int maxVel = 1;
            for (const auto& n : notes)
                if (n.q >= start - 0.3 && n.q < end - 0.15) maxVel = juce::jmax (maxVel, n.vel);

            for (const auto& n : notes)
            {
                char line, pitch;
                if (! lineOf (n.pitch, line, pitch))
                    continue;
                if (n.q >= end - 0.15)
                {
                    f.landing = f.landing || line == 'Y' || line == 'K';
                    continue;
                }
                if (n.q < start - 0.3)
                    continue;   // antes del compas del fill (pocos: anacrusas largas)

                const double x = (n.q - start) * 24.0;
                const int pos = juce::jlimit (0, 95, (int) std::lround (x));
                Hit h;
                h.pos = pos;
                h.line = line;
                h.pitch = pitch;
                h.level = n.vel >= juce::jmax (100, (int) (0.85 * maxVel)) ? 2 : n.vel < juce::jmin (50, (int) (0.45 * maxVel)) ? 0 : 1;
                if (n.pitch == 44) h.level = 0;   // pedal del hat: muy suave
                h.micro = juce::jlimit (-50, 50, (int) std::lround ((x - pos) * 100.0));
                // El mismo instrumento dos veces en la misma casilla (doble disparo): se queda uno.
                bool dup = false;
                for (auto& o : f.hits)
                    if (o.pos == h.pos && o.line == h.line && o.pitch == h.pitch) { o.level = juce::jmax (o.level, h.level); dup = true; }
                if (! dup)
                    f.hits.push_back (h);
            }

            if (f.hits.size() >= 3)
                fills.push_back (std::move (f));
        }
        return fills;
    }
}
