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

namespace TomKit
{
    /** Anade tres toms (agudo, medio y grave) a la sesion si la grabacion no tiene ninguno: tres
        recortes Slice::generated con su audio al final de las capas. Solo los usan los fills. Si ya
        estan, cambia su sonido sin mover los golpes del patron. */
    void attach (Session&, TomSource);

    /** La grabacion tiene toms de verdad (los fills usan esos). */
    bool hasRecordedToms (const Session&);
}

} // namespace bs
