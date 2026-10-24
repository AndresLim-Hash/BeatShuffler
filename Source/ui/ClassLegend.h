#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "model/SessionState.h"
#include <array>

namespace bs
{

/** Fila de etiquetas con cuantos golpes hay de cada tipo. Clic en una
    etiqueta: bloquear/desbloquear ese sonido para el dado. */
class ClassLegend : public juce::Component,
                    public juce::SettableTooltipClient
{
public:
    ClassLegend();

    /** Cuenta los golpes del patron (incluye duplicados, excluye borrados). */
    void update (const std::vector<Slice>& slices, const Pattern& pattern, juce::uint32 lockedClasses);

    std::function<void (DrumClass)> onToggleLock;

    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    struct Chip { DrumClass cls; juce::Rectangle<float> bounds; };
    std::vector<Chip> layoutChips() const;

    std::array<int, numDrumClasses> counts {};
    std::array<bool, numDrumClasses> present {};
    mutable bool compact = false;
    juce::uint32 locked = 0;
};

} // namespace bs
