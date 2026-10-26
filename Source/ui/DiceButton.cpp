#include "ui/DiceButton.h"
#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

namespace
{
    constexpr juce::uint32 longPressMs = 450;
    constexpr double rollDuration = 1.15;        // segundos
    constexpr double settleStart = 0.68;         // fraccion en la que empieza a asentarse
    constexpr double pi = juce::MathConstants<double>::pi;

    struct V3 { double x, y, z; };

    V3 add (V3 a, V3 b)           { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
    V3 scale (V3 a, double s)     { return { a.x * s, a.y * s, a.z * s }; }

    /** Caras del dado: normal, ejes de la cara (para los puntos) y valor.
        Caras opuestas suman 7, como en un dado real. */
    struct Face { V3 n, u, v; int value; };

    const Face faces[] = {
        { {  0,  0,  1 }, {  1, 0,  0 }, { 0, 1,  0 }, 1 },
        { {  0,  0, -1 }, { -1, 0,  0 }, { 0, 1,  0 }, 6 },
        { {  1,  0,  0 }, {  0, 0, -1 }, { 0, 1,  0 }, 3 },
        { { -1,  0,  0 }, {  0, 0,  1 }, { 0, 1,  0 }, 4 },
        { {  0,  1,  0 }, {  1, 0,  0 }, { 0, 0, -1 }, 2 },
        { {  0, -1,  0 }, {  1, 0,  0 }, { 0, 0,  1 }, 5 },
    };

    /** Posicion de los puntos en una cara (coordenadas -1..1). */
    std::vector<std::pair<double, double>> pipLayout (int value)
    {
        const double o = 0.5;
        switch (value)
        {
            case 1:  return { { 0, 0 } };
            case 2:  return { { -o, o }, { o, -o } };
            case 3:  return { { -o, o }, { 0, 0 }, { o, -o } };
            case 4:  return { { -o, o }, { o, o }, { -o, -o }, { o, -o } };
            case 5:  return { { -o, o }, { o, o }, { 0, 0 }, { -o, -o }, { o, -o } };
            default: return { { -o, o }, { o, o }, { -o, 0 }, { o, 0 }, { -o, -o }, { o, -o } };
        }
    }

    double easeOutCubic (double t) { return 1.0 - std::pow (1.0 - t, 3.0); }
}

//==============================================================================
DiceButton::Quat DiceButton::Quat::axisAngle (double ax, double ay, double az, double angle)
{
    const double len = std::sqrt (ax * ax + ay * ay + az * az);
    if (len < 1.0e-12)
        return {};
    const double s = std::sin (angle * 0.5) / len;
    return { std::cos (angle * 0.5), ax * s, ay * s, az * s };
}

DiceButton::Quat DiceButton::Quat::operator* (const Quat& o) const
{
    return { w * o.w - x * o.x - y * o.y - z * o.z,
             w * o.x + x * o.w + y * o.z - z * o.y,
             w * o.y - x * o.z + y * o.w + z * o.x,
             w * o.z + x * o.y - y * o.x + z * o.w };
}

DiceButton::Quat DiceButton::Quat::normalised() const
{
    const double n = std::sqrt (w * w + x * x + y * y + z * z);
    return n > 0.0 ? Quat { w / n, x / n, y / n, z / n } : Quat {};
}

void DiceButton::Quat::rotate (double& vx, double& vy, double& vz) const
{
    // v' = q v q*
    const Quat p { 0.0, vx, vy, vz };
    const Quat r = (*this) * p * Quat { w, -x, -y, -z };
    vx = r.x; vy = r.y; vz = r.z;
}

DiceButton::Quat DiceButton::Quat::slerp (Quat a, Quat b, double t)
{
    double d = a.dot (b);
    if (d < 0.0) { b = { -b.w, -b.x, -b.y, -b.z }; d = -d; }

    if (d > 0.9995)
        return Quat { a.w + t * (b.w - a.w), a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), a.z + t * (b.z - a.z) }.normalised();

    const double theta = std::acos (d);
    const double s = std::sin (theta);
    const double wa = std::sin ((1.0 - t) * theta) / s, wb = std::sin (t * theta) / s;
    return { wa * a.w + wb * b.w, wa * a.x + wb * b.x, wa * a.y + wb * b.y, wa * a.z + wb * b.z };
}

/** Postura de reposo: la cara 'face' mirando al frente, un poco inclinada para
    que se vean tres caras (aspecto 3D), girada 'spin' cuartos de vuelta. */
DiceButton::Quat DiceButton::restPose (int face, int spin)
{
    Quat align;
    switch (face)
    {
        case 6:  align = Quat::axisAngle (0, 1, 0, pi);        break;
        case 3:  align = Quat::axisAngle (0, 1, 0, -pi / 2);   break;
        case 4:  align = Quat::axisAngle (0, 1, 0, pi / 2);    break;
        case 2:  align = Quat::axisAngle (1, 0, 0, pi / 2);    break;
        case 5:  align = Quat::axisAngle (1, 0, 0, -pi / 2);   break;
        default: break;
    }

    const auto twist = Quat::axisAngle (0, 0, 1, spin * pi / 2);
    const auto tilt = Quat::axisAngle (1, 0, 0, -0.42) * Quat::axisAngle (0, 1, 0, 0.55);
    return (tilt * twist * align).normalised();
}

//==============================================================================
DiceButton::DiceButton()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip ("Dado: crea un patron nuevo segun el modo, el genero y la intensidad.\n"
                "Mayus + clic (o mantener pulsado): 4 propuestas para escuchar y elegir");
    orientation = restPose (face, 0);
}

void DiceButton::animateRoll()
{
    // Giro inicial al azar sobre un eje cualquiera.
    const double ax = random.nextDouble() * 2.0 - 1.0, ay = random.nextDouble() * 2.0 - 1.0, az = random.nextDouble() - 0.5;
    const double len = std::sqrt (ax * ax + ay * ay + az * az) + 1.0e-9;
    const double speed = 15.0 + random.nextDouble() * 7.0;
    spinX = ax / len * speed;
    spinY = ay / len * speed;
    spinZ = az / len * speed;

    rollTime = 0.0;
    settling = false;
    rolling = true;
    lastFrame = juce::Time::getMillisecondCounter();
    startTimerHz (60);
}

void DiceButton::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();

    if (pressed && ! longPressFired && now - pressTime >= longPressMs)
    {
        longPressFired = true;
        animateRoll();
        if (onCandidates)
            onCandidates();
    }

    if (rolling)
    {
        const double dt = juce::jlimit (0.001, 0.05, (now - lastFrame) / 1000.0);
        lastFrame = now;
        rollTime += dt;
        const double t = rollTime / rollDuration;

        if (t < settleStart)
        {
            // Giro libre que se frena (rozamiento).
            const double speed = std::sqrt (spinX * spinX + spinY * spinY + spinZ * spinZ);
            orientation = (Quat::axisAngle (spinX, spinY, spinZ, speed * dt) * orientation).normalised();
            const double damping = std::exp (-2.4 * dt);
            spinX *= damping; spinY *= damping; spinZ *= damping;

            // Tres rebotes que pierden altura.
            const double phase = t / settleStart;
            height = (float) (std::abs (std::sin (phase * pi * 3.0)) * std::pow (1.0 - phase, 1.4));
        }
        else
        {
            if (! settling)
            {
                // Elegir la cara y la postura final mas cercana a como va girando.
                settling = true;
                settleFrom = orientation;
                face = 1 + random.nextInt (6);
                double best = -1.0;
                for (int spin = 0; spin < 4; ++spin)
                {
                    const auto candidate = restPose (face, spin);
                    const double closeness = std::abs (candidate.dot (settleFrom));
                    if (closeness > best) { best = closeness; settleTo = candidate; }
                }
            }

            const double s = juce::jlimit (0.0, 1.0, (t - settleStart) / (1.0 - settleStart));
            orientation = Quat::slerp (settleFrom, settleTo, easeOutCubic (s));
            height = 0.0f;

            if (s >= 1.0)
            {
                rolling = false;
                orientation = settleTo;
            }
        }

        repaint();
    }

    if (! rolling && ! pressed)
        stopTimer();
}

void DiceButton::mouseDown (const juce::MouseEvent&)
{
    pressed = true;
    longPressFired = false;
    pressTime = juce::Time::getMillisecondCounter();
    lastFrame = pressTime;
    startTimerHz (60);
    repaint();
}

void DiceButton::mouseUp (const juce::MouseEvent& e)
{
    pressed = false;
    repaint();

    if (longPressFired || ! getLocalBounds().contains (e.getPosition()))
        return;

    animateRoll();

    if (e.mods.isShiftDown())
    {
        if (onCandidates)
            onCandidates();
    }
    else if (onRoll)
    {
        onRoll();
    }
}

//==============================================================================
void DiceButton::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (2.0f);
    const float size = juce::jmin (bounds.getWidth(), bounds.getHeight());
    const bool hover = isMouseOver();
    const auto accent = Palette::accent, accent2 = Palette::accent2;

    const float scaleUnits = size * (pressed ? 0.23f : 0.25f);
    const float lift = height * size * 0.16f;
    const juce::Point<float> centre (bounds.getCentreX(), bounds.getCentreY() - lift - size * 0.03f);
    const double focal = 5.0;

    auto project = [&] (V3 p) -> juce::Point<float>
    {
        orientation.rotate (p.x, p.y, p.z);
        const double s = focal / (focal - p.z);
        return { centre.x + (float) (p.x * s) * scaleUnits, centre.y - (float) (p.y * s) * scaleUnits };
    };

    // Sombra en el "suelo": mas pequena y suave cuanto mas alto esta el dado.
    {
        const float floorY = bounds.getCentreY() + size * 0.36f;
        const float w = size * (0.62f - 0.18f * height), h = size * (0.11f - 0.03f * height);
        g.setColour (juce::Colours::black.withAlpha ((Palette::light ? 0.18f : 0.45f) * (1.0f - 0.5f * height)));
        g.fillEllipse (juce::Rectangle<float> (w, h).withCentre ({ bounds.getCentreX(), floorY }));
    }

    // Halo
    if (hover || rolling)
        for (int i = 3; i > 0; --i)
        {
            g.setColour (accent.withAlpha (0.06f));
            g.fillEllipse (juce::Rectangle<float> (size * (0.8f + 0.08f * (float) i), size * (0.8f + 0.08f * (float) i)).withCentre (centre));
        }

    // Caras visibles, de la mas lejana a la mas cercana.
    struct Visible { const Face* f; double depth, nx, ny, nz; };
    std::vector<Visible> visible;

    for (const auto& f : faces)
    {
        double nx = f.n.x, ny = f.n.y, nz = f.n.z;
        orientation.rotate (nx, ny, nz);
        if (nz > 0.02)
            visible.push_back ({ &f, nz, nx, ny, nz });
    }

    std::sort (visible.begin(), visible.end(), [] (const Visible& a, const Visible& b) { return a.depth < b.depth; });

    // Luz desde arriba a la izquierda, un poco de frente.
    const double lx = -0.45, ly = 0.65, lz = 0.62;

    for (const auto& vf : visible)
    {
        const auto& f = *vf.f;
        const V3 corners[] = { add (add (f.n, f.u), f.v), add (add (f.n, scale (f.u, -1)), f.v),
                               add (add (f.n, scale (f.u, -1)), scale (f.v, -1)), add (add (f.n, f.u), scale (f.v, -1)) };

        juce::Path quad;
        quad.startNewSubPath (project (corners[0]));
        for (int i = 1; i < 4; ++i)
            quad.lineTo (project (corners[i]));
        quad.closeSubPath();
        const auto rounded = quad.createPathWithRoundedCorners (size * 0.07f);

        const float light = (float) juce::jmax (0.0, vf.nx * lx + vf.ny * ly + vf.nz * lz);
        const auto base = accent.interpolatedWith (accent2, 0.35f + 0.3f * (float) vf.ny);
        const auto lit = base.withMultipliedBrightness (0.55f + 0.6f * light);
        const auto faceBounds = rounded.getBounds();

        g.setGradientFill (juce::ColourGradient (lit.brighter (0.25f), faceBounds.getX(), faceBounds.getY(),
                                                 lit.darker (0.25f), faceBounds.getRight(), faceBounds.getBottom(), false));
        g.fillPath (rounded);

        // Brillo especular en la cara mas iluminada
        if (light > 0.75f)
        {
            g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.28f * (light - 0.75f) * 4.0f),
                                                     faceBounds.getX(), faceBounds.getY(),
                                                     juce::Colours::white.withAlpha (0.0f), faceBounds.getCentreX(), faceBounds.getCentreY(), false));
            g.fillPath (rounded);
        }

        g.setColour (juce::Colours::white.withAlpha (0.18f + 0.3f * light));
        g.strokePath (rounded, juce::PathStrokeType (1.0f));

        // Puntos, proyectados sobre la cara (se ven en escorzo).
        const double pipRadius = 0.2;
        for (const auto& [pu, pv] : pipLayout (f.value))
        {
            const V3 at = add (add (scale (f.n, 1.001), scale (f.u, pu)), scale (f.v, pv));
            const auto c = project (at);
            const auto a = project (add (at, scale (f.u, pipRadius)));
            const auto b = project (add (at, scale (f.v, pipRadius)));

            juce::Path pip;
            pip.addEllipse (-1.0f, -1.0f, 2.0f, 2.0f);
            pip.applyTransform (juce::AffineTransform::fromTargetPoints (0.0f, 0.0f, c.x, c.y,
                                                                         1.0f, 0.0f, a.x, a.y,
                                                                         0.0f, 1.0f, b.x, b.y));
            g.setColour (juce::Colours::black.withAlpha (0.25f));
            g.fillPath (pip, juce::AffineTransform::translation (0.6f, 0.8f));
            g.setColour (juce::Colours::white.withAlpha (0.75f + 0.25f * (float) vf.nz));
            g.fillPath (pip);
        }
    }
}

} // namespace bs
