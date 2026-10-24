#pragma once

#include "model/SessionState.h"
#include <optional>

namespace bs
{

struct PlaybackSnapshot;

//==============================================================================
/** Cuadricula de edicion y swing. */
enum class GridDivision : int
{
    Off,
    Quarter,
    Eighth,
    Sixteenth,
    ThirtySecond,
    EighthTriplet,
    SixteenthTriplet,
    Count
};

double getGridStep (GridDivision d);          // en negras; 0 = libre
juce::String getGridName (GridDivision d);

struct Groove
{
    GridDivision grid = GridDivision::Sixteenth;
    float swing = 0.0f;   // 0..1  (0,67 = sensacion de tresillo, 1 = swing muy marcado)

    double step() const                        { return getGridStep (grid); }
    /** Resolucion a la que se aplica el swing (corcheas o semicorcheas). */
    double swingStep() const;

    /** Posicion logica (sin swing) -> posicion en la que suena. */
    double warp (double quarters) const;
    /** Inversa de warp. */
    double unwarp (double quarters) const;

    /** Redondea un desplazamiento a pasos enteros de la cuadricula. */
    double snapDelta (double deltaQuarters) const;
    /** Ajusta una posicion a la cuadricula (para marcar zonas). */
    double snapPosition (double quarters) const;
};

//==============================================================================
/** Mute y solo por tipo de sonido (carril). Afectan a lo que suena y a lo que
    se exporta; no cambian el patron. */
struct MixState
{
    juce::uint32 muted = 0;
    juce::uint32 solo = 0;

    bool isMuted (DrumClass c) const noexcept   { return (muted >> (int) c) & 1u; }
    bool isSolo (DrumClass c) const noexcept    { return (solo >> (int) c) & 1u; }

    bool isAudible (DrumClass c) const noexcept
    {
        return solo != 0 ? isSolo (c) : ! isMuted (c);
    }
};

//==============================================================================
namespace PatternOps
{
    /** El patron tal y como se grabo: un golpe por recorte en su sitio. */
    Pattern makeOriginal (const Recording& rec, const std::vector<Slice>& slices);

    DrumClass laneOf (const PatternHit& hit, const std::vector<Slice>& slices);

    /** Recorte de la clase pedida con la fuerza mas parecida, o -1 si no hay. */
    int chooseSliceForClass (const std::vector<Slice>& slices, DrumClass target, int referenceVelocity);

    struct MoveRequest
    {
        std::vector<int> ids;               // golpes que se arrastran
        double delta = 0.0;                 // desplazamiento en negras (ya ajustado a la cuadricula)
        std::optional<DrumClass> toLane;    // vista de carriles: fila de destino
        bool duplicate = false;             // Alt: copiar en vez de mover
        bool perLane = false;               // colisiones solo dentro de la misma fila
        double loopLength = 16.0;
        double tolerance = 0.1;             // distancia (negras) para considerar que un hueco esta ocupado
    };

    /** Mueve o duplica. Al caer encima de otro golpe, se intercambian; una copia
        sobre otro golpe del mismo sonido lo sustituye. resultIds recibe los ids
        que deben quedar seleccionados. */
    Pattern move (const Pattern& base, const std::vector<Slice>& slices, const MoveRequest& request,
                  std::vector<int>* resultIds = nullptr);

    Pattern remove (const Pattern& base, const std::vector<int>& ids);

    /** Cambia el volumen de los golpes en deltaDb respecto a base. */
    Pattern changeGain (const Pattern& base, const std::vector<int>& ids, float deltaDb);

    /** Ids de los golpes cuya posicion logica cae en [start, end). */
    std::vector<int> hitsInRange (const Pattern& pattern, double start, double end);

    /** Patron listo para el hilo de audio (con swing y corte por instrumento). */
    std::shared_ptr<PlaybackSnapshot> buildSnapshot (const Recording& rec, const std::vector<Slice>& slices,
                                                     const Pattern& pattern, const Groove& groove,
                                                     const MixState& mix = {});
}

} // namespace bs
