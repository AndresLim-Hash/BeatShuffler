#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>

namespace bs
{

/** Barra flotante con las propuestas del dado: A B C D, aceptar y cancelar. */
class CandidatesBar : public juce::Component
{
public:
    CandidatesBar();

    void setState (int numCandidates, int active);
    /** Toma los colores de la paleta en uso. */
    void recolour();

    std::function<void (int)> onAudition;
    std::function<void()> onAccept;
    std::function<void()> onCancel;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    std::array<juce::TextButton, 4> letters;
    juce::TextButton accept { "OK" }, cancel { "X" };
};

} // namespace bs
