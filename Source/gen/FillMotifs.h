#pragma once

namespace bs
{

/** Un golpe de un fill real: posicion en 1/24 de negra dentro de su compas (0-95),
    linea (K kick, S caja, I aro, T tom, H hat, O hat abierto, R ride, Y crash; en los de
    la biblioteca MIDI tambien C palmas, P congas, B bongos, W campana, Z shaker, V clave),
    tono del tom (h m l), nivel (0 fantasma, 1 normal, 2 acento) y desfase humano real
    (centesimas de 1/24 de negra, + = tarde). */
struct FillMotifHit
{
    unsigned char pos;
    char line;
    char pitch;
    unsigned char level;
    signed char micro;
};

/** Un fill de un compas tocado por un bateria: del Groove MIDI Dataset (parte de
    entrenamiento; Gillick et al., 2019; Google LLC, CC BY 4.0) o de la biblioteca MIDI de
    EZdrummer del usuario (Source/gen/LibraryFills.inc: solo uso privado). */
struct FillMotif
{
    const char* family;     // GMD: rock, funk, hiphop, jazz, latin, reggae; biblioteca: key del estilo
    const char* style;      // GMD: estilo del dataset (rock/halftime...); biblioteca: "lib"
    float bpm;
    bool landing;           // el bateria toco el 1 siguiente (crash o kick)
    int first, count;       // sus golpes en getFillMotifHits()
};

int getNumFillMotifs();
const FillMotif& getFillMotif (int index);
const FillMotifHit* getFillMotifHits();

} // namespace bs
