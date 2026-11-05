#include "ui/MainView.h"
#include "dsp/StemSeparator.h"
#include "ui/UserSettings.h"
#include "ui/Logo.h"
#include "export/Exporter.h"

using bs::Palette::accent;
using bs::Palette::textDim;

namespace
{
    constexpr int headerHeight = 64;
    constexpr int controlsHeight = 92;
    constexpr int generatorHeight = 86;
    constexpr int toolbarHeight = 46;
    constexpr int exportHeight = 52;
    constexpr int panelGap = 6;

    void styleCaption (juce::Label& l, const juce::String& text)
    {
        l.setText (text, juce::dontSendNotification);
        l.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        l.setColour (juce::Label::textColourId, textDim);
        l.setJustificationType (juce::Justification::centred);
    }

    /** La ruta de un archivo que llega como texto (una ruta normal o "file:///C:/loop.wav"). */
    juce::File fileFromText (const juce::String& text)
    {
        const auto line = text.trim().upToFirstOccurrenceOf ("\n", false, false).trim().unquoted();

        if (line.startsWithIgnoreCase ("file:"))
            return juce::URL (line).getLocalFile();

        return juce::File::isAbsolutePath (line) ? juce::File (line) : juce::File();
    }

    juce::String formatPosition (double q, double quartersPerBar)
    {
        const int bar = (int) std::floor (q / quartersPerBar + 1.0e-9);
        const double beat = q - bar * quartersPerBar;
        return juce::String (bar + 1) + "." + juce::String (beat + 1.0, std::abs (beat - std::round (beat)) < 1.0e-6 ? 0 : 2);
    }
}

BeatShufflerMainView::BeatShufflerMainView (BeatShufflerProcessor& p)
    : processor (p), patternView (p)
{
    bs::applyTheme (bs::UserSettings::get().getTheme());
    lookAndFeel.refreshColours();
    setLookAndFeel (&lookAndFeel);
    setWantsKeyboardFocus (true);

    // --- Cabecera ------------------------------------------------------------
    settingsButton.onClick = [this] { showSettingsMenu(); };
    helpButton.onClick = [this] { showGuide(); };
    addAndMakeVisible (settingsButton);
    addAndMakeVisible (helpButton);

    // --- Grabacion -----------------------------------------------------------
    recordButton.setTooltip ("Grabar: pulsa y dale a Play en el DAW. Empieza en el siguiente compas. "
                             "Otro clic cancela.");
    meter.setTooltip ("Nivel: IN = lo que entra de la pista; OUT = lo que sale del plugin");
    addAndMakeVisible (meter);
    recordButton.onClick = [this]
    {
        const auto state = processor.getRecorder().getState();

        if (state == bs::SyncRecorder::State::Armed || state == bs::SyncRecorder::State::Recording)
            processor.cancelRecording();
        else
            processor.startRecording();

        refreshFromProcessor();
    };
    addAndMakeVisible (recordButton);

    for (size_t i = 0; i < barButtons.size(); ++i)
    {
        auto& b = barButtons[i];
        b.setButtonText (juce::String (barOptions[i]));
        b.setTooltip ("Grabar " + juce::String (barOptions[i]) + " compases");
        b.onClick = [this, i] { processor.setBars (barOptions[i]); updateBarButtons(); };
        addAndMakeVisible (b);
    }
    styleCaption (barsLabel, "COMPASES");
    addAndMakeVisible (barsLabel);

    sensitivity.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    sensitivity.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    sensitivity.setRange (0.0, 1.0, 0.01);
    sensitivity.setValue (processor.getSensitivity(), juce::dontSendNotification);
    sensitivity.setDoubleClickReturnValue (true, 0.5);
    sensitivity.setTooltip ("Sensibilidad: lo suave que puede ser un golpe para detectarlo.\n"
                            "Mas alta: tambien hats suaves y notas fantasma. Mas baja: solo los golpes claros.\n"
                            "Al cambiarla se vuelve a analizar la grabacion y el patron vuelve al original. Doble clic: centro.");
    sensitivity.onDragEnd = [this] { processor.setSensitivity ((float) sensitivity.getValue()); };
    sensitivity.onValueChange = [this]
    {
        if (! sensitivity.isMouseButtonDown())
            processor.setSensitivity ((float) sensitivity.getValue());
    };
    addAndMakeVisible (sensitivity);
    styleCaption (sensitivityLabel, "SENSIBILIDAD");
    addAndMakeVisible (sensitivityLabel);

    outputKnob.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    outputKnob.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    outputAttachment = std::make_unique<juce::SliderParameterAttachment> (processor.getOutputParameter(), outputKnob);
    outputKnob.setDoubleClickReturnValue (true, 0.0);
    outputKnob.setTooltip ("Salida: volumen de lo que sale del plugin y de lo que exportas. Doble clic: 0 dB.\n"
                           "Fuera de 0 dB los stems exportados dejan de sumar la grabacion.");
    outputKnob.onValueChange = [this]
    {
        outputLabel.setText ("SALIDA " + processor.getOutputParameter().getCurrentValueAsText(), juce::dontSendNotification);
    };
    addAndMakeVisible (outputKnob);
    styleCaption (outputLabel, "SALIDA " + processor.getOutputParameter().getCurrentValueAsText());
    addAndMakeVisible (outputLabel);

    listenPattern.setTooltip ("NUEVO: escuchar tu patron editado, a tempo con el DAW");
    listenInput.setTooltip ("ENTRADA: escuchar la pista original, sin cambios");
    listenPattern.onClick = [this] { processor.setListenMode (BeatShufflerProcessor::ListenMode::Pattern); updateListenButtons(); };
    listenInput.onClick   = [this] { processor.setListenMode (BeatShufflerProcessor::ListenMode::Input);   updateListenButtons(); };
    addAndMakeVisible (listenPattern);
    addAndMakeVisible (listenInput);
    styleCaption (listenLabel, "ESCUCHAR");
    addAndMakeVisible (listenLabel);

    for (int m = 0; m < (int) bs::SeparationMode::Count; ++m)
    {
        auto& b = separationButtons[(size_t) m];
        b.setButtonText (bs::getSeparationName ((bs::SeparationMode) m));
        b.onClick = [this, m] { processor.setSeparation ((bs::SeparationMode) m); updateSeparationButtons(); };
        addAndMakeVisible (b);
    }
    separationButtons[0].setTooltip ("NO: no separa. Si dos instrumentos suenan a la vez (kick + hat), quedan como un solo golpe");
    separationButtons[1].setTooltip ("FAST: separa los instrumentos que suenan a la vez (kick + hat, caja + crash) usando los golpes limpios de tu grabacion. Al instante");
    separationButtons[2].setTooltip (bs::StemSeparator::isModelAvailable()
        ? "HQ: separa con nuestra red neuronal cada instrumento en su pista (kick, caja, toms, hat y platos) a lo largo de todo el loop. La mejor calidad; tarda menos de lo que dura la grabacion"
        : "HQ: falta el archivo del modelo (htdemucs_drums.bsnn). Se usara FAST");
    separationButtons[3].setTooltip ("STEM: la pista es un solo instrumento (solo caja, solo toms, solo hats...). No separa y todos los golpes son de ese instrumento");
    styleCaption (separationLabel, "SEPARAR CAPAS");
    addAndMakeVisible (separationLabel);

    // --- Generador -----------------------------------------------------------
    dice.onRoll = [this] { processor.rollDice(); };
    dice.onCandidates = [this] { processor.makeCandidates (4); };
    addAndMakeVisible (dice);

    for (int m = 0; m < (int) bs::GenMode::Count; ++m)
    {
        auto& b = modeButtons[(size_t) m];
        b.setButtonText (bs::getModeName ((bs::GenMode) m));
        b.onClick = [this, m] { changeGenerator ([m] (auto& s) { s.mode = (bs::GenMode) m; }); };
        addAndMakeVisible (b);
    }
    modeButtons[0].setTooltip ("VARIACION: cambia el ritmo del patron. Con un genero, sigue sus ritmos tipicos");
    modeButtons[1].setTooltip ("FILL: crea un fill al final de la zona (o del loop), solo con los instrumentos que grabaste");
    modeButtons[2].setTooltip ("CAOS: mezcla los golpes libremente, sin reglas de genero");
    styleCaption (modeLabel, "MODO");
    addAndMakeVisible (modeLabel);

    {
        juce::String section;
        for (int s = 0; s < (int) bs::StyleId::Count; ++s)
        {
            const auto& st = bs::getStyle ((bs::StyleId) s);
            if (bs::getPendingReason ((bs::StyleId) s) != nullptr)
                continue;
            if (section != st.category && juce::String (st.category).isNotEmpty())
            {
                section = st.category;
                styleBox.addSectionHeading (section);
            }
            styleBox.addItem (bs::getStyleName ((bs::StyleId) s), s + 1);
        }

        // Pendientes de investigacion: al final y desactivados (un proyecto que ya los usa
        // los sigue mostrando y funcionando; no se pueden elegir de nuevo).
        styleBox.addSectionHeading ("Pendientes de investigacion");
        for (int s = 0; s < (int) bs::StyleId::Count; ++s)
            if (bs::getPendingReason ((bs::StyleId) s) != nullptr)
            {
                styleBox.addItem (bs::getStyleName ((bs::StyleId) s) + " (pendiente)", s + 1);
                styleBox.setItemEnabled (s + 1, false);
            }
    }
    styleBox.setTooltip ("Genero: el estilo que sigue el dado en VARIACION y FILL. Sin genero: variaciones de lo que grabaste. CAOS no lo usa");
    styleBox.onChange = [this] { changeGenerator ([this] (auto& s) { s.style = (bs::StyleId) (styleBox.getSelectedId() - 1); }); };
    addAndMakeVisible (styleBox);
    styleCaption (styleLabel, "GENERO");
    addAndMakeVisible (styleLabel);

    intensity.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    intensity.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    intensity.setRange (0.0, 1.0, 0.01);
    intensity.setDoubleClickReturnValue (true, 0.5);
    intensity.setTooltip ("Intensidad: cuanto cambia cada tirada. Baja: cerca de lo que grabaste. Alta: mas cambios, adornos y fills mas largos.\n"
                          "En FILL: lo complejo del fill. En CAOS: cuantos golpes se mueven. Sin genero: cuanto se mezcla con otros estilos");
    intensity.onValueChange = [this] { changeGenerator ([this] (auto& s) { s.intensity = (float) intensity.getValue(); }); };
    addAndMakeVisible (intensity);
    styleCaption (intensityLabel, "INTENSIDAD");
    addAndMakeVisible (intensityLabel);

    for (int f = 0; f < (int) bs::FillLength::Count; ++f)
        fillBox.addItem (bs::getFillLengthName ((bs::FillLength) f), f + 1);
    fillBox.setTooltip ("Duracion del fill, al final de la zona (o del loop)");
    fillBox.onChange = [this] { changeGenerator ([this] (auto& s) { s.fillLength = (bs::FillLength) (fillBox.getSelectedId() - 1); }); };
    addAndMakeVisible (fillBox);
    styleCaption (fillLabel, "FILL");
    addAndMakeVisible (fillLabel);

    for (int t = 0; t < (int) bs::TomSource::Count; ++t)
        tomBox.addItem (bs::getTomSourceName ((bs::TomSource) t), t + 1);
    tomBox.setTooltip ("Toms de los fills si tu loop no tiene: Creados suena a tu caja y tu kick; los demas son baterias sampleadas. Si tu loop ya tiene toms, se usan los tuyos");
    tomBox.onChange = [this] { processor.setTomSource ((bs::TomSource) (tomBox.getSelectedId() - 1)); };
    addAndMakeVisible (tomBox);

    for (int source = 0; source < (int) bs::PercSource::Count; ++source)
        if (bs::isPercSourceAvailable ((bs::PercSource) source))
            percBox.addItem (bs::getPercSourceName ((bs::PercSource) source), source + 1);
    percBox.setTooltip ("Percusion de los generos que la llevan (salsa, cumbia, samba, afro...) si tu loop no tiene: suena en el groove y en los fills.\n"
                        "Acustica y Maquina son samples; Creada sale de tus sonidos; Apagada la quita");
    percBox.onChange = [this] { processor.setPercSource ((bs::PercSource) (percBox.getSelectedId() - 1)); };
    addAndMakeVisible (percBox);
    styleCaption (percLabel, "PERCUSION");
    addAndMakeVisible (percLabel);
    styleCaption (tomLabel, "TOMS");
    addAndMakeVisible (tomLabel);

    for (int bars : { 2, 4, 8, 16 })
        evolveBox.addItem (juce::String (bars) + " compases", bars);
    evolveBox.setTooltip ("Cada cuantos compases cambia el patron con EVOLUCIONAR");
    evolveBox.onChange = [this] { changeGenerator ([this] (auto& s) { s.evolveBars = evolveBox.getSelectedId(); }); };
    evolveButton.setTooltip ("EVOLUCIONAR: mientras suena, el dado tira solo cada N compases (al empezar el compas)");
    evolveButton.onClick = [this] { changeGenerator ([] (auto& s) { s.evolve = ! s.evolve; }); };
    evolveButton.setColour (juce::TextButton::buttonOnColourId, bs::Palette::accent2);
    addAndMakeVisible (evolveBox);
    addAndMakeVisible (evolveButton);
    styleCaption (evolveLabel, "EN DIRECTO");
    addAndMakeVisible (evolveLabel);

    candidatesBar.onAudition = [this] (int i) { processor.auditionCandidate (i); };
    candidatesBar.onAccept = [this] { processor.acceptCandidate(); };
    candidatesBar.onCancel = [this] { processor.cancelCandidates(); };
    addChildComponent (candidatesBar);

    legend.onToggleLock = [this] (bs::DrumClass c) { processor.toggleLock (c); };

    // --- Barra de edicion ----------------------------------------------------
    viewWave.setTooltip ("ONDA: todos los golpes en una sola linea");
    viewLanes.setTooltip ("CARRILES: una fila por instrumento. Arrastra un golpe a otra fila para cambiarle el instrumento");
    viewWave.onClick  = [this] { patternView.startViewTransition(); processor.setViewMode (BeatShufflerProcessor::ViewMode::Wave);  updateEditButtons(); patternView.sessionChanged(); };
    viewLanes.onClick = [this] { patternView.startViewTransition(); processor.setViewMode (BeatShufflerProcessor::ViewMode::Lanes); updateEditButtons(); patternView.sessionChanged(); };
    addAndMakeVisible (viewWave);
    addAndMakeVisible (viewLanes);

    for (int d = 0; d < (int) bs::GridDivision::Count; ++d)
        gridBox.addItem (bs::getGridName ((bs::GridDivision) d), d + 1);
    gridBox.setTooltip ("Rejilla: a que pasos se ajustan los golpes al moverlos");
    gridBox.onChange = [this]
    {
        auto g = processor.getGroove();
        g.grid = (bs::GridDivision) (gridBox.getSelectedId() - 1);
        processor.setGroove (g);
        updateGrooveControls();
    };
    addAndMakeVisible (gridBox);
    styleCaption (gridLabel, "REJILLA");
    gridLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (gridLabel);

    swing.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    swing.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    swing.setRange (0.0, 1.0, 0.01);
    swing.setDoubleClickReturnValue (true, 0.0);
    swing.setColour (juce::Slider::rotarySliderFillColourId, bs::Palette::accent2);
    swing.setTooltip ("Swing: retrasa los contratiempos. 67 % = sensacion de tresillo. Doble clic: 0");
    swing.onValueChange = [this]
    {
        auto g = processor.getGroove();
        g.swing = (float) swing.getValue();
        processor.setGroove (g);
        updateGrooveControls();
    };
    addAndMakeVisible (swing);
    swingLabel.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    swingLabel.setColour (juce::Label::textColourId, textDim);
    addAndMakeVisible (swingLabel);

    undoButton.onClick = [this] { processor.undo(); };
    redoButton.onClick = [this] { processor.redo(); };
    deleteButton.onClick = [this] { patternView.deleteSelection(); };
    originalButton.setTooltip ("ORIGINAL: volver al patron tal como lo grabaste (se puede deshacer)");
    originalButton.onClick = [this] { processor.resetToOriginal(); };
    addAndMakeVisible (undoButton);
    addAndMakeVisible (redoButton);
    addAndMakeVisible (deleteButton);
    addAndMakeVisible (originalButton);

    zoneLabel.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    zoneLabel.setJustificationType (juce::Justification::centredRight);
    zoneLabel.setTooltip ("Zona: la parte del loop que cambia el dado. Arrastra en la regla (o Mayus + arrastrar en un hueco). Doble clic en la regla: todo el loop. Esc: quitar");
    addAndMakeVisible (zoneLabel);

    // --- Arrastrar al DAW / exportar ----------------------------------------
    styleCaption (exportLabel, "ARRASTRA AL DAW");
    exportLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (exportLabel);

    dragAudio.setTooltip ("AUDIO: arrastra al DAW el patron como WAV (dura el loop exacto)");
    dragMidi.setTooltip ("MIDI: arrastra a una pista MIDI o a un Drum Rack. Una nota por golpe (C1 kick, D1 caja...)");
    dragOrigMidi.setTooltip ("MIDI ORIGINAL: el MIDI de lo que grabaste, sin tus cambios");
    dragStems.setTooltip ("STEMS: un WAV por instrumento (kick, caja, hats...). En Ableton, manten Ctrl al soltar para crear una pista por instrumento");

    dragAudio.createFiles    = [this] { return exportForDrag (bs::Exporter::Audio); };
    dragMidi.createFiles     = [this] { return exportForDrag (bs::Exporter::Midi); };
    dragOrigMidi.createFiles = [this] { return exportForDrag (bs::Exporter::MidiOriginal); };
    dragStems.createFiles    = [this] { return exportForDrag (bs::Exporter::Stems); };

    for (auto* chip : { &dragAudio, &dragMidi, &dragOrigMidi, &dragStems })
    {
        chip->onDragged = [this] (const juce::StringArray& files)
        {
            flash (files.size() == 1 ? "Arrastrado: " + juce::File (files[0]).getFileName()
                                     : "Arrastrados " + juce::String (files.size()) + " archivos");
        };
        addAndMakeVisible (*chip);
    }

    exportButton.setTooltip ("Guarda audio, MIDI, MIDI original y stems en la carpeta que elijas");
    exportButton.onClick = [this] { exportAllTo(); };
    folderButton.setTooltip ("Abrir la carpeta donde se guardan los archivos que arrastras");
    folderButton.onClick = [] { auto f = bs::Exporter::defaultFolder(); f.createDirectory(); f.revealToUser(); };
    addAndMakeVisible (exportButton);
    addAndMakeVisible (folderButton);

    // --- Vistas --------------------------------------------------------------
    addAndMakeVisible (waveform);
    addChildComponent (patternView);
    patternView.onSelectionChanged = [this] { updateEditButtons(); };
    addAndMakeVisible (legend);

    // Guia rapida (encima de todo)
    guide.onFinished = [] { bs::UserSettings::get().setGuideShown (true); };
    addChildComponent (guide);

    updateBarButtons();
    updateListenButtons();
    updateSeparationButtons();
    updateGrooveControls();
    updateGeneratorControls();
    updateEditButtons();

    setOpaque (true);   // pinta todo su fondo: asi mover el cursor no recompone la ventana entera
    setSize (baseWidth, baseHeight);

    refreshFromProcessor();
    startTimerHz (framesPerSecond);   // cursor, golpes que se iluminan y medidores

    if (! bs::UserSettings::get().wasGuideShown())
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<BeatShufflerMainView> (this)]
                                         { if (safe != nullptr) safe->showGuide(); });
}

void BeatShufflerMainView::showGuide()
{
    // Pasos con la zona que senalan (en coordenadas de esta vista).
    guide.setSteps ({
        { "1. Graba tu bateria",
          "Elige 2, 4, 8 o 16 compases y pulsa el boton rojo. Dale a Play en el DAW: "
          "BeatShuffler graba desde el siguiente compas y separa cada golpe.",
          recordButton.getBounds().getUnion (barButtons.back().getBounds()).expanded (8) },
        { "2. Tira el dado",
          "Elige genero, modo e intensidad y pulsa el dado. Mayus + clic: 4 propuestas para escuchar. "
          "Mueve, duplica o borra golpes a mano en la vista de abajo.",
          dice.getBounds().getUnion (evolveBox.getBounds()).expanded (8) },
        { "3. Arrastralo a tu DAW",
          "Arrastra AUDIO, MIDI o STEMS directamente a una pista de Ableton. "
          "Pasa el raton por encima de cualquier control para ver que hace.",
          dragAudio.getBounds().getUnion (folderButton.getBounds()).expanded (8) },
    });
    guide.setBounds (getLocalBounds());
    guide.start();
}

void BeatShufflerMainView::showSettingsMenu()
{
    juce::PopupMenu themes, sizes, menu;

    for (int t = 0; t < (int) bs::ThemeId::Count; ++t)
        themes.addItem (100 + t, bs::getThemeName ((bs::ThemeId) t), true, bs::getCurrentTheme() == (bs::ThemeId) t);

    const float current = getScale ? getScale() : 1.0f;
    for (int s : { 75, 100, 125, 150 })
        sizes.addItem (200 + s, juce::String (s) + " %", true, std::abs (current * 100.0f - (float) s) < 2.0f);

    menu.addSectionHeader ("BeatShuffler");
    menu.addSubMenu ("Tema", themes);
    menu.addSubMenu ("Tamano de la ventana", sizes);
    menu.addSeparator();
    menu.addItem (1, "Ver la guia rapida");
    menu.addSeparator();
    const int learned = processor.getLearnedCount();
    menu.addItem (2, "Olvidar lo aprendido de mis correcciones (" + juce::String (learned) + ")", learned > 0);

    juce::Component::SafePointer<BeatShufflerMainView> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&settingsButton), [safe] (int result)
    {
        if (safe == nullptr || result == 0)
            return;

        if (result == 1)                          safe->showGuide();
        else if (result == 2)                     safe->processor.forgetLearning();
        else if (result >= 200)                   { if (safe->onScaleRequest) safe->onScaleRequest ((float) (result - 200) / 100.0f); }
        else if (result >= 100)                   safe->setTheme ((bs::ThemeId) (result - 100));
    });
}

void BeatShufflerMainView::setTheme (bs::ThemeId t)
{
    bs::applyTheme (t);
    bs::UserSettings::get().setTheme (t);
    lookAndFeel.refreshColours();

    // Colores que se fijaron al crear los controles.
    for (auto* child : getChildren())
        if (auto* label = dynamic_cast<juce::Label*> (child))
            label->setColour (juce::Label::textColourId, label == &zoneLabel ? bs::Palette::text : bs::Palette::textDim);

    swing.setColour (juce::Slider::rotarySliderFillColourId, bs::Palette::accent2);
    evolveButton.setColour (juce::TextButton::buttonOnColourId, bs::Palette::accent2);
    dragAudio.setChipColour (bs::Palette::accent);
    dragStems.setChipColour (bs::Palette::accent2);

    // Repintar todo con los colores nuevos.
    sendLookAndFeelChange();
    patternView.sessionChanged();
    repaint();
}

BeatShufflerMainView::~BeatShufflerMainView()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

//==============================================================================
void BeatShufflerMainView::updateBarButtons()
{
    for (size_t i = 0; i < barButtons.size(); ++i)
        barButtons[i].setToggleState (barOptions[i] == processor.getBars(), juce::dontSendNotification);
}

void BeatShufflerMainView::updateListenButtons()
{
    const bool pattern = processor.getListenMode() == BeatShufflerProcessor::ListenMode::Pattern;
    listenPattern.setToggleState (pattern, juce::dontSendNotification);
    listenInput.setToggleState (! pattern, juce::dontSendNotification);
}

void BeatShufflerMainView::updateSeparationButtons()
{
    for (int m = 0; m < (int) bs::SeparationMode::Count; ++m)
        separationButtons[(size_t) m].setToggleState (processor.getSeparation() == (bs::SeparationMode) m, juce::dontSendNotification);
}

void BeatShufflerMainView::updateEditButtons()
{
    const bool lanes = processor.getViewMode() == BeatShufflerProcessor::ViewMode::Lanes;
    viewWave.setToggleState (! lanes, juce::dontSendNotification);
    viewLanes.setToggleState (lanes, juce::dontSendNotification);

    const bool hasPattern = processor.getSession().recording.isValid() && ! processor.getSession().slices.empty();
    undoButton.setEnabled (processor.canUndo());
    redoButton.setEnabled (processor.canRedo());
    deleteButton.setEnabled (hasPattern && patternView.hasSelectedHits());
    originalButton.setEnabled (hasPattern);
}

void BeatShufflerMainView::updateGrooveControls()
{
    const auto& g = processor.getGroove();
    gridBox.setSelectedId ((int) g.grid + 1, juce::dontSendNotification);
    swing.setValue (g.swing, juce::dontSendNotification);

    const bool swingAvailable = g.swingStep() > 0.0;
    swing.setEnabled (swingAvailable);
    swingLabel.setText (swingAvailable ? "SWING " + juce::String (juce::roundToInt (g.swing * 100.0f)) + "%"
                                       : "SWING -",
                        juce::dontSendNotification);
}

juce::StringArray BeatShufflerMainView::exportForDrag (int what)
{
    const auto& session = processor.getSession();
    juce::StringArray paths;

    if (! session.recording.isValid() || session.slices.empty())
        return paths;

    // Se guardan en Documentos/BeatShuffler/Exports para que Ableton siempre
    // los encuentre (con "Recopilar todo y guardar" se copian al proyecto).
    const auto files = bs::Exporter::exportTo (session, processor.getGroove(), bs::Exporter::defaultFolder(), what, processor.getExportMix());

    for (const auto& f : { files.audio, files.midi, files.midiOriginal })
        if (f.existsAsFile())
            paths.add (f.getFullPathName());

    for (const auto& f : files.stems)
        paths.add (f.getFullPathName());

    if (paths.isEmpty())
        flash ("No se pudo crear el archivo en " + bs::Exporter::defaultFolder().getFullPathName());

    return paths;
}

void BeatShufflerMainView::exportAllTo()
{
    auto start = bs::Exporter::defaultFolder();
    start.createDirectory();
    chooser = std::make_unique<juce::FileChooser> ("Carpeta donde exportar", start);

    juce::Component::SafePointer<BeatShufflerMainView> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [safe] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr || fc.getResult() == juce::File())
                                  return;

                              const auto folder = fc.getResult();
                              const auto files = bs::Exporter::exportTo (safe->processor.getSession(), safe->processor.getGroove(),
                                                                         folder, bs::Exporter::All, safe->processor.getExportMix());
                              const int count = (files.audio.existsAsFile() ? 1 : 0) + (files.midi.existsAsFile() ? 1 : 0)
                                              + (files.midiOriginal.existsAsFile() ? 1 : 0) + files.stems.size();
                              safe->flash ("Exportados " + juce::String (count) + " archivos en " + folder.getFileName());
                          });
}

bool BeatShufflerMainView::isInterestedInFileDrag (const juce::StringArray&)
{
    // Lo que se arrastra desde las fichas de exportar va hacia el DAW: no tiene que volver a entrar.
    return ! (dragAudio.isDragging() || dragMidi.isDragging() || dragOrigMidi.isDragging() || dragStems.isDragging());
}

void BeatShufflerMainView::filesDropped (const juce::StringArray& files, int, int)
{
    showDropZone (false);
    loadDropped (files);
}

bool BeatShufflerMainView::isInterestedInTextDrag (const juce::String& text)
{
    return bs::AudioFileLoader::canRead (fileFromText (text));
}

void BeatShufflerMainView::textDropped (const juce::String& text, int, int)
{
    showDropZone (false);
    loadDropped ({ fileFromText (text).getFullPathName() });
}

void BeatShufflerMainView::showDropZone (bool shouldShow)
{
    dropZoneVisible = shouldShow;
    repaint();
}

void BeatShufflerMainView::loadDropped (const juce::StringArray& paths)
{
    // Con varios archivos se carga el primero que sirva
    juce::File file (paths[0]);

    for (const auto& path : paths)
        if (bs::AudioFileLoader::canRead (juce::File (path)))
        {
            file = juce::File (path);
            break;
        }

    const auto error = processor.loadAudioFile (file);
    flash (error.isNotEmpty() ? error
                              : "Cargando " + file.getFileName() + (paths.size() > 1 ? " (se carga un archivo cada vez)" : ""));
}

void BeatShufflerMainView::flash (const juce::String& message)
{
    flashText = message;
    flashUntil = juce::Time::getMillisecondCounter() + 4000;
    refreshFromProcessor();
}

void BeatShufflerMainView::changeGenerator (const std::function<void (bs::GeneratorSettings&)>& change)
{
    auto s = processor.getGeneratorSettings();
    change (s);
    processor.setGeneratorSettings (s);
    updateGeneratorControls();
}

void BeatShufflerMainView::updateGeneratorControls()
{
    const auto& s = processor.getGeneratorSettings();
    const bool hasPattern = processor.getSession().recording.isValid() && ! processor.getSession().slices.empty();

    for (int m = 0; m < (int) modeButtons.size(); ++m)
        modeButtons[(size_t) m].setToggleState ((int) s.mode == m, juce::dontSendNotification);

    styleBox.setSelectedId ((int) s.style + 1, juce::dontSendNotification);
    intensity.setValue (s.intensity, juce::dontSendNotification);
    intensityLabel.setText ("INTENSIDAD " + juce::String (juce::roundToInt (s.intensity * 100.0f)) + "%", juce::dontSendNotification);
    fillBox.setSelectedId ((int) s.fillLength + 1, juce::dontSendNotification);
    fillBox.setEnabled (s.mode == bs::GenMode::Fill);
    tomBox.setSelectedId ((int) processor.getTomSource() + 1, juce::dontSendNotification);
    tomBox.setEnabled (s.mode != bs::GenMode::Chaos && ! processor.hasRecordedToms());   // las variaciones tambien llevan fills
    percBox.setSelectedId ((int) processor.getPercSource() + 1, juce::dontSendNotification);
    percBox.setEnabled (s.mode != bs::GenMode::Chaos);
    evolveBox.setSelectedId (s.evolveBars, juce::dontSendNotification);
    evolveButton.setToggleState (s.evolve, juce::dontSendNotification);

    dice.setEnabled (hasPattern);
    dice.setAlpha (hasPattern ? 1.0f : 0.4f);
    evolveButton.setEnabled (hasPattern);

    const int numCandidates = processor.getNumCandidates();
    candidatesBar.setState (numCandidates, processor.getActiveCandidate());

    if (candidatesBar.isVisible() != (numCandidates > 0))
    {
        candidatesBar.setVisible (numCandidates > 0);
        candidatesBar.toFront (false);
    }
}

juce::String BeatShufflerMainView::describeZone() const
{
    const auto& s = processor.getSession();

    if (! s.recording.isValid())
        return {};

    if (! s.hasSelection())
        return "ZONA: todo el loop";

    const double qpb = s.recording.quartersPerBar();
    return "ZONA: " + formatPosition (s.selectionStart, qpb) + "  a  " + formatPosition (s.selectionEnd, qpb);
}

//==============================================================================
void BeatShufflerMainView::timerCallback()
{
    // El cursor y los medidores se mueven en cada fotograma. El resto (textos, botones, ayuda) cambia pocas
    // veces: se repasa al momento si pasa algo y, si no, 10 veces por segundo.
    using State = bs::SyncRecorder::State;
    const auto state = processor.getRecorder().getState();
    const bool active = state == State::Armed || state == State::Recording || processor.isAnalyzing()
                     || lastSessionVersion != processor.getSessionVersion();

    if (active || ++quietFrames >= framesPerQuietRefresh)
    {
        quietFrames = 0;
        refreshFromProcessor();
        updateHoverHelp();
    }
    else if (patternView.isVisible())
    {
        patternView.setPlayhead (processor.getLoopPosition());
    }

    meter.setLevels (processor.takeInputPeak(), processor.takeOutputPeak());
}

void BeatShufflerMainView::refreshFromProcessor()
{
    using State = bs::SyncRecorder::State;
    using Error = bs::SyncRecorder::Error;

    const auto& recorder = processor.getRecorder();
    const auto& session = processor.getSession();
    const auto state = recorder.getState();
    const bool busy = state == State::Armed || state == State::Recording;

    if (const auto loadError = processor.takeLoadError(); loadError.isNotEmpty())
    {
        flashText = loadError;
        flashUntil = juce::Time::getMillisecondCounter() + 4000;
    }

    for (auto& b : barButtons)
        b.setEnabled (! busy);

    updateBarButtons();

    juce::String newStatus;
    juce::Colour newColour = textDim;
    bool showPattern = false;

    if (state == State::Armed)
    {
        recordButton.setMode (bs::RecordButton::Mode::Armed, 0.0f);
        newStatus = "Armado: dale a Play en el DAW. Graba desde el siguiente compas.";
        newColour = bs::Palette::record;
        waveform.showEmpty ("Esperando al siguiente compas...\n" + juce::String (recorder.getArmedBars()) + " compases");
        lastSessionVersion = -1;
    }
    else if (state == State::Recording)
    {
        const auto target = recorder.getTargetLength();
        const auto recorded = recorder.getNumRecorded();
        const int numBars = recorder.getArmedBars();
        const float progress = target > 0 ? (float) recorded / (float) target : 0.0f;

        recordButton.setMode (bs::RecordButton::Mode::Recording, progress);

        if (target > 0)
        {
            const double qpb = recorder.getRecordingQuartersPerBar();
            const double spq = (double) target / (numBars * qpb);
            const int bar = juce::jlimit (1, numBars, (int) (recorded / (spq * qpb)) + 1);

            newStatus = "Grabando compas " + juce::String (bar) + " de " + juce::String (numBars);
            waveform.showLive (recorder.getLiveBuffer(), recorded, target, spq, qpb, numBars);
        }

        newColour = bs::Palette::record;
        lastSessionVersion = -1;
    }
    else
    {
        recordButton.setMode (bs::RecordButton::Mode::Idle, 0.0f);

        switch (recorder.getLastError())
        {
            case Error::TooLong:           newStatus = "La grabacion es demasiado larga para este tempo."; break;
            case Error::TransportStopped:  newStatus = "Grabacion cancelada: el DAW se paro antes de terminar."; break;
            case Error::SampleRateChanged: newStatus = "Grabacion cancelada: cambio la frecuencia de muestreo."; break;
            case Error::None:              break;
        }

        if (newStatus.isNotEmpty())
            newColour = bs::Palette::record;

        if (session.recording.isValid())
        {
            showPattern = true;

            if (lastSessionVersion != processor.getSessionVersion())
            {
                lastSessionVersion = processor.getSessionVersion();
                patternView.sessionChanged();
                legend.update (session.slices, session.pattern, processor.getGeneratorSettings().lockedClasses);
                updateGrooveControls();
                updateGeneratorControls();

                // Evolucionar ha cambiado el patron: el dado lo celebra.
                if (processor.getEvolveGeneration() != lastEvolveGeneration)
                {
                    lastEvolveGeneration = processor.getEvolveGeneration();
                    if (lastEvolveGeneration > 0)
                        dice.animateRoll();
                }
                zoneLabel.setText (describeZone(), juce::dontSendNotification);
            }

            if (newStatus.isEmpty())
            {
                const auto& rec = session.recording;

                if (processor.isAnalyzing())
                {
                    const auto what = processor.getAnalysisStatus();
                    newStatus = (what.isNotEmpty() ? what : juce::String ("Analizando golpes")) + "... "
                              + juce::String (juce::roundToInt (processor.getAnalysisProgress() * 100.0f)) + " %";
                    newColour = accent;
                }
                else
                {
                    newStatus = juce::String ((int) processor.getPattern().hits.size()) + " golpes  |  "
                              + juce::String (rec.bars) + " compases  |  "
                              + juce::String (rec.bpm, 1) + " BPM";
                    if (processor.getTempoSource().isNotEmpty())
                        newStatus << " (" << processor.getTempoSource() << ")";
                    if (processor.getSeparatedHits() > 0)
                        newStatus << "  |  " << processor.getSeparatedHits() << " con capas separadas";
                    if (processor.getFalseHitsRemoved() > 0)
                        newStatus << "  |  " << processor.getFalseHitsRemoved() << " golpes falsos quitados";
                    if (processor.getAnalysisNote().isNotEmpty())
                        newStatus << "  |  " << processor.getAnalysisNote();
                    newColour = bs::Palette::text;
                }
            }

            patternView.setPlayhead (processor.getLoopPosition());
        }
        else
        {
            if (newStatus.isEmpty())
                newStatus = processor.isAnalyzing() ? "Cargando audio..." : "Listo para grabar";

            waveform.showEmpty ("Pulsa el boton rojo y dale a Play en tu DAW\n"
                                "para grabar 2, 4, 8 o 16 compases de bateria,\n"
                                "o suelta aqui un clip de audio.");
            legend.update ({}, {}, 0);
            updateGeneratorControls();
            zoneLabel.setText ({}, juce::dontSendNotification);
            lastSessionVersion = -1;
        }
    }

    if (patternView.isVisible() != showPattern)
    {
        patternView.setVisible (showPattern);
        waveform.setVisible (! showPattern);
    }

    const bool canExport = showPattern && ! session.slices.empty() && ! processor.isAnalyzing();
    for (auto* c : std::initializer_list<juce::Component*> { &dragAudio, &dragMidi, &dragOrigMidi, &dragStems, &exportButton })
        c->setEnabled (canExport);

    if (juce::Time::getMillisecondCounter() < flashUntil)
    {
        newStatus = flashText;
        newColour = bs::Palette::success;
    }

    updateEditButtons();

    if (newStatus != statusText || newColour != statusColour)
    {
        statusText = newStatus;
        statusColour = newColour;
        repaint (0, 0, getWidth(), headerHeight);
    }
}

bool BeatShufflerMainView::keyPressed (const juce::KeyPress& key)
{
    // Atajos aunque el foco no este en la vista del patron.
    return patternView.isVisible() && patternView.keyPressed (key);
}

//==============================================================================
void BeatShufflerMainView::paintOverChildren (juce::Graphics& g)
{
    if (! dropZoneVisible)
        return;

    const auto r = getLocalBounds().toFloat().reduced (10.0f);
    g.setColour (bs::Palette::bgBottom.withAlpha (0.72f));
    g.fillAll();
    g.setColour (accent);
    g.drawRoundedRectangle (r, 12.0f, 3.0f);
    g.setColour (bs::Palette::text);
    g.setFont (juce::FontOptions (26.0f, juce::Font::bold));
    g.drawText ("Suelta aqui el audio", r, juce::Justification::centred);
}

void BeatShufflerMainView::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();

    g.setGradientFill (juce::ColourGradient (bs::Palette::bgTop, 0.0f, 0.0f,
                                             bs::Palette::bgBottom, 0.0f, bounds.getBottom(), false));
    g.fillAll();

    g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.10f), 120.0f, 10.0f,
                                             accent.withAlpha (0.0f), 420.0f, 120.0f, true));
    g.fillRect (bounds.withHeight (160.0f));

    // Logo
    bs::drawLogo (g, juce::Rectangle<float> (18.0f, 8.0f, 330.0f, 50.0f));

    // Estado (a la izquierda de los botones de ajustes y ayuda)
    g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    g.setColour (statusColour);
    g.drawText (statusText, juce::Rectangle<float> (360.0f, 14.0f, bounds.getWidth() - 360.0f - 100.0f, 30.0f),
                juce::Justification::centredRight, true);

    // Paneles
    auto drawPanel = [&] (juce::Rectangle<float> r)
    {
        g.setColour (bs::Palette::panel.withAlpha (0.7f));
        g.fillRoundedRectangle (r, 10.0f);
        g.setColour (bs::Palette::panelEdge);
        g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.0f);
    };

    const float generatorY = (float) (headerHeight + controlsHeight + panelGap);
    const float toolbarY = generatorY + (float) (generatorHeight + panelGap);
    drawPanel ({ 14.0f, (float) headerHeight, bounds.getWidth() - 28.0f, (float) controlsHeight });
    drawPanel ({ 14.0f, generatorY, bounds.getWidth() - 28.0f, (float) generatorHeight });
    drawPanel ({ 14.0f, toolbarY, bounds.getWidth() - 28.0f, (float) toolbarHeight });

    drawPanel ({ 14.0f, bounds.getBottom() - 24.0f - (float) exportHeight, bounds.getWidth() - 28.0f, (float) exportHeight });

    // Acento del generador: brillo violeta detras del dado
    g.setGradientFill (juce::ColourGradient (bs::Palette::accent2.withAlpha (0.14f), 70.0f, generatorY + generatorHeight * 0.5f,
                                             bs::Palette::accent2.withAlpha (0.0f), 260.0f, generatorY + generatorHeight * 0.5f, true));
    g.fillRect (juce::Rectangle<float> (15.0f, generatorY + 1.0f, 300.0f, (float) generatorHeight - 2.0f));

    // Barra de informacion: explica lo que hay bajo el raton (o los atajos basicos).
    auto footer = getLocalBounds().removeFromBottom (24).reduced (20, 0).toFloat();
    if (hoverHelp.isNotEmpty())
    {
        g.setColour (accent.withAlpha (0.9f));
        g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ footer.getX() + 3.0f, footer.getCentreY() }));
        footer.removeFromLeft (12.0f);
        g.setColour (bs::Palette::text.withAlpha (0.9f));
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (hoverHelp.replaceCharacter ('\n', ' '), footer, juce::Justification::centredLeft, true);
    }
    else
    {
        g.setColour (textDim.withAlpha (0.8f));
        g.setFont (juce::FontOptions (11.5f));
        g.drawText ("Pasa el raton por encima de cualquier control para ver que hace  |  Arrastrar: mover  |  Alt: duplicar  |  "
                    "Mayus: volumen  |  Doble clic: borrar  |  Ctrl + rueda: zoom",
                    footer, juce::Justification::centredLeft, true);
    }
}

void BeatShufflerMainView::updateHoverHelp()
{
    // El texto de ayuda (tooltip) del control que hay bajo el raton.
    juce::String text;
    auto* under = juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse();

    for (auto* c = under; c != nullptr && c != this; c = c->getParentComponent())
    {
        if (! isParentOf (c))
            break;

        if (auto* client = dynamic_cast<juce::TooltipClient*> (c))
        {
            text = client->getTooltip();
            if (text.isNotEmpty())
                break;
        }
    }

    if (guide.isVisible())
        text = {};

    if (text != hoverHelp)
    {
        hoverHelp = text;
        repaint (getLocalBounds().removeFromBottom (24));
    }
}

void BeatShufflerMainView::resized()
{
    auto area = getLocalBounds();
    auto header = area.removeFromTop (headerHeight).reduced (16, 14);
    helpButton.setBounds (header.removeFromRight (34));
    header.removeFromRight (6);
    settingsButton.setBounds (header.removeFromRight (34));

    // Fila de grabacion
    auto controls = area.removeFromTop (controlsHeight).reduced (24, 10);

    recordButton.setBounds (controls.removeFromLeft (72));
    controls.removeFromLeft (6);
    meter.setBounds (controls.removeFromLeft (34).reduced (0, 2));
    controls.removeFromLeft (14);

    auto barsArea = controls.removeFromLeft (4 * 52);
    barsLabel.setBounds (barsArea.removeFromTop (18));
    barsArea = barsArea.withSizeKeepingCentre (barsArea.getWidth(), 36);
    for (auto& b : barButtons)
        b.setBounds (barsArea.removeFromLeft (52).reduced (3, 0));

    controls.removeFromLeft (30);
    auto sensArea = controls.removeFromLeft (90);
    sensitivityLabel.setBounds (sensArea.removeFromBottom (14));
    sensitivity.setBounds (sensArea);

    controls.removeFromLeft (30);
    auto listenArea = controls.removeFromLeft (190);
    listenLabel.setBounds (listenArea.removeFromTop (18));
    listenArea = listenArea.withSizeKeepingCentre (listenArea.getWidth(), 36);
    listenPattern.setBounds (listenArea.removeFromLeft (95).reduced (3, 0));
    listenInput.setBounds (listenArea.removeFromLeft (95).reduced (3, 0));

    controls.removeFromLeft (30);
    auto sepArea = controls.removeFromLeft ((int) separationButtons.size() * 50);
    separationLabel.setBounds (sepArea.removeFromTop (18));
    sepArea = sepArea.withSizeKeepingCentre (sepArea.getWidth(), 36);
    for (auto& b : separationButtons)
        b.setBounds (sepArea.removeFromLeft (50).reduced (2, 0));

    auto outputArea = controls.removeFromRight (100);
    outputLabel.setBounds (outputArea.removeFromBottom (14));
    outputKnob.setBounds (outputArea);

    // Generador
    area.removeFromTop (panelGap);
    auto gen = area.removeFromTop (generatorHeight).reduced (22, 8);

    dice.setBounds (gen.removeFromLeft (76));
    gen.removeFromLeft (18);

    auto captioned = [] (juce::Rectangle<int>& row, int width, juce::Label& caption)
    {
        auto col = row.removeFromLeft (width);
        caption.setBounds (col.removeFromTop (18));
        return col.withSizeKeepingCentre (col.getWidth(), 34);
    };

    // Cada boton del ancho de su palabra: VARIACION no cabe en un tercio
    auto modes = captioned (gen, 258, modeLabel);
    constexpr int modeWidths[] = { 108, 70, 80 };
    for (size_t m = 0; m < modeButtons.size(); ++m)
        modeButtons[m].setBounds (modes.removeFromLeft (modeWidths[m]).reduced (3, 0));
    gen.removeFromLeft (10);

    styleBox.setBounds (captioned (gen, 122, styleLabel).reduced (2, 2));
    gen.removeFromLeft (8);

    {
        auto col = gen.removeFromLeft (84);
        intensityLabel.setBounds (col.removeFromBottom (14));
        intensity.setBounds (col);
    }
    gen.removeFromLeft (8);

    fillBox.setBounds (captioned (gen, 98, fillLabel).reduced (2, 2));
    tomBox.setBounds (captioned (gen, 88, tomLabel).reduced (2, 2));
    percBox.setBounds (captioned (gen, 92, percLabel).reduced (2, 2));
    gen.removeFromLeft (8);

    auto live = captioned (gen, gen.getWidth(), evolveLabel);
    evolveButton.setBounds (live.removeFromLeft (112).reduced (2, 0));
    evolveBox.setBounds (live.reduced (2, 2));

    // Barra de edicion
    area.removeFromTop (panelGap);
    auto bar = area.removeFromTop (toolbarHeight).reduced (22, 7);

    viewWave.setBounds (bar.removeFromLeft (70).reduced (2, 0));
    viewLanes.setBounds (bar.removeFromLeft (92).reduced (2, 0));
    bar.removeFromLeft (16);

    gridLabel.setBounds (bar.removeFromLeft (58));
    gridBox.setBounds (bar.removeFromLeft (84).reduced (2, 1));
    bar.removeFromLeft (10);

    swing.setBounds (bar.removeFromLeft (36).withSizeKeepingCentre (36, 32));
    bar.removeFromLeft (4);
    swingLabel.setBounds (bar.removeFromLeft (80));
    bar.removeFromLeft (8);

    undoButton.setBounds (bar.removeFromLeft (36).reduced (2, 0));
    redoButton.setBounds (bar.removeFromLeft (36).reduced (2, 0));
    deleteButton.setBounds (bar.removeFromLeft (36).reduced (2, 0));
    bar.removeFromLeft (6);
    originalButton.setBounds (bar.removeFromLeft (92).reduced (2, 0));

    zoneLabel.setBounds (bar.reduced (4, 0));

    // Arrastrar al DAW
    area.removeFromBottom (24);
    auto exportRow = area.removeFromBottom (exportHeight).reduced (24, 7);
    exportLabel.setBounds (exportRow.removeFromLeft (126));
    for (auto* chip : { &dragAudio, &dragMidi, &dragOrigMidi, &dragStems })
        chip->setBounds (exportRow.removeFromLeft (164).reduced (4, 0));
    folderButton.setBounds (exportRow.removeFromRight (92).reduced (3, 3));
    exportButton.setBounds (exportRow.removeFromRight (150).reduced (3, 3));
    area.removeFromBottom (panelGap);

    // Vistas
    legend.setBounds (area.removeFromBottom (32).reduced (16, 2));
    const auto viewArea = area.reduced (14, 8);
    waveform.setBounds (viewArea);
    patternView.setBounds (viewArea);
    candidatesBar.setBounds (viewArea.getRight() - 340, viewArea.getY() + 30, 330, 38);
    guide.setBounds (getLocalBounds());
}
