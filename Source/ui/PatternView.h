#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "ui/PeakCache.h"
#include <optional>
#include <map>
#include <set>

namespace bs
{

/**
    Editor del patron. Dos vistas:
      - Onda: los golpes uno detras de otro, como un sample troceado.
      - Carriles: una fila por instrumento.

    Raton:
      arrastrar golpe          mover (se ajusta a la cuadricula; encima de otro = intercambio)
      Alt + arrastrar          duplicar
      Mayus + arrastrar golpe  volumen del golpe
      Ctrl + clic              anadir/quitar de la seleccion
      arrastrar en vacio       seleccion por recuadro
      arrastrar en la regla    marcar zona de trabajo (tambien Mayus + arrastrar en vacio)
      doble clic golpe         borrar      doble clic regla: zona = todo
      clic derecho golpe       cambiar tipo de sonido
    Teclado: Supr, Ctrl+Z, Ctrl+Y, Ctrl+A, Esc, Ctrl+0 (quitar zoom).
    Rueda: Ctrl + rueda = zoom; rueda = desplazarse cuando hay zoom.
*/
class PatternView : public juce::Component,
                    public juce::TooltipClient,
                    private juce::Timer
{
public:
    explicit PatternView (BeatShufflerProcessor&);

    /** Fundido entre la vista anterior y la nueva (al cambiar Onda / Carriles). */
    void startViewTransition();
    void resetZoom();
    bool isZoomed() const;

    /** Avisar cuando cambia la sesion (grabacion, analisis, edicion, deshacer). */
    void sessionChanged();
    /** Cursor de reproduccion en negras (posicion que suena), o negativo para ocultarlo. */
    void setPlayhead (double loopQuarters);

    void deleteSelection();
    void selectAll();
    void clearSelection();
    bool hasSelectedHits() const              { return ! selection.empty(); }
    const std::vector<int>& getSelectedHits() const { return selection; }

    void paint (juce::Graphics&) override;
    void lookAndFeelChanged() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    juce::String getTooltip() override;

    std::function<void()> onSelectionChanged;

private:
    struct HitGeometry
    {
        int id;
        int sliceIndex;
        DrumClass cls;
        float gain;
        juce::Rectangle<float> rect;
        double start = 0.0;      // posicion que suena (negras), para iluminarlo al sonar
    };

    void timerCallback() override;
    double visibleLength() const;
    void setVisibleRange (double start, double length);
    void beginPatternAnimation (const std::vector<HitGeometry>& before, const std::vector<HitGeometry>& after);
    float animationProgress() const;

    enum class DragMode { None, Move, Gain, RubberBand, Region };

    struct LaneButtons { juce::Rectangle<float> mute, solo, lock; };
    LaneButtons getLaneButtons (int laneIndex) const;

    bool isLanes() const;
    double loopLength() const;
    juce::Rectangle<float> getRulerArea() const;
    juce::Rectangle<float> getContentArea() const;
    juce::Rectangle<float> getLaneLabelArea() const;
    float quarterToX (double visualQuarters) const;
    double xToLogical (float x) const;
    int laneIndexAt (float y) const;
    juce::Rectangle<float> getLaneBounds (int laneIndex) const;

    const Pattern& displayedPattern() const;
    std::vector<HitGeometry> layoutHits (const Pattern&) const;
    int hitAt (juce::Point<float>) const;
    bool isSelected (int id) const;
    void setSelection (std::vector<int> ids);
    void showRelabelMenu (int sliceIndex);

    /** Vuelve a dibujarlo todo; el cursor no pasa por aqui, solo pinta lo que cambia. */
    void redraw();
    void repaintLive();
    double flashLength() const;
    void paintStatic (juce::Graphics&);
    void paintLive (juce::Graphics&);
    void paintGrid (juce::Graphics&) const;
    void paintRuler (juce::Graphics&) const;
    void paintLaneLabels (juce::Graphics&) const;
    void paintHit (juce::Graphics&, const HitGeometry&, float displayGain) const;

    BeatShufflerProcessor& processor;
    PeakCache peaks, layerPeaks;
    std::vector<DrumClass> lanes;
    std::vector<int> selection;

    std::optional<Pattern> preview;
    std::vector<int> previewSelection;

    DragMode dragMode = DragMode::None;
    bool dragged = false;
    juce::Point<float> dragStart;
    double dragStartLogical = 0.0;
    int dragStartLane = 0;
    Pattern dragBase;
    double regionAnchor = 0.0;
    juce::Rectangle<float> rubberBand;
    std::vector<int> selectionBeforeRubber;

    int hoveredId = -1;
    double playhead = -1.0;

    // Zoom: tramo visible del loop (negras). visibleLen <= 0 = todo el loop.
    double visibleStart = 0.0, visibleLen = 0.0;

    // Animacion al cambiar el patron: de donde viene cada golpe y los que se van.
    std::vector<HitGeometry> lastGeometry;
    juce::Image staticLayer;            // todo menos el cursor y los destellos
    bool staticLayerValid = false;
    std::map<int, juce::Rectangle<float>> animFrom;
    std::set<int> fadingIn;
    std::vector<HitGeometry> ghosts;
    juce::uint32 animStart = 0;
    bool animating = false, suppressAnimation = false;
    int lastPatternStamp = -1;

    // Fundido entre vistas
    juce::Image transitionImage;
    juce::uint32 transitionStart = 0;
};

} // namespace bs
