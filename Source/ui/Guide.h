#pragma once

#include "ui/BeatShufflerLookAndFeel.h"
#include <functional>
#include <vector>

namespace bs
{

/**
    Recorridos sobre la ventana real, como en Reanima y apeSCape: el tour de bienvenida, la guia rapida y
    la guia de cada seccion. Cada paso oscurece todo menos lo que explica, lo rodea con un contorno que
    late despacio y lo cuenta en una burbuja colocada a su lado, nunca encima. Lo iluminado sigue
    funcionando: se aprende tocandolo. La guia no cambia ningun ajuste. Esc la cierra; las flechas la recorren.
*/
class Guide : public juce::Component,
              private juce::Timer
{
public:
    struct Step
    {
        juce::String title, text;
        std::function<juce::Rectangle<int>()> target {};   // en coordenadas de la guia; vacio = toda la ventana
        juce::String action {};                             // "Pruebalo:" que hacer ahora
        juce::String expect {};                             // "Resultado:" lo que se oye o se ve despues
        juce::String tip {};                                // "Para empezar:" un buen primer ajuste
        juce::String motto {};                              // la idea del paso, en cursiva
        std::function<std::vector<juce::Rectangle<int>>()> focus {};   // controles marcados uno a uno dentro de lo iluminado
    };

    Guide();

    /** Abre un recorrido desde su primer paso (sustituye al que hubiera). */
    void start (std::vector<Step> steps, const juce::String& name, juce::Colour colour, bool offerDontShow = false);
    void stop();

    /** Se llama una vez al terminar el recorrido abierto (cerrado, terminado o con Esc), con si se marco
        "no volver a mostrar". Se asigna despues de start(). */
    std::function<void (bool dontShowAgain)> onFinished;

    bool isRunning() const noexcept                         { return isVisible(); }
    const juce::String& tourName() const noexcept           { return name; }

    // Para las comprobaciones de la interfaz y las capturas del manual
    int stepCount() const noexcept                          { return (int) steps.size(); }
    int currentStep() const noexcept                        { return current; }
    const Step& stepAt (int i) const                        { return steps[(size_t) juce::jlimit (0, (int) steps.size() - 1, i)]; }
    void showStep (int index)                               { show (index); }
    juce::Rectangle<float> spotArea() const noexcept        { return spot; }
    juce::Rectangle<float> bubbleArea() const noexcept      { return bubble; }
    juce::ToggleButton& dontShowButton() noexcept           { return dontShow; }

    /** Toma los colores de la paleta en uso. */
    void recolour();

    void paint (juce::Graphics&) override;
    void resized() override                                 { layout(); }
    bool keyPressed (const juce::KeyPress&) override;
    bool hitTest (int x, int y) override;                   // lo iluminado recibe sus propios clics
    void mouseDown (const juce::MouseEvent&) override {}    // y lo oscurecido no hace nada

private:
    void show (int index);
    void layout();
    void timerCallback() override;
    juce::TextLayout textFor (float width) const;

    std::vector<Step> steps;
    juce::String name;
    juce::Colour tint;
    int current = 0;
    float pulse = 0.0f;
    juce::Rectangle<int> lastTarget;
    juce::Rectangle<float> spot, bubble;
    std::vector<juce::Rectangle<float>> focusRects;
    juce::TextButton back { "Anterior" }, next { "Siguiente" }, close { "Cerrar" };
    juce::ToggleButton dontShow;

    static constexpr float bubbleWidth = 392.0f, pad = 16.0f, titleHeight = 24.0f, buttonsHeight = 30.0f, dotsHeight = 14.0f;
};

/** El "?" pequeño junto al titulo de cada seccion: abre su guia. */
class HelpDot : public juce::Button
{
public:
    HelpDot() : juce::Button ("?")    { setSize (18, 18); setMouseCursor (juce::MouseCursor::PointingHandCursor); }

    void setTint (juce::Colour c)     { tint = c; repaint(); }
    void paintButton (juce::Graphics&, bool isMouseOver, bool isButtonDown) override;

private:
    juce::Colour tint;
};

} // namespace bs
