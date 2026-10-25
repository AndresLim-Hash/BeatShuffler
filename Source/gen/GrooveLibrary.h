#pragma once

#include "gen/Styles.h"
#include <vector>

namespace bs
{

/**
    Biblioteca de ritmos: para cada genero, sus grooves reconocibles y sus fills.
    Cada linea son semicorcheas: 16 (un compas de 4/4), 32 (dos compases) o 64
    (cuatro). Las lineas de 2 o 4 compases se alinean con el compas 1 del loop.

        X acento   x normal   g nota fantasma   . silencio
        r redoble de dos fusas         f flam (nota de adorno + golpe)
        t tresillo de semicorchea: tres golpes en esta casilla y la siguiente
          (la siguiente se marca con '-')
        s corchea de swing: en el "y" del tiempo cae en el tercer tresillo
        h m l   tom/conga aguda, media o grave (H M L con acento)

    Instrumentos de cada linea:
        K kick   S caja   C palmas   I rimshot / aro / llamador   V clave
        H hat cerrado   Z shaker / guira / maracas / guacharaca   O hat abierto
        R ride   Y crash   T toms / timbales   P congas / tambora / log drum
        B bongo   W cencerro / campana   A cascara (casco del timbal)

    Salsa, son y bossa nova se escriben como en Pocket Operations: un compas de
    16 = dos compases de corcheas (la clave entera cabe en un compas).
*/
struct GrooveLine
{
    char instrument;
    const char* steps;
};

/** Donde caen de verdad los golpes de un groove tocado (de la biblioteca MIDI): las casillas
    dicen la semicorchea, la sensacion el desplazamiento real. Por defecto no cambia nada. */
struct GrooveFeel
{
    float swing8 = 0.0f;     // > 0: la corchea a contratiempo cae aqui (en negras: 0,5 recta, 0,667 tresillo)
    float swing16 = 0.0f;    // retraso de las semicorcheas impares, en negras
    const char* lag = "";    // adelanto o retraso medio de cada linea, en milesimas de negra: "S+12 H-4"
};

struct GrooveTemplate
{
    const char* name;
    std::vector<GrooveLine> lines;
    float weight = 1.0f;
    const char* family = "";    // las variaciones de frase solo mezclan grooves de la misma familia
    float bpm = 0.0f;           // tempo al que se toco (0 = escrito, sin tempo)
    GrooveFeel feel;
};

/** Un groove de la biblioteca MIDI para un estilo (Source/gen/LibraryGrooves.inc). */
struct LibraryGroove
{
    const char* style;          // key de Styles.cpp
    GrooveTemplate groove;
};

/** Posicion (negras desde el inicio del compas) de un golpe de la casilla 'step' (0..15)
    con la sensacion del groove. Nunca antes del inicio del compas. */
double feelOffset (const GrooveFeel& feel, char line, int step, double offset);

/** La sensacion de un groove tocado a 'grooveBpm' cuando suena a 'bpm': la proporcion de
    swing (larga / corta) baja al subir el tempo (Friberg y Sundstrom 2002; Honing y de Haas
    2008: unos 2:1 hacia 200 BPM, mas larga despacio, casi recta muy deprisa). Aproximacion
    lineal: 0,01 de proporcion por BPM, entre 1:1 y 3,5:1. */
GrooveFeel feelAtTempo (const GrooveFeel& feel, float grooveBpm, double bpm);

struct FillTemplate
{
    const char* name;
    std::vector<GrooveLine> lines;   // todas las lineas con la misma longitud (4, 8 o 16)
    bool crescendo = true;           // de suave a fuerte
    bool replaceAll = true;          // false: solo cambia sus instrumentos (rolls de hats)
};

struct StyleLibrary
{
    std::vector<GrooveTemplate> grooves;
    std::vector<std::pair<const FillTemplate*, float>> fills;   // fill y su peso en el genero
};

/** Biblioteca de un genero (None no tiene grooves: usa lo grabado y fills neutros). */
const StyleLibrary& getLibrary (StyleId style);

/** Todos los fills conocidos. */
const std::vector<FillTemplate>& allFills();

/** Un golpe de una linea ya interpretado. */
struct StepHit
{
    double offset;      // en negras desde el inicio de la linea
    float gain;
    char pitch;         // 'h', 'm', 'l' o 0
    bool ghost;
    bool accent;
    int step;           // casilla de la que sale
};

/** Interpreta una linea de pasos (cada paso = semicorchea). */
std::vector<StepHit> parseLine (const char* steps);

int lineLength (const char* steps);

/** Compases que dura un groove (1, 2 o 4). */
int grooveBars (const GrooveTemplate&);

} // namespace bs
