#pragma once

#include "model/DrumTypes.h"

namespace bs
{

/** Papel ritmico de cada sonido (varios tipos comparten papel). */
enum class Role : int
{
    Kick,       // Kick
    Back,       // Snare, Clap, Rimshot: el backbeat
    HatClosed,  // Closed Hat, Shaker: el pulso
    HatOpen,    // Open Hat
    Cymbal,     // Ride, Crash
    Tom,        // Tom
    Perc,       // Cowbell, Conga, Bongo, Perc
    Count
};

constexpr int numRoles = (int) Role::Count;

Role getRole (DrumClass c);

/** Generos del dado. None = sin genero: varia lo grabado sin imponer ninguno. */
enum class StyleId : int
{
    None,

    // Electronica
    House, DeepHouse, Techno, Trance, Hardstyle, Disco, Electro, MiamiBass, UKGarage, Dubstep,
    DnB, Jungle, Breakbeat, Footwork, JerseyClub, Synthwave, Amapiano, AfroHouse, Gqom,

    // Hip hop y urbano
    HipHop, Trap, UKDrill, Phonk, Reggaeton, Dembow, BrazilianFunk, Dancehall, Reggae, Afrobeats, Soca,

    // Latino
    Salsa, ChaChaCha, Bolero, Merengue, Bachata, Cumbia, BossaNova, Samba, NeoMambo,

    // Rock, pop, funk y otros
    Pop, Rock, Indie, Punk, Metal, Funk, Afrobeat, Jazz, Blues, AfroTraditional,

    Count
};

/**
    Caracter de cada genero.

    Las lineas de un groove (ver GrooveLibrary.h) tienen tres grados de rigor:
      fijas  - en cada compas suenan exactamente como en el groove (la identidad
               del genero: el kick a negras del house, la clave de la salsa...).
      nucleo - sus golpes estan siempre; se pueden anadir notas fantasma o flams.
      libres - adornos: se pueden cambiar por los de otro groove del genero.
    'keep' son las lineas que siguen sonando durante los fills (salvo que el fill
    toque esa misma linea): el kick del house, la clave, la guira...
*/
struct Style
{
    const char* key;          // identificador estable (se guarda en el proyecto)
    const char* name;
    const char* category;
    bool approx;              // patrones construidos con fuentes parciales
    const char* fixed;
    const char* core;
    const char* keep;
    float ghostProb;          // notas fantasma en las lineas de nucleo
    float rollProb;           // rolls de hats
    float flamProb;           // flams en el backbeat
    bool crashAfterFill;      // crash al empezar la frase despues de un fill
    int bpmLow, bpmHigh;
    const char* source;
};

const Style& getStyle (StyleId id);

/** Nombre para mostrar ("Bachata (aprox.)"). */
juce::String getStyleName (StyleId id);

/** Busca por key; devuelve None si no existe. */
StyleId findStyle (const juce::String& key);

/** Para proyectos guardados con versiones anteriores (enum de 16 estilos). */
StyleId styleFromLegacyIndex (int index);

inline bool isGenre (StyleId s) noexcept   { return s != StyleId::None; }

/** Motivo por el que un genero esta pendiente de investigacion (no se ofrece en el menu;
    un proyecto que ya lo usa sigue funcionando), o nullptr si esta activo. Criterio
    (docs/GENEROS_ESPECIFICACION.md): patrones aproximados, sin grooves de la biblioteca MIDI
    y sin fills reales. */
const char* getPendingReason (StyleId id);

} // namespace bs
