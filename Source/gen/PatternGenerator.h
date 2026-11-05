#pragma once

#include "model/SessionState.h"
#include "gen/Styles.h"

namespace bs
{

enum class GenMode : int { Variation, Fill, Chaos, Count };

enum class FillLength : int { OneBeat, TwoBeats, OneBar, Count };

/** Ajustes del panel generador (se guardan con el proyecto). */
struct GeneratorSettings
{
    StyleId style = StyleId::None;
    GenMode mode = GenMode::Variation;
    float intensity = 0.5f;             // 0..1
    FillLength fillLength = FillLength::TwoBeats;
    bool evolve = false;
    int evolveBars = 4;                 // 2, 4, 8 o 16
    juce::uint32 lockedClasses = 0;     // bit (1 << DrumClass) = fila bloqueada
    bool addedPercussion = true;        // los generos que la llevan usan la percusion anadida (AddedKit)

    bool isLocked (DrumClass c) const noexcept   { return (lockedClasses >> (int) c) & 1u; }
};

juce::String getModeName (GenMode m);
juce::String getFillLengthName (FillLength f);

/** Lo que hizo una tirada (para las pruebas y para depurar). */
struct GenerationReport
{
    struct Bar
    {
        double start = 0.0;     // negras
        int groove = -1;        // indice en la biblioteca del genero (-1: sin genero): lineas fijas y de nucleo
        int decor = -1;         // groove del que salen los adornos (lineas libres)
        int phase = 0;          // compas dentro del groove (para grooves de 2 o 4 compases)
    };

    struct Fill
    {
        juce::Range<double> range;
        juce::String name;
        juce::String keptLines;  // lineas del groove que siguieron sonando
        // Fills reales: notas del fill original en la zona, las que sonaron, las que no
        // tenian su instrumento grabado (no suenan), las que caian sobre otra del mismo
        // sonido (se juntan) y las tocadas con otro de la misma familia (hat abierto en el
        // cerrado, crash en el ride).
        int notes = 0, played = 0, dropped = 0, merged = 0, otherInstrument = 0;
    };

    std::vector<Bar> bars;
    std::vector<Fill> fills;
};

/**
    Genera patrones nuevos a partir de los golpes grabados.

    Solo toca los golpes dentro de la zona (o todo el loop si no hay zona) y
    nunca los de filas bloqueadas. Con un genero elegido, Variacion y Fill
    respetan sus patrones compas a compas (y durante los fills siguen sonando
    las lineas que el genero no deja de tocar); Caos no sigue reglas. Sin
    genero, varia lo grabado sin imponer ningun estilo. La misma semilla da
    siempre el mismo resultado.
*/
class PatternGenerator
{
public:
    /** zoneStart/zoneEnd en negras logicas; si zoneEnd <= zoneStart, todo el loop. */
    static Pattern generate (const Session& session, const Pattern& base, const GeneratorSettings& settings,
                             double zoneStart, double zoneEnd, juce::uint32 seed, GenerationReport* report = nullptr);

    /** Zona real sobre la que actuara un modo (el Fill usa el final de la zona). */
    static juce::Range<double> getTargetZone (const Session& session, const GeneratorSettings& settings,
                                              double zoneStart, double zoneEnd);

    /** Tipo de sonido grabado que tocaria una linea de la biblioteca (K, S, V...),
        o DrumClass::Count si no hay ninguno. */
    static DrumClass classForLine (const Session& session, const GeneratorSettings& settings, char line);

    /** Diferencia de ritmo entre dos patrones dentro de una zona: 0 = mismo ritmo,
        1 = nada en comun. Compara donde suena cada papel (kick, backbeat, hats...) a
        resolucion de semicorchea y de tresillo; no mira que sample suena ni su volumen. */
    static double rhythmDistance (const Session& session, const Pattern& a, const Pattern& b, juce::Range<double> zone);

    /** Parte de los fills que salen de fills reales en los generos con datos (0..1;
        0,85 por defecto). Para comparar enfoques en las pruebas. */
    static void setRealFillShare (float share);

    /** Cambio de ritmo minimo que pide una tirada (mas intensidad, mas cambio). */
    static double minimumChange (const GeneratorSettings& settings);

    /** Como generate, pero sin repetirse: prueba varias semillas y se queda con la
        primera tirada cuyo ritmo se aleja al menos minimumChange de la base y de cada
        patron de 'avoid' (tiradas recientes, otras propuestas); si ninguna llega, con
        la mas distinta. Sigue respetando el genero (solo elige entre tiradas validas). */
    static Pattern generateDistinct (const Session& session, const Pattern& base, const GeneratorSettings& settings,
                                     double zoneStart, double zoneEnd, juce::uint32 seed,
                                     const std::vector<Pattern>& avoid, GenerationReport* report = nullptr);
};

} // namespace bs
