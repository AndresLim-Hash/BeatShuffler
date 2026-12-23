#include "ui/Guide.h"

namespace bs
{

Guide::Guide()
{
    setVisible (false);
    setWantsKeyboardFocus (true);

    back.setTooltip ("Paso anterior (flecha izquierda).");
    next.setTooltip ("Paso siguiente (flecha derecha o Intro).");
    close.setTooltip (u8 ("Cierra la guía (Esc). No cambia nada del sonido ni del proyecto."));
    back.onClick = [this] { show (current - 1); };
    next.onClick = [this] { if (current + 1 < (int) steps.size()) show (current + 1); else stop(); };
    close.onClick = [this] { stop(); };

    for (auto* b : { &back, &next, &close })
    {
        b->setWantsKeyboardFocus (false);   // las flechas e Intro son de la guia
        addAndMakeVisible (b);
    }

    dontShow.setButtonText (u8 ("No volver a mostrar este tour (en ninguna instancia)"));
    dontShow.setTooltip (u8 ("Marcado, el tour no se abre solo en ningún proyecto de este ordenador. "
                             "Siempre puedes verlo desde el botón ? de la cabecera."));
    dontShow.setWantsKeyboardFocus (false);
    addChildComponent (dontShow);
    recolour();
}

void Guide::recolour()
{
    tint = Palette::live (tint);
    for (auto* b : { &back, &next, &close })
        b->setColour (juce::TextButton::textColourOffId, Palette::text);
    next.setColour (juce::TextButton::buttonColourId, Palette::panelTop.overlaidWith (tint.withAlpha (0.35f)));
    repaint();
}

void Guide::start (std::vector<Step> newSteps, const juce::String& tourName, juce::Colour colour, bool offerDontShow)
{
    onFinished = nullptr;
    steps = std::move (newSteps);
    name = tourName;
    tint = colour;
    dontShow.setVisible (offerDontShow);
    dontShow.setToggleState (false, juce::dontSendNotification);

    if (steps.empty())
        return;

    recolour();
    setVisible (true);
    toFront (true);
    show (0);
    startTimerHz (30);
}

void Guide::stop()
{
    stopTimer();
    setVisible (false);

    if (auto done = std::move (onFinished))
    {
        onFinished = nullptr;
        done (dontShow.isVisible() && dontShow.getToggleState());
    }
}

void Guide::show (int index)
{
    if (steps.empty())
        return;

    current = juce::jlimit (0, (int) steps.size() - 1, index);
    back.setEnabled (current > 0);
    next.setButtonText (current + 1 < (int) steps.size() ? "Siguiente" : "Terminar");
    lastTarget = {};
    layout();
    repaint();

    if (isShowing())
        grabKeyboardFocus();
}

bool Guide::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
        stop();
    else if (key == juce::KeyPress::rightKey || key == juce::KeyPress::returnKey)
        next.onClick();
    else if (key == juce::KeyPress::leftKey)
        show (current - 1);
    else
        return false;

    return true;
}

bool Guide::hitTest (int x, int y)
{
    const juce::Point<float> p ((float) x, (float) y);
    return ! spot.contains (p) || bubble.contains (p);
}

juce::TextLayout Guide::textFor (float width) const
{
    const auto& st = steps[(size_t) current];
    juce::AttributedString text;

    if (st.motto.isNotEmpty())
    {
        text.append (st.motto, uiFont (14.0f).italicised(), tint);
        text.append ("\n\n", uiFont (6.0f), Palette::text);
    }

    text.append (st.text, uiFont (13.5f), Palette::text);

    bool first = true;
    const auto part = [&] (const juce::String& label, const juce::String& what, juce::Colour labelColour, juce::Colour textColour)
    {
        if (what.isEmpty())
            return;
        text.append (first ? "\n\n" : "\n", uiFont (6.0f), Palette::text);
        first = false;
        text.append (label + " ", capsFont (12.5f), labelColour);
        text.append (what, uiFont (13.5f), textColour);
    };
    part (u8 ("Pruébalo:"), st.action, tint, Palette::text);
    part ("Resultado:", st.expect, tint, Palette::text);
    part ("Para empezar:", st.tip, tint.interpolatedWith (Palette::text, 0.35f), Palette::dim);

    text.setLineSpacing (3.0f);
    juce::TextLayout result;
    result.createLayout (text, width);
    return result;
}

void Guide::layout()
{
    if (steps.empty())
        return;

    const auto& st = steps[(size_t) current];
    const auto bounds = getLocalBounds().toFloat();
    lastTarget = st.target ? st.target() : juce::Rectangle<int>();
    spot = lastTarget.isEmpty() ? juce::Rectangle<float>() : lastTarget.toFloat().expanded (5.0f).getIntersection (bounds.reduced (1.0f));

    focusRects.clear();
    if (st.focus)
        for (const auto& r : st.focus())
            if (! r.isEmpty())
                focusRects.push_back (r.toFloat().expanded (3.0f));

    const float textHeight = textFor (bubbleWidth - 2.0f * pad).getHeight();
    const float checkHeight = dontShow.isVisible() ? 28.0f : 0.0f;
    const float height = pad + titleHeight + 6.0f + textHeight + 12.0f + dotsHeight + 10.0f + checkHeight + buttonsHeight + pad;
    juce::Rectangle<float> b (bubbleWidth, height);
    const auto inside = bounds.reduced (8.0f);

    if (spot.isEmpty())
    {
        b.setCentre (bounds.getCentre());
    }
    else
    {
        // Debajo, encima o a un lado: el primero que quepa sin tapar lo que explica
        const juce::Rectangle<float> places[] = {
            b.withPosition (spot.getX(), spot.getBottom() + 12.0f),
            b.withPosition (spot.getX(), spot.getY() - 12.0f - height),
            b.withPosition (spot.getRight() + 12.0f, spot.getCentreY() - height * 0.5f),
            b.withPosition (spot.getX() - 12.0f - bubbleWidth, spot.getCentreY() - height * 0.5f) };

        bool placed = false;
        for (auto p : places)
        {
            p = p.constrainedWithin (inside);
            if (inside.contains (p) && ! p.intersects (spot))
            {
                b = p;
                placed = true;
                break;
            }
        }

        // Algo casi tan grande como la ventana (el patron): la burbuja va a una esquina, dentro de lo iluminado
        if (! placed)
            b = b.withPosition (inside.getRight() - bubbleWidth, inside.getBottom() - height);
    }
    bubble = b.constrainedWithin (inside);

    auto lower = bubble.reduced (pad);
    auto buttons = lower.removeFromBottom (buttonsHeight).toNearestInt();
    if (dontShow.isVisible())
        dontShow.setBounds (lower.removeFromBottom (checkHeight).toNearestInt().withTrimmedBottom (4));
    close.setBounds (buttons.removeFromLeft (80));
    next.setBounds (buttons.removeFromRight (100));
    buttons.removeFromRight (6);
    back.setBounds (buttons.removeFromRight (90));
}

void Guide::paint (juce::Graphics& g)
{
    if (steps.empty())
        return;

    // Todo oscurecido salvo lo que se explica
    juce::Path shade;
    shade.addRectangle (getLocalBounds().toFloat());
    if (! spot.isEmpty())
        shade.addRoundedRectangle (spot, 8.0f);
    shade.setUsingNonZeroWinding (false);
    g.setColour (juce::Colours::black.withAlpha (Palette::isDayMode() ? 0.60f : 0.72f));
    g.fillPath (shade);

    if (! spot.isEmpty())
    {
        const float wave = 0.5f + 0.5f * std::sin (pulse);
        g.setColour (tint.withAlpha (0.25f + 0.35f * wave));
        g.drawRoundedRectangle (spot.expanded (2.0f + 2.0f * wave), 10.0f, 2.0f);
        g.setColour (tint);
        g.drawRoundedRectangle (spot, 8.0f, 2.0f);

        for (const auto& r : focusRects)
        {
            g.setColour (tint.withAlpha (0.10f + 0.10f * wave));
            g.fillRoundedRectangle (r, 6.0f);
            g.setColour (tint.withAlpha (0.9f));
            g.drawRoundedRectangle (r, 6.0f, 1.4f);
        }
    }

    g.setColour (Palette::panelTop);
    g.fillRoundedRectangle (bubble, 9.0f);
    g.setColour (tint.withAlpha (0.8f));
    g.drawRoundedRectangle (bubble.reduced (0.5f), 9.0f, 1.2f);

    auto area = bubble.reduced (pad);
    g.setColour (tint);
    g.setFont (capsFont (13.0f));
    g.drawFittedText (steps[(size_t) current].title, area.removeFromTop (titleHeight).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
    area.removeFromTop (6.0f);
    const auto text = textFor (area.getWidth());
    text.draw (g, area.removeFromTop (text.getHeight()));

    // Por donde vamos: un punto por paso y "n / total"
    area.removeFromTop (12.0f);
    const auto dots = area.removeFromTop (dotsHeight);
    const int n = (int) steps.size();
    const float spacing = juce::jmin (12.0f, (dots.getWidth() - 160.0f) / (float) juce::jmax (1, n));

    for (int i = 0; i < n; ++i)
    {
        const bool here = i == current;
        const float r = here ? 4.0f : 3.0f;
        g.setColour (here ? tint : tint.withAlpha (i < current ? 0.55f : 0.28f));
        g.fillEllipse (dots.getX() + spacing * (float) i + 4.0f - r, dots.getCentreY() - r, 2.0f * r, 2.0f * r);
    }

    g.setColour (Palette::dim);
    g.setFont (uiFont (11.5f));
    g.drawText (name + u8 ("  ·  ") + juce::String (current + 1) + " / " + juce::String (n), dots, juce::Justification::centredRight, false);
}

void Guide::timerCallback()
{
    // El contorno late y sigue a su control si cambia de sitio o de tamaño
    pulse += 0.06f;
    if (pulse > juce::MathConstants<float>::twoPi)
        pulse -= juce::MathConstants<float>::twoPi;

    if (! steps.empty() && steps[(size_t) current].target && steps[(size_t) current].target() != lastTarget)
    {
        layout();
        repaint();
    }

    repaint (spot.expanded (6.0f).getSmallestIntegerContainer());
}

//==============================================================================
void HelpDot::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto r = getLocalBounds().toFloat().withSizeKeepingCentre (15.0f, 15.0f);
    const auto colour = Palette::live (tint);
    g.setColour (colour.withAlpha (down ? 0.6f : over ? 0.4f : 0.14f));
    g.fillEllipse (r);
    g.setColour (over ? Palette::text : colour.withAlpha (0.85f));
    g.drawEllipse (r.reduced (0.5f), 1.0f);
    g.setFont (capsFont (10.5f));
    g.drawText ("?", r.translated (0.5f, 0.0f), juce::Justification::centred, false);
}

} // namespace bs
