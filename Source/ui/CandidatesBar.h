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
    std::function<void()> onSendToLive;

    /** El boton Live solo sale con MASTER LINK en el proyecto. */
    void setLive (bool connected, bool canSend);
    static constexpr int width = 344, liveWidth = 58;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    std::array<juce::TextButton, 4> letters;
    juce::TextButton accept { "OK" }, cancel { "X" }, live { "A Live" };
};

} // namespace bs
