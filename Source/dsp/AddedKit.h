#pragma once

#include "model/SessionState.h"

namespace bs
{

/** De donde salen los toms de los fills cuando la grabacion no tiene. */
enum class TomSource : int
{
    Made,       // creados con la caja y el kick de la grabacion
    Studio,     // sampleados: bateria de estudio
    Heavy,      // sampleados: bateria grande
    Vintage,    // sampleados: bateria antigua
    Count
};

juce::String getTomSourceName (TomSource);

/** De donde sale la percusion de los generos que la llevan, si la grabacion no tiene. */
enum class PercSource : int
{
    Acoustic,   // sampleada: percusion real
    Machine,    // sampleada: cajas de ritmos (TR-727, TR-808...)
    Made,       // creada con los sonidos de la grabacion
    Off,        // sin percusion anadida
    Count
};

juce::String getPercSourceName (PercSource);

/** Esa fuente se puede usar: los kits sampleados son archivos que pueden no estar. */
bool isPercSourceAvailable (PercSource);

namespace AddedKit
{
    /** Anade a la sesion los sonidos que la grabacion no tiene: tres toms (agudo, medio y grave) si no tiene
        ninguno, y la percusion. Son recortes Slice::generated con su audio al final de las capas: solo
        los usa el dado, nunca el patron original. Si ya estan, cambia su sonido sin mover los golpes. */
    void attach (Session&, TomSource, PercSource);

    /** La grabacion tiene toms de verdad (los fills usan esos). */
    bool hasRecordedToms (const Session&);
}

} // namespace bs
