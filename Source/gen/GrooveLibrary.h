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

struct GrooveTemplate
{
    const char* name;
    std::vector<GrooveLine> lines;
    float weight = 1.0f;
    const char* family = "";    // las variaciones de frase solo mezclan grooves de la misma familia
};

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
