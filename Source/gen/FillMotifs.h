#pragma once

namespace bs
{

/** Un golpe de un fill real: posicion en 1/24 de negra dentro de su compas (0-95),
    linea (K kick, S caja, I aro, T tom, H hat, O hat abierto, R ride, Y crash), tono
    del tom (h m l), nivel (0 fantasma, 1 normal, 2 acento) y desfase humano real
    (centesimas de 1/24 de negra, + = tarde). */
struct FillMotifHit
{
    unsigned char pos;
    char line;
    char pitch;
    unsigned char level;
    signed char micro;
};

/** Un fill de un compas tocado por un bateria (Groove MIDI Dataset, parte de
    entrenamiento; Gillick et al., 2019; Google LLC, CC BY 4.0). */
struct FillMotif
{
    const char* family;     // rock, funk, hiphop, jazz, latin, reggae
    const char* style;      // estilo del dataset (rock/halftime, funk/purdieshuffle...)
    float bpm;
    bool landing;           // el bateria toco el 1 siguiente (crash o kick)
    int first, count;       // sus golpes en getFillMotifHits()
};

int getNumFillMotifs();
const FillMotif& getFillMotif (int index);
const FillMotifHit* getFillMotifHits();

} // namespace bs
