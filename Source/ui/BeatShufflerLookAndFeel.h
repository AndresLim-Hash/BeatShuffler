#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "model/DrumTypes.h"

namespace bs
{

/**
    Estilo comun de los plugins Blackpanda (Reanima, apeSCape, SingerLoop, WaViDi): los mismos colores,
    la misma letra y los mismos controles. Los valores son los de Reanima/Source/Look.h; si alli cambian,
    aqui tambien.

    Dos paletas con los mismos papeles: la noche (la de siempre, oscura) y el dia (fondo claro, para
    habitaciones con mucha luz). Los colores de abajo son los que estan en uso: setDayMode() los cambia
    todos y generation() avanza, asi cada ventana abierta sabe que tiene que repintarse.
*/
namespace Palette
{
    struct Colours
    {
        juce::Colour bg, panelTop, panel, panelEdge, well, text, dim,
                     accent, accent2, good, violet, teal, pink, silver, warning, danger,
                     knobTop, knobTopHot, knobBottom, knobEdge;
    };

    const Colours& night();
    const Colours& day();

    inline juce::Colour bg         { 0xff0c0e12 };   // fondo de la ventana
    inline juce::Colour panelTop   { 0xff1c2029 };   // panel, arriba (y ayudas, burbujas)
    inline juce::Colour panel      { 0xff151820 };   // panel, abajo
    inline juce::Colour panelEdge  { 0xff2b313d };   // bordes y rejilla
    inline juce::Colour well       { 0xff08090c };   // hueco: botones, listas y vistas
    inline juce::Colour text       { 0xffe6eaf1 };
    inline juce::Colour dim        { 0xff8b94a6 };
    inline juce::Colour accent     { 0xff3fc8ff };   // azul: el patron y lo elegido
    inline juce::Colour accent2    { 0xffff9a3c };   // naranja: grabar
    inline juce::Colour good       { 0xff7be08a };   // verde: escuchar, hecho
    inline juce::Colour violet     { 0xffb79bff };   // violeta: el dado
    inline juce::Colour teal       { 0xff4fd8c4 };   // turquesa: separar capas
    inline juce::Colour pink       { 0xffff86b4 };   // rosa: en directo
    inline juce::Colour silver     { 0xffc3cddd };   // plata: llevar al DAW
    inline juce::Colour warning    { 0xffffd257 };
    inline juce::Colour danger     { 0xffff4d4d };
    inline juce::Colour knobTop    { 0xff303744 };
    inline juce::Colour knobTopHot { 0xff3a4252 };
    inline juce::Colour knobBottom { 0xff171a21 };
    inline juce::Colour knobEdge   { 0x8c000000 };

    bool isDayMode() noexcept;
    void setDayMode (bool day);
    /** Avanza en cada cambio de dia a noche. */
    int generation() noexcept;

    /** Un color de cualquiera de las dos paletas, como es en la que esta en uso (misma transparencia). */
    juce::Colour live (juce::Colour) noexcept;

    /** Un fondo o un borde destacado (bajo el raton, el primer tiempo...): mas claro de noche, mas oscuro de dia. */
    juce::Colour lift (juce::Colour, float amount) noexcept;
}

/** Texto en español escrito en el codigo (los archivos son UTF-8). */
inline juce::String u8 (const char* text)    { return juce::String::fromUTF8 (text); }

/** En mayusculas, tambien las letras con tilde: juce::String::toUpperCase las deja como estan. */
inline juce::String upper (const juce::String& text)
{
    return text.toUpperCase().replaceCharacters (u8 ("áéíóúüñ"), u8 ("ÁÉÍÓÚÜÑ"));
}

/** Escala de la ventana: ningun texto baja de 9,5 pixeles en pantalla (al 70 % los pequeños no se leian). */
float& uiScale() noexcept;

/** La letra de toda la ventana: Segoe UI en Windows y la del sistema en Mac (Lucida Grande, bastante mas ancha).
    Se puede cambiar para que las pruebas midan aqui lo que se vera en Mac. */
juce::String& fontFamily();

/** Letra de la familia (fontFamily). capsFont() es la de los titulos: negrita con aire entre letras. */
juce::Font uiFont (float size, bool bold = false);
juce::Font capsFont (float size);
/** La misma letra sin el minimo: para las etiquetas, que lo aplican al dibujarse (ver getLabelFont). */
juce::Font labelFont (float size, bool bold = false);

/** Color de un tipo de sonido en la paleta en uso (de dia, lo bastante oscuro para leerse sobre claro). */
juce::Colour classColour (DrumClass c);

/** El texto que se lee encima de un fondo de color: casi negro o blanco, el que mas contraste. */
juce::Colour textOn (juce::Colour background) noexcept;

/** Trazo con un halo suave alrededor. */
void strokeWithGlow (juce::Graphics& g, const juce::Path& path, juce::Colour colour, float thickness, float glow = 6.0f);

/** Candado (cerrado o abierto) dentro de un rectangulo. */
void drawLock (juce::Graphics& g, juce::Rectangle<float> area, bool closed, juce::Colour colour);

/** Panel de la familia: degradado, borde, y arriba a la izquierda la barra de color y el titulo. */
void drawPanel (juce::Graphics& g, juce::Rectangle<float> area, const juce::String& title, juce::Colour colour, float titleY = 7.0f);
float panelTitleWidth (const juce::String& title);

class BeatShufflerLookAndFeel : public juce::LookAndFeel_V4
{
public:
    BeatShufflerLookAndFeel();

    /** Vuelve a leer los colores de la paleta en uso. */
    void refreshColours();

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool isMouseOverButton, bool isButtonDown) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool isMouseOverButton, bool isButtonDown) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPosProportional,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;

    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown, int, int, int, int, juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Font getLabelFont (juce::Label&) override;

    juce::Font getPopupMenuFont() override;
    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
    void drawPopupMenuSectionHeader (juce::Graphics&, const juce::Rectangle<int>& area, const juce::String& name) override;

    juce::Font getAlertWindowMessageFont() override;
    juce::Font getAlertWindowTitleFont() override;

    juce::Rectangle<int> getTooltipBounds (const juce::String& tip, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
};

} // namespace bs
