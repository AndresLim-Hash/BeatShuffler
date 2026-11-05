#include "ui/PatternView.h"
#include "dsp/ReferenceLibrary.h"
#include "ui/BeatShufflerLookAndFeel.h"
#include <set>

namespace bs
{

namespace
{
    constexpr float rulerHeight = 20.0f;
    constexpr float laneLabelWidth = 136.0f;
    constexpr float dragThreshold = 3.0f;
}

PatternView::PatternView (BeatShufflerProcessor& p) : processor (p)
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
}

//==============================================================================
void PatternView::sessionChanged()
{
    const auto& session = processor.getSession();

    if (session.recording.isValid())
        peaks.update (*session.recording.audio, session.recording.audio->getNumSamples());

    if (session.recording.layers != nullptr)
        layerPeaks.update (*session.recording.layers, session.recording.layers->getNumSamples());

    // Filas: los tipos de sonido presentes, en orden fijo.
    std::set<int> present;
    for (const auto& s : session.slices)
        if (! s.generated)
            present.insert ((int) s.cls);
    for (const auto& h : session.pattern.hits)    // los toms anadidos, si un fill los usa
        if (juce::isPositiveAndBelow (h.sliceIndex, (int) session.slices.size()))
            present.insert ((int) session.slices[(size_t) h.sliceIndex].cls);

    lanes.clear();
    for (int c : present)
        lanes.push_back ((DrumClass) c);

    // Quitar de la seleccion golpes que ya no existen (deshacer, analisis nuevo...).
    std::vector<int> valid;
    for (int id : selection)
        if (session.pattern.find (id) != nullptr)
            valid.push_back (id);

    if (valid.size() != selection.size())
        setSelection (std::move (valid));

    if (visibleLen > loopLength())
        resetZoom();

    // Si el patron ha cambiado (dado, deshacer, Original...), los golpes se
    // deslizan desde donde estaban. Lo que mueve el usuario con el raton no se anima.
    juce::int64 stamp = (juce::int64) session.pattern.hits.size();
    for (const auto& h : session.pattern.hits)
        stamp = stamp * 31 + h.id * 7 + h.sliceIndex * 13 + (juce::int64) std::llround (h.ppq * 1000.0) + (juce::int64) std::llround (h.gain * 100.0);
    const int patternStamp = (int) (stamp ^ (stamp >> 32));

    if (patternStamp != lastPatternStamp)
    {
        if (! suppressAnimation && ! lastGeometry.empty() && isShowing())
            beginPatternAnimation (lastGeometry, layoutHits (session.pattern));

        lastPatternStamp = patternStamp;
    }

    suppressAnimation = false;
    redraw();
}

void PatternView::setPlayhead (double q)
{
    if (std::abs (q - playhead) > 1.0e-4)
    {
        // Solo lo que cambia: el cursor, donde estaba y donde esta, y los golpes que se iluminan
        repaintLive();
        playhead = q;

        // Con zoom, la vista sigue al cursor pasando pagina.
        if (q >= 0.0 && isZoomed() && dragMode == DragMode::None && (q < visibleStart || q >= visibleStart + visibleLength()))
            setVisibleRange (q, visibleLength());

        repaintLive();
    }
}

void PatternView::redraw()
{
    staticLayerValid = false;
    repaint();
}

void PatternView::lookAndFeelChanged()
{
    redraw();
}

double PatternView::flashLength() const
{
    return 0.25 * juce::jmax (20.0, processor.getHostBpm()) / 60.0;   // negras: el destello dura ~0,25 s
}

void PatternView::repaintLive()
{
    if (playhead < 0.0)
        return;

    const auto content = getContentArea();
    const int reach = 12;   // el brillo del cursor
    repaint (juce::Rectangle<int> ((int) quarterToX (playhead) - reach, (int) content.getY() - 6, 2 * reach, (int) content.getHeight() + 8));

    const double length = loopLength(), flash = flashLength();
    for (const auto& hit : lastGeometry)
    {
        double age = playhead - hit.start;
        if (age < 0.0)
            age += length;
        if (age < flash)
            repaint (hit.rect.expanded (14.0f).getSmallestIntegerContainer());
    }
}

//==============================================================================
bool PatternView::isLanes() const
{
    return processor.getViewMode() == BeatShufflerProcessor::ViewMode::Lanes && ! lanes.empty();
}

double PatternView::loopLength() const
{
    const auto& rec = processor.getSession().recording;
    return rec.isValid() ? rec.lengthInQuarters() : 16.0;
}

juce::Rectangle<float> PatternView::getLaneLabelArea() const
{
    auto r = getLocalBounds().toFloat().reduced (10.0f, 8.0f).withTrimmedTop (rulerHeight);
    return isLanes() ? r.withWidth (laneLabelWidth) : r.withWidth (0.0f);
}

juce::Rectangle<float> PatternView::getContentArea() const
{
    auto r = getLocalBounds().toFloat().reduced (10.0f, 8.0f).withTrimmedTop (rulerHeight);
    return isLanes() ? r.withTrimmedLeft (laneLabelWidth) : r;
}

juce::Rectangle<float> PatternView::getRulerArea() const
{
    const auto c = getContentArea();
    return { c.getX(), c.getY() - rulerHeight, c.getWidth(), rulerHeight };
}

double PatternView::visibleLength() const
{
    return visibleLen > 0.0 ? juce::jmin (visibleLen, loopLength()) : loopLength();
}

bool PatternView::isZoomed() const
{
    return visibleLength() < loopLength() - 1.0e-6;
}

void PatternView::setVisibleRange (double start, double length)
{
    const double total = loopLength();
    length = juce::jlimit (juce::jmin (1.0, total), total, length);
    visibleLen = length >= total - 1.0e-6 ? 0.0 : length;
    visibleStart = juce::jlimit (0.0, total - length, start);
    redraw();
}

void PatternView::resetZoom()
{
    setVisibleRange (0.0, loopLength());
}

float PatternView::quarterToX (double q) const
{
    const auto c = getContentArea();
    return c.getX() + (float) ((q - visibleStart) / visibleLength()) * c.getWidth();
}

double PatternView::xToLogical (float x) const
{
    const auto c = getContentArea();
    const double visual = juce::jlimit (0.0, loopLength(), visibleStart + (double) ((x - c.getX()) / c.getWidth()) * visibleLength());
    return processor.getGroove().unwarp (visual);
}

void PatternView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const double total = loopLength();

    if (e.mods.isCommandDown())
    {
        // Zoom alrededor del raton: lo que esta bajo el puntero se queda quieto.
        const auto c = getContentArea();
        const double anchorFraction = juce::jlimit (0.0, 1.0, (double) ((e.position.x - c.getX()) / c.getWidth()));
        const double anchor = visibleStart + anchorFraction * visibleLength();
        const double factor = std::pow (0.8, (double) wheel.deltaY * 4.0);
        const double newLength = juce::jlimit (juce::jmin (1.0, total), total, visibleLength() * factor);
        setVisibleRange (anchor - anchorFraction * newLength, newLength);
        return;
    }

    if (isZoomed())
    {
        const double delta = (std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? -wheel.deltaX : -wheel.deltaY);
        setVisibleRange (visibleStart + delta * visibleLength() * 0.6, visibleLength());
        return;
    }

    Component::mouseWheelMove (e, wheel);
}

//==============================================================================
void PatternView::startViewTransition()
{
    if (! isShowing() || getWidth() <= 0)
        return;

    transitionImage = createComponentSnapshot (getLocalBounds(), true,
                                               juce::Component::getApproximateScaleFactorForComponent (this));
    transitionStart = juce::Time::getMillisecondCounter();
    startTimerHz (60);
}

void PatternView::beginPatternAnimation (const std::vector<HitGeometry>& before, const std::vector<HitGeometry>& after)
{
    animFrom.clear();
    fadingIn.clear();
    ghosts.clear();

    std::map<int, const HitGeometry*> old;
    for (const auto& b : before)
        old[b.id] = &b;

    std::set<int> stillThere;
    for (const auto& a : after)
        stillThere.insert (a.id);

    // Golpes que desaparecen: candidatos para "deslizarse" hasta un golpe nuevo del mismo sonido.
    std::vector<const HitGeometry*> removed;
    for (const auto& b : before)
        if (stillThere.count (b.id) == 0)
            removed.push_back (&b);

    std::set<const HitGeometry*> used;
    const double loop = loopLength();

    for (const auto& a : after)
    {
        if (auto it = old.find (a.id); it != old.end())
        {
            if (it->second->rect != a.rect)
                animFrom[a.id] = it->second->rect;
            continue;
        }

        const HitGeometry* best = nullptr;
        double bestDistance = loop * 0.5;
        for (const auto* r : removed)
        {
            if (used.count (r) != 0 || r->cls != a.cls)
                continue;
            const double d = std::abs (r->start - a.start);
            const double circular = juce::jmin (d, loop - d);
            if (circular < bestDistance) { bestDistance = circular; best = r; }
        }

        if (best != nullptr)
        {
            animFrom[a.id] = best->rect;
            used.insert (best);
        }
        else
        {
            fadingIn.insert (a.id);
        }
    }

    for (const auto* r : removed)
        if (used.count (r) == 0)
            ghosts.push_back (*r);

    if (animFrom.empty() && fadingIn.empty() && ghosts.empty())
        return;

    animStart = juce::Time::getMillisecondCounter();
    animating = true;
    startTimerHz (60);
}

float PatternView::animationProgress() const
{
    if (! animating)
        return 1.0f;

    const float t = juce::jlimit (0.0f, 1.0f, (float) (juce::Time::getMillisecondCounter() - animStart) / 300.0f);
    return 1.0f - std::pow (1.0f - t, 3.0f);   // sale rapido y frena al llegar
}

void PatternView::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();

    if (animating && now - animStart >= 300)
    {
        animating = false;
        animFrom.clear();
        fadingIn.clear();
        ghosts.clear();
    }

    if (transitionImage.isValid() && now - transitionStart >= 220)
        transitionImage = {};

    redraw();

    if (! animating && ! transitionImage.isValid())
        stopTimer();
}

int PatternView::laneIndexAt (float y) const
{
    if (! isLanes())
        return 0;

    const auto c = getContentArea();
    return juce::jlimit (0, (int) lanes.size() - 1, (int) ((y - c.getY()) / c.getHeight() * (float) lanes.size()));
}

juce::Rectangle<float> PatternView::getLaneBounds (int laneIndex) const
{
    const auto c = getContentArea();

    if (! isLanes())
        return c;

    const float h = c.getHeight() / (float) lanes.size();
    return { c.getX(), c.getY() + h * (float) laneIndex, c.getWidth(), h };
}

const Pattern& PatternView::displayedPattern() const
{
    return preview.has_value() ? *preview : processor.getPattern();
}

bool PatternView::isSelected (int id) const
{
    const auto& sel = preview.has_value() && dragMode == DragMode::Move ? previewSelection : selection;
    return std::find (sel.begin(), sel.end(), id) != sel.end();
}

void PatternView::setSelection (std::vector<int> ids)
{
    selection = std::move (ids);
    redraw();

    if (onSelectionChanged)
        onSelectionChanged();
}

//==============================================================================
std::vector<PatternView::HitGeometry> PatternView::layoutHits (const Pattern& pattern) const
{
    const auto& session = processor.getSession();
    const auto& slices = session.slices;
    const auto& rec = session.recording;
    std::vector<HitGeometry> out;

    if (! rec.isValid())
        return out;

    const double length = loopLength();
    const double spq = rec.samplesPerQuarter();
    const auto& groove = processor.getGroove();
    const bool lanesMode = isLanes();

    struct Item { const PatternHit* hit; double start; int lane; };
    std::vector<Item> items;

    for (const auto& h : pattern.hits)
    {
        if (! juce::isPositiveAndBelow (h.sliceIndex, (int) slices.size()))
            continue;

        int lane = 0;

        if (lanesMode)
        {
            const auto it = std::find (lanes.begin(), lanes.end(), slices[(size_t) h.sliceIndex].cls);
            lane = (int) std::distance (lanes.begin(), it);
            if (lane >= (int) lanes.size())
                continue;
        }

        double start = std::fmod (groove.warp (h.ppq), length);
        if (start < 0.0)
            start += length;

        items.push_back ({ &h, start, lane });
    }

    std::sort (items.begin(), items.end(), [] (const Item& a, const Item& b) { return a.start < b.start; });

    // Cada golpe se dibuja hasta el golpe siguiente de la grabacion (de cualquier tipo). Con stems
    // continuos su audio sigue hasta el siguiente de su tipo, y dibujado entero tapaba el hueco
    // entre golpes de su fila (un clic ahi ya no empezaba la seleccion por recuadro).
    std::vector<juce::int64> starts;
    for (const auto& s : slices)
        if (! s.generated)
            starts.push_back (s.start);
    std::sort (starts.begin(), starts.end());
    auto drawnLength = [&] (const Slice& s)
    {
        const auto next = std::upper_bound (starts.begin(), starts.end(), s.start);
        return next != starts.end() ? juce::jmin (s.length, *next - s.start) : s.length;
    };

    const float minWidth = 4.0f;

    for (size_t i = 0; i < items.size(); ++i)
    {
        const auto& it = items[i];
        const auto& slice = slices[(size_t) it.hit->sliceIndex];
        double visibleLength = (double) drawnLength (slice) / spq;

        // Se dibuja hasta el siguiente golpe que lo corta: cualquiera en la vista
        // de onda; en carriles, el siguiente de la misma fila si ese sonido se corta.
        const bool cutsInLane = getInfo (slice.cls).chokeGroup > 0;

        for (size_t j = i + 1; j < items.size(); ++j)
        {
            if (items[j].start <= it.start + 1.0e-9)
                continue;

            if (! lanesMode || (cutsInLane && items[j].lane == it.lane))
            {
                visibleLength = juce::jmin (visibleLength, items[j].start - it.start);
                break;
            }
        }

        visibleLength = juce::jmin (visibleLength, length - it.start);

        const auto laneBounds = getLaneBounds (it.lane);
        const float x0 = quarterToX (it.start);
        const float w = juce::jmax (minWidth, quarterToX (it.start + visibleLength) - x0);
        const auto rect = juce::Rectangle<float> (x0, laneBounds.getY() + 2.0f, w, laneBounds.getHeight() - 4.0f);

        out.push_back ({ it.hit->id, it.hit->sliceIndex, slice.cls, it.hit->gain, rect, it.start });
    }

    // Los seleccionados se dibujan encima.
    std::stable_partition (out.begin(), out.end(), [this] (const HitGeometry& g) { return ! isSelected (g.id); });
    return out;
}

int PatternView::hitAt (juce::Point<float> p) const
{
    const auto geometry = layoutHits (displayedPattern());

    for (auto it = geometry.rbegin(); it != geometry.rend(); ++it)
        if (it->rect.contains (p))
            return it->id;

    return -1;
}

//==============================================================================
void PatternView::paint (juce::Graphics& g)
{
    // Mientras algo se anima o se arrastra se dibuja todo; si no, el fondo ya dibujado y encima lo que se mueve.
    // Antes, con el patron sonando, se redibujaba cada golpe 60 veces por segundo.
    if (animating || transitionImage.isValid() || dragged)
    {
        staticLayerValid = false;
        paintStatic (g);
    }
    else
    {
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const int width = juce::roundToInt ((float) getWidth() * scale), height = juce::roundToInt ((float) getHeight() * scale);

        if (! staticLayerValid || staticLayer.getWidth() != width || staticLayer.getHeight() != height)
        {
            staticLayer = juce::Image (juce::Image::ARGB, juce::jmax (1, width), juce::jmax (1, height), true);
            juce::Graphics layer (staticLayer);
            layer.addTransform (juce::AffineTransform::scale (scale));
            paintStatic (layer);
            staticLayerValid = true;
        }

        g.drawImageTransformed (staticLayer, juce::AffineTransform::scale ((float) getWidth() / (float) staticLayer.getWidth(),
                                                                           (float) getHeight() / (float) staticLayer.getHeight()));
    }

    paintLive (g);
}

void PatternView::paintStatic (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();

    // Es opaca, para que cada movimiento del cursor no repinte tambien la ventana de debajo: las esquinas
    // llevan el mismo fondo que hay detras.
    if (const auto* parent = getParentComponent())
        g.setGradientFill (juce::ColourGradient (Palette::bgTop, 0.0f, (float) -getY(),
                                                 Palette::bgBottom, 0.0f, (float) (parent->getHeight() - getY()), false));
    else
        g.setColour (Palette::bgBottom);
    g.fillAll();

    g.setGradientFill (juce::ColourGradient (Palette::panel.brighter (0.05f), 0.0f, 0.0f,
                                             Palette::panel.darker (0.35f), 0.0f, bounds.getBottom(), false));
    g.fillRoundedRectangle (bounds, 10.0f);
    g.setColour (Palette::panelEdge);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 10.0f, 1.0f);

    if (! processor.getSession().recording.isValid())
        return;

    const auto& session = processor.getSession();
    const auto content = getContentArea();
    const double length = loopLength();
    const auto& groove = processor.getGroove();

    {
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (content.toNearestInt());
        paintGrid (g);
    }

    paintLaneLabels (g);

    auto geometry = layoutHits (displayedPattern());
    const float displayGain = 1.0f / juce::jlimit (0.05f, 1.0f, peaks.getMaxAbs() * 1.05f);

    {
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (content.toNearestInt());

        // Zona de trabajo
        if (session.hasSelection())
        {
            const float x0 = quarterToX (groove.warp (session.selectionStart));
            const float x1 = quarterToX (juce::jmin (length, groove.warp (session.selectionEnd)));
            const auto band = juce::Rectangle<float> (x0, content.getY(), x1 - x0, content.getHeight());
            g.setColour (Palette::accent.withAlpha (0.07f));
            g.fillRect (band);
            g.setColour (Palette::accent.withAlpha (0.6f));
            g.drawVerticalLine ((int) x0, content.getY(), content.getBottom());
            g.drawVerticalLine ((int) x1, content.getY(), content.getBottom());
        }

        // Transicion del dado: los golpes viajan desde donde estaban; los
        // nuevos aparecen y los que se van se desvanecen.
        const float progress = animationProgress();

        if (animating)
        {
            for (const auto& ghost : ghosts)
            {
                const auto colour = classColour (ghost.cls);
                g.setColour (colour.withAlpha (0.25f * (1.0f - progress)));
                g.fillRoundedRectangle (ghost.rect, 3.0f);
                g.setColour (colour.withAlpha (0.6f * (1.0f - progress)));
                g.drawRoundedRectangle (ghost.rect, 3.0f, 1.0f);
            }
        }

        for (auto hit : geometry)
        {
            float alpha = 1.0f;

            if (animating)
            {
                if (auto it = animFrom.find (hit.id); it != animFrom.end())
                {
                    const auto& from = it->second;
                    hit.rect = { from.getX() + (hit.rect.getX() - from.getX()) * progress,
                                 from.getY() + (hit.rect.getY() - from.getY()) * progress,
                                 from.getWidth() + (hit.rect.getWidth() - from.getWidth()) * progress,
                                 from.getHeight() + (hit.rect.getHeight() - from.getHeight()) * progress };
                }
                else if (fadingIn.count (hit.id) != 0)
                {
                    alpha = progress;
                }
            }

            if (alpha < 0.999f)
            {
                g.beginTransparencyLayer (alpha);
                paintHit (g, hit, displayGain);
                g.endTransparencyLayer();
            }
            else
            {
                paintHit (g, hit, displayGain);
            }
        }
    }

    if (! animating)
        lastGeometry = geometry;

    {
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (getRulerArea().toNearestInt());
        paintRuler (g);
    }

    // Recuadro de seleccion
    if (dragMode == DragMode::RubberBand && dragged)
    {
        g.setColour (Palette::accent.withAlpha (0.1f));
        g.fillRect (rubberBand);
        g.setColour (Palette::accent.withAlpha (0.7f));
        g.drawRect (rubberBand, 1.0f);
    }
}

void PatternView::paintLive (juce::Graphics& g)
{
    if (! processor.getSession().recording.isValid())
        return;

    const auto content = getContentArea();

    if (playhead >= 0.0)
    {
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (content.toNearestInt());

        // Golpes que se iluminan al sonar: un destello que se apaga en ~0,25 s.
        const double length = loopLength(), flash = flashLength();
        const auto& mix = processor.getMixState();

        for (const auto& hit : lastGeometry)
        {
            if (! mix.isAudible (hit.cls))
                continue;

            double age = playhead - hit.start;
            if (age < 0.0)
                age += length;

            if (age >= flash)
                continue;

            const float glow = (float) std::pow (1.0 - age / flash, 2.0);
            const auto colour = classColour (hit.cls);
            g.setColour (colour.withAlpha (0.35f * glow));
            g.fillRoundedRectangle (hit.rect, 3.0f);

            // Dos trazos bastan: esto se dibuja en cada golpe que suena, 60 veces por segundo
            g.setColour (colour.brighter (0.4f).withAlpha (0.25f * glow));
            g.drawRoundedRectangle (hit.rect, 3.0f, 1.5f + 6.0f * glow);
            g.setColour (colour.brighter (0.4f).withAlpha (glow));
            g.drawRoundedRectangle (hit.rect.reduced (0.5f), 3.0f, 1.5f);
        }
    }

    // Cursor
    if (playhead >= 0.0)
    {
        const float x = quarterToX (playhead);
        if (x >= content.getX() - 1.0f && x <= content.getRight() + 1.0f)
        {
            juce::Path head;
            head.startNewSubPath (x, content.getY() - 4.0f);
            head.lineTo (x, content.getBottom());
            strokeWithGlow (g, head, Palette::accent, 1.5f, 7.0f);
        }
    }

    // Fundido desde la vista anterior (Onda <-> Carriles)
    if (transitionImage.isValid())
    {
        const float t = (float) (juce::Time::getMillisecondCounter() - transitionStart) / 220.0f;
        if (t < 1.0f)
        {
            g.setOpacity (1.0f - t);
            g.drawImage (transitionImage, getLocalBounds().toFloat());
            g.setOpacity (1.0f);
        }
    }
}

void PatternView::paintGrid (juce::Graphics& g) const
{
    const auto& rec = processor.getSession().recording;
    const auto content = getContentArea();
    const auto& groove = processor.getGroove();
    const double length = loopLength();
    const double qpb = rec.quartersPerBar();

    // Lineas de la cuadricula (con swing), solo si no quedan demasiado juntas.
    const double step = groove.step();

    if (step > 0.0 && quarterToX (step) - quarterToX (0.0) >= 5.0f)
    {
        g.setColour (Palette::panelEdge.withAlpha (0.35f));
        for (double q = step; q < length - 1.0e-9; q += step)
            g.drawVerticalLine ((int) quarterToX (groove.warp (q)), content.getY(), content.getBottom());
    }

    for (int q = 0; q <= (int) std::round (length); ++q)
    {
        const bool isBar = std::fmod ((double) q, qpb) < 1.0e-6;
        g.setColour (isBar ? Palette::panelEdge.brighter (0.4f) : Palette::panelEdge.withAlpha (0.8f));
        g.drawVerticalLine ((int) quarterToX (q), content.getY(), content.getBottom());
    }

    if (isLanes())
    {
        g.setColour (Palette::panelEdge.withAlpha (0.7f));
        for (int i = 1; i < (int) lanes.size(); ++i)
            g.drawHorizontalLine ((int) getLaneBounds (i).getY(), getLaneLabelArea().getX(), content.getRight());
    }
    else
    {
        g.setColour (Palette::panelEdge.withAlpha (0.5f));
        g.drawHorizontalLine ((int) content.getCentreY(), content.getX(), content.getRight());
    }
}

void PatternView::paintRuler (juce::Graphics& g) const
{
    const auto& session = processor.getSession();
    const auto ruler = getRulerArea();
    const double qpb = session.recording.quartersPerBar();
    const double length = loopLength();
    const auto& groove = processor.getGroove();

    g.setColour (Palette::bgBottom.withAlpha (0.35f));
    g.fillRect (ruler);

    if (session.hasSelection())
    {
        const float x0 = quarterToX (groove.warp (session.selectionStart));
        const float x1 = quarterToX (juce::jmin (length, groove.warp (session.selectionEnd)));
        g.setColour (Palette::accent.withAlpha (0.45f));
        g.fillRoundedRectangle (juce::Rectangle<float> (x0, ruler.getY() + 3.0f, x1 - x0, ruler.getHeight() - 6.0f), 3.0f);
    }

    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    const int numBars = (int) std::round (length / qpb);
    const bool showBeats = quarterToX (1.0) - quarterToX (0.0) > 70.0f;   // con zoom: tambien los tiempos

    for (int b = 0; b < numBars; ++b)
    {
        const float x = quarterToX (b * qpb);
        g.setColour (Palette::textDim.brighter (0.2f));
        g.drawText (juce::String (b + 1), juce::Rectangle<float> (x + 4.0f, ruler.getY(), 30.0f, ruler.getHeight()),
                    juce::Justification::centredLeft, false);
        g.setColour (Palette::panelEdge.brighter (0.4f));
        g.drawVerticalLine ((int) x, ruler.getY() + 4.0f, ruler.getBottom());

        if (showBeats)
        {
            g.setFont (juce::FontOptions (10.0f));
            for (int beat = 1; beat < (int) std::round (qpb); ++beat)
            {
                const float bx = quarterToX (b * qpb + beat);
                g.setColour (Palette::textDim.withAlpha (0.7f));
                g.drawText (juce::String (b + 1) + "." + juce::String (beat + 1),
                            juce::Rectangle<float> (bx + 3.0f, ruler.getY(), 40.0f, ruler.getHeight()),
                            juce::Justification::centredLeft, false);
                g.setColour (Palette::panelEdge);
                g.drawVerticalLine ((int) bx, ruler.getY() + 9.0f, ruler.getBottom());
            }
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        }
    }

    // Con zoom: barra fina que indica que parte del loop se ve.
    if (isZoomed())
    {
        const float x0 = ruler.getX() + (float) (visibleStart / length) * ruler.getWidth();
        const float w = (float) (visibleLength() / length) * ruler.getWidth();
        g.setColour (Palette::panelEdge.withAlpha (0.6f));
        g.fillRoundedRectangle (ruler.withHeight (3.0f), 1.5f);
        g.setColour (Palette::accent.withAlpha (0.8f));
        g.fillRoundedRectangle (juce::Rectangle<float> (x0, ruler.getY(), w, 3.0f), 1.5f);

        g.setColour (Palette::textDim);
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText ("ZOOM x" + juce::String (length / visibleLength(), 1) + "  (Ctrl+0)", ruler.withTrimmedRight (6.0f),
                    juce::Justification::centredRight, false);
    }
}

void PatternView::paintLaneLabels (juce::Graphics& g) const
{
    if (! isLanes())
        return;

    const auto labels = getLaneLabelArea();
    const auto& pattern = displayedPattern();
    const auto& slices = processor.getSession().slices;
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));

    for (int i = 0; i < (int) lanes.size(); ++i)
    {
        const auto lane = getLaneBounds (i);
        const auto row = juce::Rectangle<float> (labels.getX(), lane.getY(), labels.getWidth() - 6.0f, lane.getHeight());
        const auto colour = classColour (lanes[(size_t) i]);

        int count = 0;
        for (const auto& h : pattern.hits)
            if (PatternOps::laneOf (h, slices) == lanes[(size_t) i])
                ++count;

        const auto cls = lanes[(size_t) i];
        const bool locked = processor.getGeneratorSettings().isLocked (cls);
        const auto& mix = processor.getMixState();
        const bool audible = mix.isAudible (cls);

        g.setColour (colour.withAlpha (audible ? 0.08f : 0.03f));
        g.fillRoundedRectangle (row.reduced (0.0f, 1.5f), 5.0f);
        g.setColour (colour.withAlpha (audible ? 1.0f : 0.35f));
        g.fillRoundedRectangle (row.withWidth (3.0f).reduced (0.0f, 4.0f), 1.5f);

        // Botones M (mute), S (solo) y candado (el dado no toca la fila)
        const auto buttons = getLaneButtons (i);

        auto drawToggle = [&g] (juce::Rectangle<float> r, const char* text, bool on, juce::Colour onColour)
        {
            g.setColour (on ? onColour : Palette::panel.brighter (0.12f));
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (on ? onColour.brighter (0.3f) : Palette::panelEdge.brighter (0.3f));
            g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
            g.setColour (on ? juce::Colour (0xff0b0d12) : Palette::textDim);
            g.setFont (juce::FontOptions (juce::jmin (11.0f, r.getHeight() * 0.7f), juce::Font::bold));
            g.drawText (text, r, juce::Justification::centred, false);
        };

        drawToggle (buttons.mute, "M", mix.isMuted (cls), juce::Colour (0xffffb02e));
        drawToggle (buttons.solo, "S", mix.isSolo (cls), Palette::accent);
        drawLock (g, buttons.lock.reduced (1.0f), locked, locked ? Palette::text : Palette::textDim.withAlpha (0.4f));

        const bool tall = row.getHeight() > 30.0f;
        const auto nameArea = row.withTrimmedLeft (9.0f).withRight (buttons.mute.getX() - 2.0f);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        g.setColour (Palette::text.withAlpha (audible ? 1.0f : 0.45f));
        g.drawFittedText (getInfo (cls).name, nameArea.toNearestInt(),
                          tall ? juce::Justification::bottomLeft : juce::Justification::centredLeft, 1);

        if (tall)
        {
            g.setColour (Palette::textDim);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String (count) + (count == 1 ? " golpe" : " golpes"),
                        nameArea.withTrimmedBottom (row.getHeight() * 0.5f + 1.0f),
                        juce::Justification::bottomLeft, false);
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        }
    }
}

void PatternView::paintHit (juce::Graphics& g, const HitGeometry& hit, float displayGain) const
{
    const auto& session = processor.getSession();
    const auto& slice = session.slices[(size_t) hit.sliceIndex];
    const auto colour = classColour (hit.cls);
    const bool selected = isSelected (hit.id);
    const bool hovered = hit.id == hoveredId;
    const bool locked = processor.getGeneratorSettings().isLocked (hit.cls);
    const bool audible = processor.getMixState().isAudible (hit.cls);
    const auto r = hit.rect;

    // Carril en mute (o fuera del solo): se ve apagado.
    juce::Graphics::ScopedSaveState dim (g);
    if (! audible)
        g.beginTransparencyLayer (0.3f);

    g.setColour (colour.withAlpha (selected ? 0.30f : hovered ? 0.18f : 0.09f));
    g.fillRoundedRectangle (r, 3.0f);

    if (locked && r.getWidth() >= 18.0f && r.getHeight() >= 18.0f)
        drawLock (g, juce::Rectangle<float> (r.getRight() - 14.0f, r.getY() + 3.0f, 10.0f, 10.0f), true, colour.withAlpha (0.8f));

    // Mini forma de onda del recorte (escalada con su volumen)
    const double samplesPerPixel = session.recording.samplesPerQuarter() * visibleLength() / getContentArea().getWidth();
    const float midY = r.getCentreY();
    const float halfH = (r.getHeight() * 0.5f - 2.0f) * displayGain * hit.gain;
    const auto waveColour = colour.interpolatedWith (Palette::text, 0.15f);
    const int width = (int) r.getWidth();

    for (int px = 0; px < width; ++px)
    {
        const double s0 = (double) slice.audioStart() + px * samplesPerPixel;
        if (s0 >= (double) (slice.audioStart() + slice.length))
            break;

        const auto range = (slice.isLayer() ? layerPeaks : peaks).getRange (s0, s0 + samplesPerPixel);
        const float yTop = juce::jmax (r.getY(), midY - range.getEnd() * halfH);
        const float yBot = juce::jmin (r.getBottom(), midY - range.getStart() * halfH);
        g.setColour (waveColour.withAlpha (selected ? 1.0f : 0.85f));
        g.drawVerticalLine ((int) (r.getX() + (float) px), yTop, juce::jmax (yTop + 1.0f, yBot));
    }

    // Borde del ataque
    g.setColour (colour);
    g.fillRect (r.withWidth (1.5f));

    if (selected)
    {
        juce::Path outline;
        outline.addRoundedRectangle (r.reduced (0.5f), 3.0f);
        strokeWithGlow (g, outline, colour, 1.2f, 5.0f);
    }

    // Etiqueta (solo en la vista de onda; en carriles ya la da la fila)
    if (! isLanes() && r.getWidth() >= 26.0f)
    {
        const auto chip = juce::Rectangle<float> (r.getX() + 3.0f, r.getY() + 3.0f, juce::jmin (36.0f, r.getWidth() - 6.0f), 14.0f);
        g.setColour (colour.withAlpha (0.9f));
        g.fillRoundedRectangle (chip, 3.0f);
        g.setColour (juce::Colour (0xff0b0d12));   // texto oscuro sobre la etiqueta de color
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText (getInfo (hit.cls).shortName, chip, juce::Justification::centred, false);
    }

    // Volumen, si no es el original
    if (std::abs (hit.gain - 1.0f) > 0.01f && r.getWidth() >= 52.0f && r.getHeight() >= 30.0f)
    {
        const auto db = hit.gain <= 0.0f ? juce::String ("-inf") : juce::String (juce::Decibels::gainToDecibels (hit.gain), 1);
        g.setColour (Palette::text.withAlpha (0.9f));
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText (db + " dB", r.reduced (4.0f, 3.0f), juce::Justification::bottomRight, false);
    }

    if (! audible)
        g.endTransparencyLayer();
}

PatternView::LaneButtons PatternView::getLaneButtons (int laneIndex) const
{
    const auto labels = getLaneLabelArea();
    const auto lane = getLaneBounds (laneIndex);
    const auto row = juce::Rectangle<float> (labels.getX(), lane.getY(), labels.getWidth() - 6.0f, lane.getHeight());
    const float h = juce::jlimit (10.0f, 18.0f, row.getHeight() - 6.0f);
    const float y = row.getCentreY() - h * 0.5f;
    const float lockX = row.getRight() - h - 2.0f;
    const float soloX = lockX - h - 4.0f;
    const float muteX = soloX - h - 3.0f;
    return { { muteX, y, h, h }, { soloX, y, h, h }, { lockX, y, h, h } };
}

//==============================================================================
void PatternView::mouseMove (const juce::MouseEvent& e)
{
    const int id = hitAt (e.position);

    if (id != hoveredId)
    {
        hoveredId = id;
        redraw();
    }

    setMouseCursor (getRulerArea().contains (e.position) ? juce::MouseCursor::IBeamCursor
                    : id >= 0 ? juce::MouseCursor::DraggingHandCursor
                              : juce::MouseCursor::NormalCursor);
}

void PatternView::mouseExit (const juce::MouseEvent&)
{
    if (hoveredId >= 0)
    {
        hoveredId = -1;
        redraw();
    }
}

void PatternView::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();

    if (! processor.getSession().recording.isValid())
        return;

    dragged = false;
    dragStart = e.position;
    dragMode = DragMode::None;
    const auto& groove = processor.getGroove();

    // Etiqueta de una fila: M (mute), S (solo), candado; en el nombre, seleccionar la fila.
    if (isLanes() && getLaneLabelArea().contains (e.position))
    {
        const int lane = laneIndexAt (e.position.y);
        const auto cls = lanes[(size_t) lane];
        const auto buttons = getLaneButtons (lane);

        if (buttons.mute.expanded (2.0f).contains (e.position))       processor.toggleMute (cls);
        else if (buttons.solo.expanded (2.0f).contains (e.position))  processor.toggleSolo (cls, e.mods.isCommandDown());
        else if (buttons.lock.expanded (2.0f).contains (e.position))  processor.toggleLock (cls);
        else
        {
            std::vector<int> ids;
            for (const auto& h : processor.getPattern().hits)
                if (PatternOps::laneOf (h, processor.getSession().slices) == cls)
                    ids.push_back (h.id);
            setSelection (std::move (ids));
        }

        redraw();
        return;
    }

    if (getRulerArea().contains (e.position) || (e.mods.isShiftDown() && hitAt (e.position) < 0
                                                 && getContentArea().contains (e.position)))
    {
        dragMode = DragMode::Region;
        regionAnchor = juce::jlimit (0.0, loopLength(), groove.snapPosition (xToLogical (e.position.x)));
        return;
    }

    const int id = hitAt (e.position);

    if (e.mods.isPopupMenu())
    {
        if (id >= 0)
            if (const auto* h = processor.getPattern().find (id))
                showRelabelMenu (h->sliceIndex);
        return;
    }

    if (id >= 0)
    {
        if (e.mods.isCommandDown())
        {
            auto ids = selection;
            const auto it = std::find (ids.begin(), ids.end(), id);
            if (it != ids.end()) ids.erase (it);
            else                 ids.push_back (id);
            setSelection (std::move (ids));

            if (! isSelected (id))
                return;
        }
        else if (! isSelected (id))
        {
            setSelection ({ id });
        }

        dragBase = processor.getPattern();
        dragStartLogical = xToLogical (e.position.x);
        dragStartLane = laneIndexAt (e.position.y);
        dragMode = e.mods.isShiftDown() ? DragMode::Gain : DragMode::Move;

        if (! e.mods.isShiftDown() && ! e.mods.isCommandDown())
            if (const auto* h = processor.getPattern().find (id))
                processor.auditionSlice (h->sliceIndex);

        return;
    }

    // Vacio: seleccion por recuadro
    dragMode = DragMode::RubberBand;
    selectionBeforeRubber = e.mods.isCommandDown() ? selection : std::vector<int>();

    if (! e.mods.isCommandDown())
        setSelection ({});
}

void PatternView::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragged && e.position.getDistanceFrom (dragStart) < dragThreshold)
        return;

    dragged = true;
    const auto& session = processor.getSession();
    const auto& groove = processor.getGroove();

    switch (dragMode)
    {
        case DragMode::Move:
        {
            PatternOps::MoveRequest req;
            req.ids = selection;
            req.delta = groove.snapDelta (xToLogical (e.position.x) - dragStartLogical);
            req.duplicate = e.mods.isAltDown();
            req.perLane = isLanes();
            req.loopLength = loopLength();
            req.tolerance = groove.step() > 0.0 ? groove.step() * 0.5 : 0.03;

            if (isLanes())
            {
                const int lane = laneIndexAt (e.position.y);
                if (lane != dragStartLane)
                    req.toLane = lanes[(size_t) lane];
            }

            preview = PatternOps::move (dragBase, session.slices, req, &previewSelection);
            break;
        }

        case DragMode::Gain:
            preview = PatternOps::changeGain (dragBase, selection, (dragStart.y - e.position.y) * 0.1f);
            break;

        case DragMode::RubberBand:
        {
            rubberBand = juce::Rectangle<float> (dragStart, e.position);
            auto ids = selectionBeforeRubber;

            for (const auto& h : layoutHits (processor.getPattern()))
                if (h.rect.intersects (rubberBand) && std::find (ids.begin(), ids.end(), h.id) == ids.end())
                    ids.push_back (h.id);

            setSelection (std::move (ids));
            break;
        }

        case DragMode::Region:
        {
            const double q = juce::jlimit (0.0, loopLength(), groove.snapPosition (xToLogical (e.position.x)));
            processor.setSelection (regionAnchor, q);
            break;
        }

        case DragMode::None:
            break;
    }

    redraw();
}

void PatternView::mouseUp (const juce::MouseEvent& e)
{
    if (dragged && preview.has_value())
    {
        const auto name = dragMode == DragMode::Gain ? "Volumen"
                        : e.mods.isAltDown()        ? "Duplicar"
                                                    : "Mover";
        auto committed = std::move (*preview);
        preview.reset();

        if (dragMode == DragMode::Move)
            setSelection (previewSelection);

        suppressAnimation = true;   // ya se ve donde lo ha soltado el usuario
        processor.applyPatternEdit (committed, name);
    }
    else if (dragMode == DragMode::Region && ! dragged)
    {
        processor.setSelection (0.0, 0.0);   // clic sin arrastrar en la regla: quitar zona
    }

    preview.reset();
    dragMode = DragMode::None;
    dragged = false;
    redraw();
}

void PatternView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (getRulerArea().contains (e.position))
    {
        processor.setSelection (0.0, loopLength());
        return;
    }

    const int id = hitAt (e.position);

    if (id >= 0)
    {
        if (isSelected (id))
            deleteSelection();
        else
            processor.applyPatternEdit (PatternOps::remove (processor.getPattern(), { id }), "Borrar");
    }
}

bool PatternView::keyPressed (const juce::KeyPress& key)
{
    const auto mods = key.getModifiers();

    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
    {
        deleteSelection();
        return true;
    }

    if (mods.isCommandDown() && key.getKeyCode() == 'Z')
    {
        mods.isShiftDown() ? processor.redo() : processor.undo();
        return true;
    }

    if (mods.isCommandDown() && key.getKeyCode() == 'Y')
    {
        processor.redo();
        return true;
    }

    if (mods.isCommandDown() && key.getKeyCode() == '0')
    {
        resetZoom();
        return true;
    }

    if (mods.isCommandDown() && key.getKeyCode() == 'A')
    {
        selectAll();
        return true;
    }

    if (key == juce::KeyPress::escapeKey)
    {
        clearSelection();
        processor.setSelection (0.0, 0.0);
        return true;
    }

    return false;
}

//==============================================================================
void PatternView::deleteSelection()
{
    if (selection.empty())
        return;

    const auto ids = selection;
    setSelection ({});
    processor.applyPatternEdit (PatternOps::remove (processor.getPattern(), ids), "Borrar");
}

void PatternView::selectAll()
{
    std::vector<int> ids;
    for (const auto& h : processor.getPattern().hits)
        ids.push_back (h.id);
    setSelection (std::move (ids));
}

void PatternView::clearSelection()
{
    setSelection ({});
}

void PatternView::showRelabelMenu (int sliceIndex)
{
    const auto& slices = processor.getSession().slices;

    if (! juce::isPositiveAndBelow (sliceIndex, (int) slices.size()))
        return;

    const auto current = slices[(size_t) sliceIndex].cls;
    const int same = processor.countSameSound (sliceIndex);
    juce::PopupMenu menu, all;

    auto addClasses = [current] (juce::PopupMenu& m, int base)
    {
        for (int c = 0; c < numDrumClasses; ++c)
        {
            if (c == (int) DrumClass::Cowbell)
                m.addSeparator();   // bateria arriba, percusion y efectos abajo
            juce::PopupMenu::Item item (getClassName ((DrumClass) c));
            item.itemID = base + c;
            item.isTicked = (DrumClass) c == current;
            item.colour = classColour ((DrumClass) c);
            m.addItem (item);
        }
    };

    // Cambiar todos los golpes del mismo sonido es lo habitual: va primero.
    if (same > 1)
    {
        addClasses (all, 101);
        menu.addSectionHeader ("Tipo de sonido (el plugin aprende de tu correccion)");
        menu.addSubMenu ("Todos los iguales (" + juce::String (same) + " golpes)", all);
        menu.addSeparator();
        menu.addSectionHeader ("Solo este golpe");
    }
    else
    {
        menu.addSectionHeader ("Tipo de sonido (el plugin aprende de tu correccion)");
    }
    addClasses (menu, 1);

    juce::Component::SafePointer<PatternView> safe (this);

    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                        [safe, sliceIndex] (int result)
                        {
                            if (safe == nullptr || result <= 0)
                                return;
                            if (result > 100)
                                safe->processor.setGroupClass (sliceIndex, (DrumClass) (result - 101));
                            else
                                safe->processor.setSliceClass (sliceIndex, (DrumClass) (result - 1));
                        });
}

juce::String PatternView::getTooltip()
{
    const auto* h = processor.getPattern().find (hoveredId);
    const auto& slices = processor.getSession().slices;

    if (h == nullptr || ! juce::isPositiveAndBelow (h->sliceIndex, (int) slices.size()))
        return {};

    const auto& s = slices[(size_t) h->sliceIndex];
    juce::String tip = getClassName (s.cls);

    // Lo que sabe la IA: variante, origen y el sample mas parecido de la biblioteca.
    if (s.variant != DrumVariant::None)
        tip << " (" << getVariantInfo (s.variant).name << ")";
    if (s.electronic >= 0.0f)
        tip << "  |  " << (s.electronic >= 0.5f ? "electronico" : "acustico");
    if (! s.userLabelled && s.confidence > 0.0f)
        tip << "  |  seguridad " << juce::roundToInt (s.confidence * 100.0f) << " %";
    if (const auto& refs = ReferenceLibrary::get(); refs.isLoaded() && juce::isPositiveAndBelow (s.reference, refs.size()))
        tip << "\nSe parece a: " << refs.describe (s.reference);

    if (std::abs (h->gain - 1.0f) > 0.01f)
        tip << "  |  " << (h->gain <= 0.0f ? juce::String ("-inf") : juce::String (juce::Decibels::gainToDecibels (h->gain), 1)) << " dB";

    tip << "\nArrastrar: mover  |  Alt + arrastrar: duplicar  |  Mayus + arrastrar: volumen"
        << "\nDoble clic: borrar  |  Clic derecho: cambiar instrumento";
    return tip;
}

} // namespace bs
