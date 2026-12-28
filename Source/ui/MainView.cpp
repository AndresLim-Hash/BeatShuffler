#include "ui/MainView.h"
#include "link/LiveClips.h"
#include "dsp/StemSeparator.h"
#include "ui/UserSettings.h"
#include "ui/Logo.h"
#include "export/Exporter.h"

using bs::u8;
namespace Palette = bs::Palette;

namespace
{
    // La ventana, de arriba abajo
    constexpr int margin = 10, gap = 6;
    constexpr int headerHeight = 56, rowHeight = 108, exportHeight = 54, footerHeight = 24;
    constexpr int titleHeight = 28;          // titulo de un panel
    constexpr int captionHeight = 17;        // nombre encima de un control y valor debajo

    void setUpLabel (juce::Label& l, const juce::String& text, juce::Justification justification = juce::Justification::centred, bool isValue = false)
    {
        l.setText (text, juce::dontSendNotification);
        l.setFont (bs::labelFont (isValue ? 12.5f : 12.0f, isValue));
        l.setJustificationType (justification);
        l.setBorderSize ({});
        l.setMinimumHorizontalScale (0.7f);
        l.setInterceptsMouseClicks (false, false);
    }

    void setUpKnob (juce::Slider& s, double low, double high, double centre)
    {
        s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        s.setRange (low, high, 0.01);
        s.setDoubleClickReturnValue (true, centre);
    }

    void tint (juce::Button& b, juce::Colour colour)
    {
        b.setColour (juce::TextButton::buttonOnColourId, colour.withAlpha (0.18f));
        b.setColour (juce::TextButton::textColourOnId, colour);
    }

    juce::String percent (double v)    { return juce::String (juce::roundToInt (v * 100.0)) + " %"; }

    /** Que hace cada modo de separacion, para leerlo sin pasar el raton. */
    juce::String describeSeparation (bs::SeparationMode m)
    {
        switch (m)
        {
            case bs::SeparationMode::Off:   return u8 ("No separa: dos instrumentos a la vez son un solo golpe.");
            case bs::SeparationMode::Fast:  return u8 ("Al instante: separa lo que suena a la vez con tus propios golpes.");
            case bs::SeparationMode::HQ:    return bs::StemSeparator::isModelAvailable()
                                                       ? u8 ("La mejor calidad: cada instrumento, en su pista completa.")
                                                       : u8 ("Falta el archivo del modelo: se usará FAST.");
            case bs::SeparationMode::Stem:  return u8 ("La pista ya es un solo instrumento: no separa nada.");
            case bs::SeparationMode::Count: break;
        }
        return {};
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
    if (Palette::isDayMode() != bs::UserSettings::get().isDayMode())
        Palette::setDayMode (bs::UserSettings::get().isDayMode());
    setLookAndFeel (&lookAndFeel);
    setWantsKeyboardFocus (true);

    // --- Cabecera ------------------------------------------------------------
    settingsButton.onClick = [this] { showSettingsMenu(); };
    helpButton.onClick = [this] { showHelpMenu(); };
    status.setTooltip (u8 ("En qué está el plugin ahora mismo."));
    meter.setTooltip (u8 ("El pico de lo que entra de la pista y de lo que sale del plugin: amarillo desde −6 dB, rojo al llegar a 0. "
                          "El número es el máximo reciente. Un clic lo pone a cero."));
    addAndMakeVisible (status);
    addAndMakeVisible (meter);
    addAndMakeVisible (settingsButton);
    addAndMakeVisible (helpButton);

    for (int i = 0; i < numSections; ++i)
    {
        auto& dot = helpDots[(size_t) i];
        dot.setTooltip (u8 ("Guía de ") + sectionName ((Section) i) + u8 (": para qué sirve y cómo se usa cada control, paso a paso. "
                                                                         "No cambia ningún ajuste. Otro clic la cierra."));
        dot.onClick = [this, i]
        {
            const auto section = (Section) i;
            if (guide.isRunning() && guide.tourName() == u8 ("Guía: ") + sectionName (section))
                guide.stop();
            else
                startSectionGuide (section);
        };
        addAndMakeVisible (dot);
    }

    // --- Grabar --------------------------------------------------------------
    recordButton.setTooltip (processor.isStandalone() ? u8 ("Graba lo que entra por tu tarjeta de sonido. Púlsalo y dale a Tocar, arriba: empieza en el siguiente compás y para solo. Otro clic lo cancela.")
                                                      : u8 ("Graba la batería que suena en la pista. Púlsalo y dale a Play en el DAW: empieza en el siguiente compás y para solo. "
                                                            "Otro clic lo cancela."));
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
        b.setTooltip ("Graba " + juce::String (barOptions[i]) + u8 (" compases. Elígelo antes de grabar: la grabación ya hecha no cambia."));
        b.onClick = [this, i] { processor.setBars (barOptions[i]); updateBarButtons(); };
        addAndMakeVisible (b);
    }
    setUpLabel (barsLabel, "Compases");
    addAndMakeVisible (barsLabel);

    setUpKnob (sensitivity, 0.0, 1.0, 0.5);
    sensitivity.setValue (processor.getSensitivity(), juce::dontSendNotification);
    sensitivity.setTooltip (u8 ("Lo suave que puede ser un golpe para contar. Más alta: también hats flojos y notas fantasma. "
                                "Más baja: solo los golpes claros. Al cambiarla se vuelve a analizar y el patrón vuelve al original. "
                                "Doble clic: el centro."));
    sensitivity.onDragEnd = [this] { processor.setSensitivity ((float) sensitivity.getValue()); };
    sensitivity.onValueChange = [this]
    {
        sensitivityValue.setText (percent (sensitivity.getValue()), juce::dontSendNotification);
        if (! sensitivity.isMouseButtonDown())
            processor.setSensitivity ((float) sensitivity.getValue());
    };
    addAndMakeVisible (sensitivity);
    setUpLabel (sensitivityLabel, "Sensibilidad");
    setUpLabel (sensitivityValue, percent (sensitivity.getValue()), juce::Justification::centred, true);
    addAndMakeVisible (sensitivityLabel);
    addAndMakeVisible (sensitivityValue);

    // --- Separar capas -------------------------------------------------------
    for (int m = 0; m < (int) bs::SeparationMode::Count; ++m)
    {
        auto& b = separationButtons[(size_t) m];
        b.setButtonText (bs::getSeparationName ((bs::SeparationMode) m));
        b.onClick = [this, m] { processor.setSeparation ((bs::SeparationMode) m); updateSeparationButtons(); };
        addAndMakeVisible (b);
    }
    separationButtons[0].setTooltip (u8 ("No separa nada. Si el kick y el hat suenan a la vez, quedan juntos en un solo golpe y se mueven juntos."));
    separationButtons[1].setTooltip (u8 ("Separa los instrumentos que suenan a la vez (kick con hat, caja con crash) usando los golpes limpios de tu "
                                         "propia grabación. Es inmediato. Al cambiar de modo se vuelve a analizar."));
    separationButtons[2].setTooltip (bs::StemSeparator::isModelAvailable()
        ? u8 ("Dos redes neuronales sacan cada instrumento a su pista a lo largo de todo el loop: kick, caja, toms, hats, platos y "
              "percusión. Es la mejor calidad, pero tarda más de lo que dura el loop; el progreso se ve arriba.")
        : u8 ("La mejor calidad, pero falta su archivo (htdemucs_drums.bsnn) dentro del plugin. Mientras tanto se usa FAST."));
    separationButtons[3].setTooltip (u8 ("Para una pista que ya es un solo instrumento: solo caja, solo toms, solo hats. No separa, y todos los golpes "
                                         "son de ese instrumento."));
    setUpLabel (separationText, {}, juce::Justification::topLeft);
    addAndMakeVisible (separationText);

    // --- Escuchar ------------------------------------------------------------
    listenPattern.setButtonText (u8 ("Tu patrón"));
    listenPattern.setTooltip (u8 ("Suena tu patrón editado, a tempo con el DAW. La pista original se calla."));
    listenInput.setTooltip (u8 ("Suena la pista tal como llega, sin cambios. Sirve para comparar con el original y para grabar otra vez."));
    listenPattern.onClick = [this] { processor.setListenMode (BeatShufflerProcessor::ListenMode::Pattern); updateListenButtons(); };
    listenInput.onClick   = [this] { processor.setListenMode (BeatShufflerProcessor::ListenMode::Input);   updateListenButtons(); };
    addAndMakeVisible (listenPattern);
    addAndMakeVisible (listenInput);
    setUpLabel (listenLabel, u8 ("Qué suena"));
    addAndMakeVisible (listenLabel);

    outputKnob.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    outputKnob.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    outputAttachment = std::make_unique<juce::SliderParameterAttachment> (processor.getOutputParameter(), outputKnob);
    outputKnob.setDoubleClickReturnValue (true, 0.0);
    outputKnob.setTooltip (u8 ("El volumen de lo que sale del plugin y de lo que exportas. El DAW lo puede automatizar. Doble clic: 0 dB.\n"
                               "Fuera de 0 dB, los stems exportados ya no suman la grabación."));
    outputKnob.onValueChange = [this]
    {
        outputValue.setText (processor.getOutputParameter().getCurrentValueAsText(), juce::dontSendNotification);
    };
    addAndMakeVisible (outputKnob);
    setUpLabel (outputLabel, "Salida");
    setUpLabel (outputValue, processor.getOutputParameter().getCurrentValueAsText(), juce::Justification::centred, true);
    addAndMakeVisible (outputLabel);
    addAndMakeVisible (outputValue);

    // --- Dado ----------------------------------------------------------------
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
    modeButtons[0].setTooltip (u8 ("El dado cambia el ritmo de tu patrón. Con un género elegido, sigue sus ritmos típicos; sin género, parte de lo que grabaste."));
    modeButtons[1].setTooltip (u8 ("El dado crea un fill al final de la zona, o del loop si no hay zona. El resto del patrón no cambia."));
    modeButtons[2].setTooltip (u8 ("El dado mezcla los golpes con libertad, sin seguir ningún género. Para romper la rutina."));
    setUpLabel (modeLabel, "Modo");
    addAndMakeVisible (modeLabel);

    {
        juce::String section;
        for (int s = 0; s < (int) bs::StyleId::Count; ++s)
        {
            const auto category = u8 (bs::getStyle ((bs::StyleId) s).category);
            if (bs::getPendingReason ((bs::StyleId) s) != nullptr)
                continue;
            if (section != category && category.isNotEmpty())
            {
                section = category;
                styleBox.addSectionHeading (section);
            }
            styleBox.addItem (bs::getStyleName ((bs::StyleId) s), s + 1);
        }

        // Pendientes de investigacion: al final y desactivados (un proyecto que ya los usa
        // los sigue mostrando y funcionando; no se pueden elegir de nuevo).
        styleBox.addSectionHeading (u8 ("Pendientes de investigación"));
        for (int s = 0; s < (int) bs::StyleId::Count; ++s)
            if (bs::getPendingReason ((bs::StyleId) s) != nullptr)
            {
                styleBox.addItem (bs::getStyleName ((bs::StyleId) s) + " (pendiente)", s + 1);
                styleBox.setItemEnabled (s + 1, false);
            }
    }
    styleBox.setTooltip (u8 ("El estilo que sigue el dado: sus ritmos, sus fills y su percusión. «Sin género» hace variaciones de lo que grabaste. "
                             "Solo actúa en Variación y Fill."));
    styleBox.onChange = [this] { changeGenerator ([this] (auto& s) { s.style = (bs::StyleId) (styleBox.getSelectedId() - 1); }); };
    addAndMakeVisible (styleBox);
    setUpLabel (styleLabel, u8 ("Género"));
    addAndMakeVisible (styleLabel);

    setUpKnob (intensity, 0.0, 1.0, 0.5);
    intensity.setTooltip (u8 ("Cuánto cambia cada tirada. Baja: cerca de lo que tenías. Alta: más cambios, más adornos y fills más largos. "
                              "En Caos, cuántos golpes se mueven. Doble clic: 50 %."));
    intensity.onValueChange = [this] { changeGenerator ([this] (auto& s) { s.intensity = (float) intensity.getValue(); }); };
    addAndMakeVisible (intensity);
    setUpLabel (intensityLabel, "Intensidad");
    setUpLabel (intensityValue, {}, juce::Justification::centred, true);
    addAndMakeVisible (intensityLabel);
    addAndMakeVisible (intensityValue);

    for (int f = 0; f < (int) bs::FillLength::Count; ++f)
        fillBox.addItem (bs::getFillLengthName ((bs::FillLength) f), f + 1);
    fillBox.setTooltip (u8 ("Lo que dura el fill, contado desde el final de la zona (o del loop) hacia atrás. Actúa en el modo Fill y en «Fill de sección»."));
    fillBox.onChange = [this] { changeGenerator ([this] (auto& s) { s.fillLength = (bs::FillLength) (fillBox.getSelectedId() - 1); }); };
    addAndMakeVisible (fillBox);
    setUpLabel (fillLabel, u8 ("Duración del fill"));
    addAndMakeVisible (fillLabel);

    for (int t = 0; t < (int) bs::TomSource::Count; ++t)
        tomBox.addItem (bs::getTomSourceName ((bs::TomSource) t), t + 1);
    tomBox.setTooltip (u8 ("De dónde salen los toms de los fills cuando tu loop no tiene: «Creados» nace de tu caja y tu kick; los demás son baterías "
                           "sampleadas. Si tu loop ya trae toms, se usan los tuyos y esta lista se apaga."));
    tomBox.onChange = [this] { processor.setTomSource ((bs::TomSource) (tomBox.getSelectedId() - 1)); };
    addAndMakeVisible (tomBox);
    setUpLabel (tomLabel, "Toms");
    addAndMakeVisible (tomLabel);

    for (int source = 0; source < (int) bs::PercSource::Count; ++source)
        if (bs::isPercSourceAvailable ((bs::PercSource) source))
            percBox.addItem (bs::getPercSourceName ((bs::PercSource) source), source + 1);
    percBox.setTooltip (u8 ("La percusión de los géneros que la llevan (salsa, cumbia, samba, afro…) cuando tu loop no tiene. Acústica y Máquina son "
                            "samples, Creada sale de tus sonidos y Apagada la quita. No actúa en Caos."));
    percBox.onChange = [this] { processor.setPercSource ((bs::PercSource) (percBox.getSelectedId() - 1)); };
    addAndMakeVisible (percBox);
    setUpLabel (percLabel, u8 ("Percusión"));
    addAndMakeVisible (percLabel);

    candidatesBar.onAudition = [this] (int i) { processor.auditionCandidate (i); };
    candidatesBar.onAccept = [this] { processor.acceptCandidate(); };
    candidatesBar.onCancel = [this] { processor.cancelCandidates(); };
    candidatesBar.onSendToLive = [this] { sendCandidatesToLive(); };
    addChildComponent (candidatesBar);

    // --- En directo ----------------------------------------------------------
    for (int bars : { 2, 4, 8, 16 })
        evolveBox.addItem (juce::String (bars) + " compases", bars);
    evolveBox.setTooltip (u8 ("Cada cuántos compases cambia el patrón mientras Evolucionar está encendido."));
    evolveBox.onChange = [this] { changeGenerator ([this] (auto& s) { s.evolveBars = evolveBox.getSelectedId(); }); };
    evolveButton.setTooltip (u8 ("Mientras el DAW suena, el dado tira solo: el patrón cambia al empezar un compás, con el modo, el género y la intensidad "
                                 "del dado. Otro clic lo para y se queda el patrón que suena."));
    evolveButton.onClick = [this] { changeGenerator ([] (auto& s) { s.evolve = ! s.evolve; }); };
    addAndMakeVisible (evolveBox);
    addAndMakeVisible (evolveButton);
    setUpLabel (evolveLabel, u8 ("El dado, solo"));
    setUpLabel (evolveBoxLabel, "Cambia cada");
    addAndMakeVisible (evolveLabel);
    addAndMakeVisible (evolveBoxLabel);

    // --- Patron --------------------------------------------------------------
    viewWave.setTooltip (u8 ("Todos los golpes en una sola línea, como un sample troceado. Es la vista más cómoda para cambiar el orden."));
    viewLanes.setTooltip (u8 ("Una fila por instrumento, con su silencio (M), su solo (S) y su candado. Arrastra un golpe a otra fila para cambiarle "
                              "el instrumento."));
    viewWave.onClick  = [this] { patternView.startViewTransition(); processor.setViewMode (BeatShufflerProcessor::ViewMode::Wave);  updateEditButtons(); patternView.sessionChanged(); };
    viewLanes.onClick = [this] { patternView.startViewTransition(); processor.setViewMode (BeatShufflerProcessor::ViewMode::Lanes); updateEditButtons(); patternView.sessionChanged(); };
    addAndMakeVisible (viewWave);
    addAndMakeVisible (viewLanes);

    for (int d = 0; d < (int) bs::GridDivision::Count; ++d)
        gridBox.addItem (bs::getGridName ((bs::GridDivision) d), d + 1);
    gridBox.setTooltip (u8 ("Los pasos a los que se ajustan los golpes al moverlos a mano. T son tresillos; «Libre» no ajusta nada. "
                            "No cambia lo que ya está puesto."));
    gridBox.onChange = [this]
    {
        auto g = processor.getGroove();
        g.grid = (bs::GridDivision) (gridBox.getSelectedId() - 1);
        processor.setGroove (g);
        updateGrooveControls();
    };
    addAndMakeVisible (gridBox);
    setUpLabel (gridLabel, "Rejilla", juce::Justification::centredRight);
    addAndMakeVisible (gridLabel);

    setUpKnob (swing, 0.0, 1.0, 0.0);
    swing.setTooltip (u8 ("Retrasa los contratiempos de todo el patrón. Con 67 % suena a tresillo. Doble clic: 0 %.\n"
                          "Con la rejilla en 1/4 o 1/8 mueve las corcheas; en las demás, las semicorcheas. No actúa con las rejillas de tresillo (T)."));
    swing.onValueChange = [this]
    {
        auto g = processor.getGroove();
        g.swing = (float) swing.getValue();
        processor.setGroove (g);
        updateGrooveControls();
    };
    addAndMakeVisible (swing);
    setUpLabel (swingLabel, {}, juce::Justification::centredLeft);
    addAndMakeVisible (swingLabel);

    undoButton.onClick = [this] { processor.undo(); };
    redoButton.onClick = [this] { processor.redo(); };
    deleteButton.onClick = [this] { patternView.deleteSelection(); };
    originalButton.setTooltip (u8 ("Vuelve al patrón tal como lo grabaste, con todos sus golpes en su sitio. Se puede deshacer."));
    originalButton.onClick = [this] { processor.resetToOriginal(); };
    addAndMakeVisible (undoButton);
    addAndMakeVisible (redoButton);
    addAndMakeVisible (deleteButton);
    addAndMakeVisible (originalButton);

    setUpLabel (zoneLabel, {}, juce::Justification::centredRight);
    zoneLabel.setInterceptsMouseClicks (true, false);
    zoneLabel.setTooltip (u8 ("La parte del loop que cambia el dado. Arrastra en la regla para marcarla; doble clic en la regla, todo el loop. "
                              "Esc la quita."));
    addAndMakeVisible (zoneLabel);

    legend.onToggleLock = [this] (bs::DrumClass c) { processor.toggleLock (c); };
    addAndMakeVisible (waveform);
    addChildComponent (patternView);
    patternView.onSelectionChanged = [this] { updateEditButtons(); };
    addAndMakeVisible (legend);

    // --- Llevar al DAW -------------------------------------------------------
    dragAudio.setTooltip (u8 ("Arrástralo a una pista de audio: tu patrón en un WAV que dura el loop exacto, con el silencio, el solo y la salida que tengas puestos."));
    dragMidi.setTooltip (u8 ("Arrástralo a una pista MIDI o a un Drum Rack: tu patrón, con una nota por golpe (C1 kick, D1 caja, F#1 hat…) y su fuerza."));
    dragOrigMidi.setTooltip (u8 ("Arrástralo a una pista MIDI: lo que grabaste, sin tus cambios. Sirve para doblar la batería original con otros sonidos."));
    dragStems.setTooltip (u8 ("Arrástralo al DAW: un WAV por instrumento, todos de la misma duración. En Ableton, mantén Ctrl al soltar para que cada uno "
                              "caiga en su pista."));

    dragAudio.createFiles    = [this] { return exportForDrag (bs::Exporter::Audio); };
    dragMidi.createFiles     = [this] { return exportForDrag (bs::Exporter::Midi); };
    dragOrigMidi.createFiles = [this] { return exportForDrag (bs::Exporter::MidiOriginal); };
    dragStems.createFiles    = [this] { return exportForDrag (bs::Exporter::Stems); };

    for (auto* chip : { &dragAudio, &dragMidi, &dragOrigMidi, &dragStems })
    {
        chip->onDragged = [this] (const juce::StringArray& files)
        {
            flash (files.size() == 1 ? "arrastrado " + juce::File (files[0]).getFileName()
                                     : "arrastrados " + juce::String (files.size()) + " archivos");
        };
        addAndMakeVisible (*chip);
    }

    exportButton.setTooltip (u8 ("Guarda de una vez el audio, los dos MIDI y los stems en la carpeta que elijas."));
    exportButton.onClick = [this] { exportAllTo(); };
    folderButton.setTooltip (u8 ("Abre la carpeta donde se guarda lo que arrastras (Documentos\\BeatShuffler\\Exports)."));
    folderButton.onClick = [] { auto f = bs::Exporter::defaultFolder(); f.createDirectory(); f.revealToUser(); };
    addAndMakeVisible (exportButton);
    addAndMakeVisible (folderButton);

    liveClipButton.onClick = [this] { loadLiveClip(); };
    sendLiveButton.onClick = [this] { sendMidiToLive(); };
    sectionFillButton.onClick = [this] { processor.setSectionFills (! processor.getSectionFills()); updateGeneratorControls(); updateLive(); };
    addChildComponent (sectionFillButton);
    scenesButton.onClick = [this] { processor.setScenePatterns (! processor.getScenePatterns()); updateLive(); };
    addChildComponent (scenesButton);
    addChildComponent (liveClipButton);
    addChildComponent (sendLiveButton);

    // Las guias, encima de todo
    addChildComponent (guide);

    // Nombres para las pruebas y para las marcas numeradas del manual (docs/manual)
    for (const auto& [control, id] : std::initializer_list<std::pair<juce::Component*, const char*>> {
             { &status, "estado" }, { &meter, "medidores" }, { &settingsButton, "ajustes" }, { &helpButton, "ayuda" },
             { &recordButton, "grabar" }, { &barButtons[0], "compases" }, { &sensitivity, "sensibilidad" },
             { &separationButtons[0], "separar" }, { &listenPattern, "escuchar" }, { &outputKnob, "salida" },
             { &dice, "dado" }, { &modeButtons[0], "modo" }, { &styleBox, "genero" }, { &intensity, "intensidad" },
             { &fillBox, "fill" }, { &tomBox, "toms" }, { &percBox, "percusion" }, { &candidatesBar, "propuestas" },
             { &evolveButton, "evolucionar" }, { &evolveBox, "cada" }, { &sectionFillButton, "fill-de-seccion" }, { &scenesButton, "patron-por-escena" },
             { &viewWave, "onda" }, { &viewLanes, "carriles" }, { &gridBox, "rejilla" }, { &swing, "swing" },
             { &undoButton, "deshacer" }, { &originalButton, "original" }, { &zoneLabel, "zona" }, { &patternView, "patron" }, { &legend, "instrumentos" },
             { &dragAudio, "audio" }, { &dragMidi, "midi" }, { &dragOrigMidi, "midi-original" }, { &dragStems, "stems" },
             { &exportButton, "exportar" }, { &folderButton, "carpeta" },
             { &liveClipButton, "clip-de-live" }, { &sendLiveButton, "midi-a-live" } })
        control->setComponentID (id);

    updateBarButtons();
    updateListenButtons();
    updateSeparationButtons();
    updateGrooveControls();
    updateGeneratorControls();
    updateEditButtons();
    applyColours();

    setOpaque (true);   // pinta todo su fondo: asi mover el cursor no recompone la ventana entera
    setSize (baseWidth, baseHeight);

    refreshFromProcessor();
    startTimerHz (framesPerSecond);   // cursor, golpes que se iluminan y medidores

    // Como en toda la familia: el tour se abre solo en cada instancia nueva hasta que se marca que no
    if (! processor.wasTourShown() && ! bs::UserSettings::get().isTourDisabled())
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<BeatShufflerMainView> (this)]
                                         { if (safe != nullptr && ! safe->guide.isRunning()) safe->startTour (true); });
}

BeatShufflerMainView::~BeatShufflerMainView()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

//==============================================================================
void BeatShufflerMainView::showSettingsMenu()
{
    juce::PopupMenu sizes, menu;
    const float current = getScale ? getScale() : 1.0f;
    for (int s : { 75, 100, 125, 150 })
        sizes.addItem (200 + s, juce::String (s) + " %", true, std::abs (current * 100.0f - (float) s) < 2.0f);

    menu.addSubMenu (u8 ("Tamaño de la ventana"), sizes);
    menu.addItem (1, u8 ("Modo día"), true, Palette::isDayMode());
    menu.addSeparator();
    const int learned = processor.getLearnedCount();
    menu.addItem (2, "Olvidar lo aprendido de mis correcciones (" + juce::String (learned) + ")", learned > 0);

    juce::Component::SafePointer<BeatShufflerMainView> safe (this);
    menu.setLookAndFeel (&lookAndFeel);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&settingsButton), [safe] (int result)
    {
        if (safe == nullptr || result == 0)
            return;

        if (result == 1)            safe->setDayMode (! Palette::isDayMode());
        else if (result == 2)       safe->processor.forgetLearning();
        else if (safe->onScaleRequest)
            safe->onScaleRequest ((float) (result - 200) / 100.0f);
    });
}

void BeatShufflerMainView::setDayMode (bool day)
{
    Palette::setDayMode (day);
    bs::UserSettings::get().setDayMode (day);
    applyColours();
}

void BeatShufflerMainView::scaleChanged()
{
    // La letra pequena depende de la escala: los titulos cambian de ancho y las etiquetas de cuerpo
    resized();
    sendLookAndFeelChange();
    repaint();
}

void BeatShufflerMainView::applyColours()
{
    lookGeneration = Palette::generation();
    lookAndFeel.refreshColours();

    for (auto& b : barButtons)          tint (b, sectionColour (Section::Record));
    for (auto& b : separationButtons)   tint (b, sectionColour (Section::Separate));
    for (auto& b : modeButtons)         tint (b, sectionColour (Section::Dice));
    for (auto* b : { &listenPattern, &listenInput })   tint (*b, sectionColour (Section::Listen));
    for (auto* b : { &viewWave, &viewLanes })          tint (*b, sectionColour (Section::Pattern));
    tint (evolveButton, sectionColour (Section::Live));
    tint (sectionFillButton, sectionColour (Section::Live));
    tint (scenesButton, sectionColour (Section::Live));

    sensitivity.setColour (juce::Slider::rotarySliderFillColourId, sectionColour (Section::Record));
    outputKnob.setColour (juce::Slider::rotarySliderFillColourId, sectionColour (Section::Listen));
    intensity.setColour (juce::Slider::rotarySliderFillColourId, sectionColour (Section::Dice));
    swing.setColour (juce::Slider::rotarySliderFillColourId, sectionColour (Section::Pattern));

    for (auto* child : getChildren())
        if (auto* label = dynamic_cast<juce::Label*> (child))
            label->setColour (juce::Label::textColourId, Palette::dim);
    for (auto* value : { &sensitivityValue, &outputValue, &intensityValue, &zoneLabel, &separationText })
        value->setColour (juce::Label::textColourId, Palette::text);

    for (int i = 0; i < numSections; ++i)
        helpDots[(size_t) i].setTint (sectionColour ((Section) i));

    candidatesBar.recolour();
    guide.recolour();
    lastSessionVersion = -1;      // la leyenda y el patron, con sus colores nuevos
    sendLookAndFeelChange();
    patternView.sessionChanged();
    refreshFromProcessor();
    repaint();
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
    separationText.setText (describeSeparation (processor.getSeparation()), juce::dontSendNotification);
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
    swingLabel.setText (swingAvailable ? "Swing " + percent (g.swing) : u8 ("Swing —"), juce::dontSendNotification);
}

juce::StringArray BeatShufflerMainView::exportForDrag (int what)
{
    const auto& session = processor.getSession();
    juce::StringArray paths;

    if (! session.recording.isValid() || session.slices.empty())
        return paths;

    // Se guardan en Documentos/BeatShuffler/Exports para que Ableton siempre
    // los encuentre (con "Recopilar todo y guardar" se copian al proyecto).
    const auto files = bs::Exporter::exportTo (session, processor.getGroove(), bs::Exporter::defaultFolder(), what, processor.getExportMix(),
                                               bs::Exporter::namePrefix (processor.getSongName(), processor.getSongSection()));

    for (const auto& f : { files.audio, files.midi, files.midiOriginal })
        if (f.existsAsFile())
            paths.add (f.getFullPathName());

    for (const auto& f : files.stems)
        paths.add (f.getFullPathName());

    if (paths.isEmpty())
        flash ("no se pudo crear el archivo en " + bs::Exporter::defaultFolder().getFullPathName(), true);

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
                                                                         folder, bs::Exporter::All, safe->processor.getExportMix(),
                                                                         bs::Exporter::namePrefix (safe->processor.getSongName(), safe->processor.getSongSection()));
                              const int count = (files.audio.existsAsFile() ? 1 : 0) + (files.midi.existsAsFile() ? 1 : 0)
                                              + (files.midiOriginal.existsAsFile() ? 1 : 0) + files.stems.size();
                              safe->flash ("exportados " + juce::String (count) + " archivos en " + folder.getFileName());
                          });
}

void BeatShufflerMainView::updateLive()
{
    auto& link = processor.link();
    const bool connected = link.alive();
    const auto recording = processor.getRecorder().getState();
    const bool busy = recording == bs::SyncRecorder::State::Armed || recording == bs::SyncRecorder::State::Recording;

    if (liveClipButton.isVisible() != (connected || liveTicket != 0))
    {
        liveClipButton.setVisible (! liveClipButton.isVisible());
        sendLiveButton.setVisible (liveClipButton.isVisible());
        resized();
    }

    // Encendido se queda aunque MASTER LINK no este: suena con los localizadores guardados y se tiene que poder apagar
    const bool fills = processor.getSectionFills();
    if (sectionFillButton.isVisible() != (connected || fills))
        sectionFillButton.setVisible (! sectionFillButton.isVisible());
    if (sectionFillButton.isVisible())
    {
        sectionFillButton.setToggleState (fills, juce::dontSendNotification);

        const auto& sections = processor.getSections();
        juce::String now;
        if (fills && processor.areSectionFillsPaused())
            now = u8 (" Ahora espera: suenan clips de la vista Session.");
        else if (fills && sections.empty())
            now = u8 (" Ahora no hay ninguno: crea localizadores en el Arrangement.");
        else if (fills)
        {
            const auto next = std::find_if (sections.begin(), sections.end(), [host = processor.getHostPpq()] (const auto& s) { return s.beat > host; });
            now = next == sections.end() ? u8 (" Ya no queda ninguno por delante.")
                                         : " El siguiente: " + (next->name.isNotEmpty() ? next->name.substring (0, 40) : juce::String ("sin nombre")) + ".";
        }
        sectionFillButton.setTooltip (u8 ("Un fill justo antes de cada localizador del Arrangement de Live, con el género, la intensidad y la duración de fill del dado. Tu patrón no cambia.") + now);
    }

    const bool scenes = processor.getScenePatterns();
    if (scenesButton.isVisible() != (connected || scenes))
        scenesButton.setVisible (! scenesButton.isVisible());
    if (scenesButton.isVisible())
    {
        const auto name = scenes ? processor.getSceneName() : juce::String();
        const auto next = scenes ? processor.getNextSceneName() : juce::String();
        const auto shorten = [] (const juce::String& s, int most) { return s.length() > most ? s.substring (0, most - 1).trimEnd() + u8 ("…") : s; };
        scenesButton.setToggleState (scenes, juce::dontSendNotification);
        scenesButton.setButtonText (name.isEmpty() ? u8 ("Patrón por escena") : "Escena: " + shorten (name, 20));

        juce::String now;
        if (scenes && ! connected)
            now = u8 (" Ahora no hay señal de MASTER LINK.");
        else if (next.isNotEmpty())
            now = " Va a entrar: " + shorten (next, 40) + ".";
        else if (name.isNotEmpty())
            now = u8 (" Estás en: ") + shorten (name, 40) + ".";
        else if (scenes)
            now = " Lanza una escena en Live para empezar.";
        scenesButton.setTooltip (u8 ("Cada escena de Live con su patrón: al lanzarla entra el suyo, y lo que cambias se queda en ella. Las que no toques comparten el que había al empezar.") + now);
    }
    if (const auto elsewhere = processor.takeSceneNotice(); elsewhere.isNotEmpty())
        flash (u8 ("ese cambio era de otra escena: ") + elsewhere.substring (0, 40));

    candidatesBar.setLive (connected, liveTicket == 0 && ! busy);

    if (liveClipButton.isVisible())
    {
        const auto info = link.info();
        const auto why = bs::LiveClips::whyNot (connected, info.clip);
        liveClipButton.setEnabled (! busy && why.isEmpty());
        liveClipButton.setTooltip (busy ? u8 ("Para la grabación antes de cargar un audio.")
                                   : why.isNotEmpty() ? why + "."
                                   : u8 ("Carga el clip seleccionado en Live, solo el trozo que usa y con su tempo: ")
                                         + juce::String::fromUTF8 (info.clip.name.c_str()).substring (0, 60) + ".");

        const bool hasNotes = processor.getSession().recording.isValid() && ! processor.getPattern().hits.empty();
        sendLiveButton.setEnabled (connected && hasNotes && liveTicket == 0 && ! busy && ! processor.isAnalyzing());
        sendLiveButton.setTooltip (! hasNotes ? u8 ("Crea en Live un clip MIDI con tu patrón. Graba o carga antes una batería.")
                                              : u8 ("Crea en Live un clip MIDI con tu patrón, sin arrastrarlo: en la pista MIDI seleccionada, o en una nueva, en la vista Session."));

        if (liveTicket != 0)
        {
            const bool answered = info.answer.ticket == liveTicket;
            if (answered || juce::Time::getMillisecondCounter() - liveSince > bs::LiveClips::patience)
            {
                if (! answered)
                    stopSending (u8 ("Live no ha contestado. Mira si ha llegado antes de repetirlo"), true);
                else if (info.answer.ok)
                {
                    if (! std::exchange (grouping, false))
                        ++inLive;
                    sendNextToLive();
                }
                else if (grouping && info.answer.error == "Orden desconocida")
                    stopSending (u8 ("tu MASTER LINK es anterior: vuelve a ponerlo desde el navegador de Live"), true);
                else
                    stopSending (info.answer.error.empty() ? u8 ("Live no lo ha aceptado") : juce::String::fromUTF8 (info.answer.error.c_str()), true);
            }
        }
    }
}

void BeatShufflerMainView::loadLiveClip()
{
    // El de ahora mismo, no el de la ultima mirada
    auto& link = processor.link();
    const auto clip = link.info().clip;
    auto error = bs::LiveClips::whyNot (link.alive(), clip);

    if (error.isEmpty())
    {
        const auto region = bs::LiveClips::regionOf (clip);
        error = processor.loadAudioFile (juce::File (juce::String::fromUTF8 (clip.path.c_str())), &region);
    }
    flash (error.isNotEmpty() ? error : "cargando de Live " + juce::String::fromUTF8 (clip.name.c_str()), error.isNotEmpty());
}

void BeatShufflerMainView::sendMidiToLive()
{
    sendToLive ({ { juce::String(), processor.getPattern() } });
}

void BeatShufflerMainView::sendCandidatesToLive()
{
    std::vector<std::pair<juce::String, bs::Pattern>> patterns;
    for (int i = 0; i < processor.getNumCandidates(); ++i)
        patterns.push_back ({ juce::String::charToString ((juce::juce_wchar) ('A' + i)), processor.getCandidate (i) });
    sendToLive (patterns);
}

void BeatShufflerMainView::sendToLive (const std::vector<std::pair<juce::String, bs::Pattern>>& patterns)
{
    if (! processor.getSession().recording.isValid() || liveTicket != 0)
        return;

    toLive.clear();
    inLive = 0;
    grouping = false;

    const auto section = bs::Exporter::namePrefix ({}, processor.getSongSection()).upToLastOccurrenceOf (" - ", false, false);
    auto session = processor.getSession();
    for (const auto& [label, pattern] : patterns)
    {
        session.pattern = pattern;
        auto midi = bs::LiveClips::fromMidiFile (bs::Exporter::buildMidi (session, processor.getGroove(), false, processor.getExportMix()));
        if (midi.notes.size() > bs::LiveClips::maxNotes)
        {
            toLive.clear();
            return flash (u8 ("el patrón tiene demasiados golpes para enviarlo: arrástralo como MIDI"), true);
        }
        if (! midi.notes.empty())
            toLive.push_back ({ "BeatShuffler" + (label.isEmpty() ? label : " " + label) + (section.isEmpty() ? section : " - " + section),
                                label, session.recording.lengthInQuarters(), std::move (midi.notes) });
    }
    if (toLive.empty())
        return flash (u8 ("no hay golpes que enviar: están todos en silencio"), true);

    // Juntos: sin esto, con una pista que no es MIDI seleccionada, Live haria una pista por clip
    if (toLive.size() > 1)
    {
        grouping = true;
        liveTicket = processor.link().groupClips ((int) toLive.size(), "BeatShuffler");
        liveSince = juce::Time::getMillisecondCounter();
        if (liveTicket == 0)
            return stopSending (u8 ("MASTER LINK no contesta. Comprueba que sigue en una pista del proyecto"), true);
        flash (u8 ("enviando las propuestas a Live…"));
    }
    else
        sendNextToLive();
}

void BeatShufflerMainView::sendNextToLive()
{
    if (inLive >= toLive.size())
        return stopSending (toLive.size() > 1 ? juce::String (toLive.size()) + u8 (" clips MIDI creados en Live, en la vista Session")
                                              : u8 ("clip MIDI creado en Live, en la vista Session"), false);

    const auto& clip = toLive[inLive];
    liveTicket = processor.link().createClip (clip.name.toStdString(), clip.beats, clip.notes);
    liveSince = juce::Time::getMillisecondCounter();
    if (liveTicket == 0)
        stopSending (u8 ("MASTER LINK no contesta. Comprueba que sigue en una pista del proyecto"), true);
    else if (toLive.size() == 1)
        flash (u8 ("enviando el patrón a Live…"));
}

void BeatShufflerMainView::stopSending (const juce::String& message, bool warning)
{
    juce::String arrived;
    if (warning && inLive > 0)
    {
        arrived = "solo han llegado ";
        for (size_t i = 0; i < inLive; ++i)
            arrived << (i == 0 ? "" : i + 1 == inLive ? " y " : ", ") << toLive[i].label;
        if (inLive == 1)
            arrived = "solo ha llegado " + toLive[0].label;
        arrived << ": ";
    }
    liveTicket = 0;     // antes de avisar: flash() vuelve a pasar por updateLive
    grouping = false;
    toLive.clear();
    inLive = 0;
    flash (arrived + message, warning);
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
                              : "cargando " + file.getFileName() + (paths.size() > 1 ? " (se carga un archivo cada vez)" : ""), error.isNotEmpty());
}

void BeatShufflerMainView::flash (const juce::String& message, bool warning)
{
    flashText = message;
    flashWarning = warning;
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
    intensityValue.setText (percent (s.intensity), juce::dontSendNotification);
    fillBox.setSelectedId ((int) s.fillLength + 1, juce::dontSendNotification);
    fillBox.setEnabled (s.mode == bs::GenMode::Fill || processor.getSectionFills());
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
        return "Zona: todo el loop";

    const double qpb = s.recording.quartersPerBar();
    return "Zona: de " + formatPosition (s.selectionStart, qpb) + " a " + formatPosition (s.selectionEnd, qpb);
}

//==============================================================================
void BeatShufflerMainView::timerCallback()
{
    // El cursor y los medidores se mueven en cada fotograma. El resto (textos, botones, ayuda) cambia pocas
    // veces: se repasa al momento si pasa algo y, si no, 10 veces por segundo.
    using State = bs::SyncRecorder::State;
    const auto state = processor.getRecorder().getState();

    // Otra ventana ha cambiado de dia a noche: esta tambien
    if (lookGeneration != Palette::generation())
        applyColours();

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
        flashWarning = true;
        flashUntil = juce::Time::getMillisecondCounter() + 4000;
    }

    for (auto& b : barButtons)
        b.setEnabled (! busy);

    updateLive();

    updateBarButtons();

    // Una palabra en su color y, al lado, lo que significa
    juce::String code, meaning;
    juce::Colour colour = Palette::dim;
    const auto say = [&] (const juce::String& c, const juce::String& m, juce::Colour col) { code = c; meaning = m; colour = col; };
    const auto dot = u8 ("  ·  ");
    bool showPattern = false;

    if (state == State::Armed)
    {
        recordButton.setMode (bs::RecordButton::Mode::Armed, 0.0f);
        say ("ARMADO", processor.isStandalone() ? u8 ("dale a Tocar: graba desde el siguiente compás") : u8 ("dale a Play en el DAW: graba desde el siguiente compás"), Palette::danger);
        waveform.showEmpty (u8 ("Esperando al siguiente compás…\n") + juce::String (recorder.getArmedBars()) + " compases");
        lastSessionVersion = -1;
    }
    else if (state == State::Recording)
    {
        const auto target = recorder.getTargetLength();
        const auto recorded = recorder.getNumRecorded();
        const int numBars = recorder.getArmedBars();
        const float progress = target > 0 ? (float) recorded / (float) target : 0.0f;

        recordButton.setMode (bs::RecordButton::Mode::Recording, progress);
        say ("GRABANDO", {}, Palette::danger);

        if (target > 0)
        {
            const double qpb = recorder.getRecordingQuartersPerBar();
            const double spq = (double) target / (numBars * qpb);
            const int bar = juce::jlimit (1, numBars, (int) (recorded / (spq * qpb)) + 1);

            meaning = u8 ("compás ") + juce::String (bar) + " de " + juce::String (numBars);
            waveform.showLive (recorder.getLiveBuffer(), recorded, target, spq, qpb, numBars);
        }

        lastSessionVersion = -1;
    }
    else
    {
        recordButton.setMode (bs::RecordButton::Mode::Idle, 0.0f);

        switch (recorder.getLastError())
        {
            case Error::TooLong:           say ("AVISO", u8 ("la grabación es demasiado larga para este tempo"), Palette::warning); break;
            case Error::TransportStopped:  say ("AVISO", processor.isStandalone() ? u8 ("grabación cancelada: se ha parado antes de terminar") : u8 ("grabación cancelada: el DAW se paró antes de terminar"), Palette::warning); break;
            case Error::SampleRateChanged: say ("AVISO", u8 ("grabación cancelada: cambió la frecuencia de muestreo"), Palette::warning); break;
            case Error::None:              break;
        }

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
                updateSeparationButtons();
                updateListenButtons();
                sensitivity.setValue (processor.getSensitivity(), juce::dontSendNotification);
                sensitivityValue.setText (percent (processor.getSensitivity()), juce::dontSendNotification);

                // Evolucionar ha cambiado el patron: el dado lo celebra.
                if (processor.getEvolveGeneration() != lastEvolveGeneration)
                {
                    lastEvolveGeneration = processor.getEvolveGeneration();
                    if (lastEvolveGeneration > 0)
                        dice.animateRoll();
                }
                zoneLabel.setText (describeZone(), juce::dontSendNotification);
            }

            if (code.isEmpty())
            {
                const auto& rec = session.recording;

                if (processor.isAnalyzing())
                {
                    const auto what = processor.getAnalysisStatus();
                    say ("ANALIZANDO", (what.isNotEmpty() ? what.toLowerCase().replace ("(hq)", "(HQ)") : juce::String ("detectando golpes")) + u8 ("…  ")
                                           + percent (processor.getAnalysisProgress()), Palette::accent);
                }
                else
                {
                    const int hits = (int) processor.getPattern().hits.size();
                    say (juce::String (hits) + (hits == 1 ? " GOLPE" : " GOLPES"),
                         juce::String (rec.bars) + (rec.bars == 1 ? u8 (" compás") : juce::String (" compases")) + dot + juce::String (rec.bpm, 1) + " BPM", Palette::good);
                    if (processor.getTempoSource().isNotEmpty())
                        meaning << " (" << processor.getTempoSource() << ")";
                    if (processor.getSeparatedHits() > 0)
                        meaning << dot << processor.getSeparatedHits() << " con capas separadas";
                    if (processor.getFalseHitsRemoved() > 0)
                        meaning << dot << processor.getFalseHitsRemoved() << " falsos quitados";
                    if (processor.getAnalysisNote().isNotEmpty())
                    {
                        meaning << dot << processor.getAnalysisNote();
                        colour = Palette::warning;
                    }
                }
            }

            patternView.setPlayhead (processor.getLoopPosition());
        }
        else
        {
            if (code.isEmpty())
            {
                if (processor.isAnalyzing())
                    say ("CARGANDO", u8 ("leyendo el audio…"), Palette::accent);
                else
                    say ("LISTO", u8 ("graba la pista o suelta aquí un clip de audio"), Palette::good);
            }

            waveform.showEmpty ((processor.isStandalone() ? u8 ("Suelta aquí un clip de audio y dale a Tocar\n") : u8 ("Pulsa el botón rojo y dale a Play en tu DAW\n"))
                                + (processor.isStandalone() ? u8 ("O graba lo que entra por tu tarjeta de sonido con el botón rojo.")
                                : u8 (
                                    "Graba 2, 4, 8 o 16 compases de batería desde el siguiente compás.\n"
                                    "O suelta aquí un clip de audio.")));
            if (lastSessionVersion != -2)
            {
                legend.update ({}, {}, 0);
                updateGeneratorControls();
                zoneLabel.setText ({}, juce::dontSendNotification);
                lastSessionVersion = -2;
            }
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
        say (flashWarning ? "AVISO" : "HECHO", flashText, flashWarning ? Palette::warning : Palette::good);

    updateEditButtons();
    status.set (code, meaning, colour);
    status.setTooltip (code + ": " + meaning);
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
    g.setColour (Palette::bg.withAlpha (0.78f));
    g.fillAll();
    g.setColour (Palette::accent.withAlpha (0.10f));
    g.fillRoundedRectangle (r, 9.0f);
    g.setColour (Palette::accent);
    g.drawRoundedRectangle (r, 9.0f, 2.0f);
    g.setColour (Palette::text);
    g.setFont (bs::uiFont (26.0f, true));
    g.drawText (u8 ("Suelta aquí el audio"), r, juce::Justification::centred);
}

void BeatShufflerMainView::paint (juce::Graphics& g)
{
    // Cabecera de la familia: una franja con su linea debajo
    g.fillAll (Palette::bg);
    g.setGradientFill (juce::ColourGradient (Palette::panelTop, 0.0f, 0.0f, Palette::isDayMode() ? Palette::panel : Palette::bg, 0.0f, (float) headerHeight, false));
    g.fillRect (0, 0, getWidth(), headerHeight - 1);
    g.setColour (Palette::panelEdge);
    g.fillRect (0, headerHeight - 1, getWidth(), 1);
    bs::drawLogo (g, juce::Rectangle<float> (17.0f, 3.0f, 230.0f, 50.0f));

    for (int i = 0; i < numSections; ++i)
    {
        const auto section = (Section) i;
        const auto area = sectionArea (section);
        bs::drawPanel (g, area.toFloat(), sectionTitle (section), sectionColour (section),
                       section == Section::Export ? (float) (area.getHeight() - 18) * 0.5f : section == Section::Pattern ? 11.0f : 6.0f);
    }

    // Barra de ayuda: explica lo que hay bajo el raton (o los atajos basicos).
    auto footer = getLocalBounds().removeFromBottom (footerHeight).reduced (margin + 6, 0).toFloat();
    g.setFont (bs::uiFont (12.0f));

    if (hoverHelp.isNotEmpty())
    {
        g.setColour (Palette::accent);
        g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ footer.getX() + 3.0f, footer.getCentreY() }));
        footer.removeFromLeft (13.0f);
        g.setColour (Palette::text);
        g.drawText (hoverHelp.replaceCharacter ('\n', ' '), footer, juce::Justification::centredLeft, true);
    }
    else
    {
        g.setColour (Palette::dim);
        g.drawText (u8 ("En el patrón:  arrastrar mueve  ·  Alt duplica  ·  Mayús cambia el volumen  ·  doble clic borra  ·  "
                        "clic derecho cambia el instrumento  ·  Ctrl + rueda acerca"),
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
        repaint (getLocalBounds().removeFromBottom (footerHeight));
    }
}

juce::Rectangle<int> BeatShufflerMainView::sectionArea (Section section) const
{
    auto area = getLocalBounds().withTrimmedTop (headerHeight + gap).withTrimmedBottom (footerHeight).reduced (margin, 0);
    auto top = area.removeFromTop (rowHeight);
    area.removeFromTop (gap);
    auto middle = area.removeFromTop (rowHeight);
    area.removeFromTop (gap);
    const auto bottom = area.removeFromBottom (exportHeight);
    area.removeFromBottom (gap);

    switch (section)
    {
        case Section::Record:    return top.removeFromLeft (404);
        case Section::Separate:  return top.withTrimmedLeft (404 + gap).withWidth (344);
        case Section::Listen:    return top.withTrimmedLeft (404 + 344 + 2 * gap);
        case Section::Dice:      return middle.removeFromLeft (866);
        case Section::Live:      return middle.withTrimmedLeft (866 + gap);
        case Section::Pattern:   return area;
        case Section::Export:    return bottom;
        case Section::Count:     break;
    }
    return {};
}

void BeatShufflerMainView::placeHelpDots()
{
    for (int i = 0; i < numSections; ++i)
    {
        const auto section = (Section) i;
        const auto area = sectionArea (section);
        const int y = section == Section::Export ? (area.getHeight() - 18) / 2 : section == Section::Pattern ? 11 : 6;
        helpDots[(size_t) i].setTopLeftPosition (area.getX() + 20 + juce::roundToInt (std::ceil (bs::panelTitleWidth (sectionTitle (section)))) + 5, area.getY() + y);
    }
}

void BeatShufflerMainView::resized()
{
    placeHelpDots();

    // Cabecera
    auto header = getLocalBounds().removeFromTop (headerHeight).reduced (margin + 4, 0);
    helpButton.setBounds (header.removeFromRight (32).withSizeKeepingCentre (32, 30));
    header.removeFromRight (6);
    settingsButton.setBounds (header.removeFromRight (32).withSizeKeepingCentre (32, 30));
    header.removeFromRight (14);
    meter.setBounds (header.removeFromRight (250).withSizeKeepingCentre (250, 36));
    header.removeFromRight (16);
    header.removeFromLeft (226);
    status.setBounds (header.withSizeKeepingCentre (header.getWidth(), 32));

    // Lo que va a la derecha de un titulo empieza donde acaba su "?": el ancho depende de la letra (en Mac es mas
    // ancha que Segoe UI) y de la escala (al 60 % la letra pequena crece para poder leerse)
    const auto besideTitle = [this] (Section s, juce::Rectangle<int> r, int usual)
    {
        return r.withLeft (juce::jmax (r.getX() + usual, helpDots[(size_t) s].getRight() + 6));
    };

    // Dentro de un panel, debajo del titulo
    const auto inside = [this] (Section s) { return sectionArea (s).withTrimmedTop (titleHeight - 2).reduced (12, 0).withTrimmedBottom (8); };

    // El nombre encima, el control en medio
    const auto captioned = [] (juce::Rectangle<int>& row, int width, juce::Label& caption, int height = 30)
    {
        auto col = row.removeFromLeft (width);
        caption.setBounds (col.removeFromTop (captionHeight));
        return col.withTrimmedTop (4).withHeight (height);
    };

    // Un mando: nombre arriba, valor debajo
    const auto knob = [] (juce::Rectangle<int> col, juce::Label& caption, juce::Slider& slider, juce::Label& value)
    {
        caption.setBounds (col.removeFromTop (captionHeight));
        value.setBounds (col.removeFromBottom (captionHeight - 2));
        slider.setBounds (col.withSizeKeepingCentre (juce::jmin (col.getWidth(), 48), col.getHeight()));
    };

    // Grabar
    {
        // A la derecha del titulo
        const auto title = besideTitle (Section::Record, sectionArea (Section::Record).withHeight (titleHeight).withTrimmedTop (4).withTrimmedRight (12), 120);
        liveClipButton.setBounds (title.withTrimmedLeft (juce::jmax (0, title.getWidth() - 116)).withHeight (22));

        auto r = inside (Section::Record);
        recordButton.setBounds (r.removeFromLeft (70).withSizeKeepingCentre (70, 70));
        r.removeFromLeft (14);
        auto row = captioned (r, 4 * 50, barsLabel);
        for (auto& b : barButtons)
            b.setBounds (row.removeFromLeft (50).reduced (2, 0));
        r.removeFromLeft (10);
        knob (r, sensitivityLabel, sensitivity, sensitivityValue);
    }

    // Separar capas
    {
        auto r = inside (Section::Separate);
        auto row = r.removeFromTop (32).withTrimmedTop (2);
        const int width = row.getWidth() / (int) separationButtons.size();
        for (auto& b : separationButtons)
            b.setBounds (row.removeFromLeft (width).reduced (2, 0));
        separationText.setBounds (r.withTrimmedTop (6).reduced (2, 0));
    }

    // Escuchar
    {
        auto r = inside (Section::Listen);
        knob (r.removeFromRight (84), outputLabel, outputKnob, outputValue);
        r.removeFromRight (12);
        auto row = captioned (r, r.getWidth(), listenLabel);
        listenPattern.setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (2, 0));
        listenInput.setBounds (row.reduced (2, 0));
    }

    // Dado
    {
        auto r = inside (Section::Dice);
        dice.setBounds (r.removeFromLeft (76).withSizeKeepingCentre (76, 76));
        r.removeFromLeft (12);
        auto modes = captioned (r, 224, modeLabel);
        constexpr int modeWidths[] = { 92, 62, 70 };      // cada uno del ancho de su palabra
        for (size_t m = 0; m < modeButtons.size(); ++m)
            modeButtons[m].setBounds (modes.removeFromLeft (modeWidths[m]).reduced (2, 0));
        r.removeFromLeft (8);
        styleBox.setBounds (captioned (r, 150, styleLabel).reduced (2, 0));
        r.removeFromLeft (4);
        knob (r.removeFromLeft (76), intensityLabel, intensity, intensityValue);
        r.removeFromLeft (4);
        fillBox.setBounds (captioned (r, 98, fillLabel).reduced (2, 0));
        tomBox.setBounds (captioned (r, 94, tomLabel).reduced (2, 0));
        percBox.setBounds (captioned (r, r.getWidth(), percLabel).reduced (2, 0));
    }

    // En directo
    {
        const auto title = besideTitle (Section::Live, sectionArea (Section::Live).withHeight (titleHeight).withTrimmedTop (4).withTrimmedRight (12), 110);
        sectionFillButton.setBounds (title.withTrimmedLeft (juce::jmax (0, title.getWidth() - 120)).withHeight (22));

        auto r = inside (Section::Live);
        evolveButton.setBounds (captioned (r, r.getWidth() / 2, evolveLabel).reduced (2, 0));
        evolveBox.setBounds (captioned (r, r.getWidth(), evolveBoxLabel).reduced (2, 0));

        // Debajo, a todo el ancho: enseña el nombre de la escena
        const auto area = sectionArea (Section::Live).reduced (14, 0);
        scenesButton.setBounds (area.withTop (evolveButton.getBottom() + 4).withHeight (juce::jmin (22, area.getBottom() - 5 - evolveButton.getBottom() - 4)));
    }

    // Patron: la barra de edicion a la altura del titulo, la vista y la leyenda
    {
        const auto area = sectionArea (Section::Pattern);
        auto r = area.reduced (10, 0).withTrimmedBottom (4);
        auto bar = besideTitle (Section::Pattern, r.removeFromTop (40).reduced (0, 6), 100);

        viewWave.setBounds (bar.removeFromLeft (68).reduced (2, 0));
        viewLanes.setBounds (bar.removeFromLeft (92).reduced (2, 0));
        bar.removeFromLeft (12);
        gridLabel.setBounds (bar.removeFromLeft (50));
        bar.removeFromLeft (6);
        gridBox.setBounds (bar.removeFromLeft (84).reduced (0, 1));
        bar.removeFromLeft (14);
        swing.setBounds (bar.removeFromLeft (36).withSizeKeepingCentre (36, 36));
        bar.removeFromLeft (6);
        swingLabel.setBounds (bar.removeFromLeft (84));
        bar.removeFromLeft (8);
        for (auto* b : { &undoButton, &redoButton, &deleteButton })
            b->setBounds (bar.removeFromLeft (36).reduced (2, 0));
        bar.removeFromLeft (6);
        originalButton.setBounds (bar.removeFromLeft (84).reduced (2, 0));
        zoneLabel.setBounds (bar.reduced (4, 0));

        legend.setBounds (r.removeFromBottom (32).reduced (0, 2));
        r.removeFromBottom (2);
        waveform.setBounds (r);
        patternView.setBounds (r);
        {
            const int wide = bs::CandidatesBar::width + (processor.link().alive() ? bs::CandidatesBar::liveWidth : 0);
            candidatesBar.setBounds (r.getRight() - 10 - wide, r.getY() + 30, wide, 40);
        }
    }

    // Llevar al DAW
    {
        auto r = besideTitle (Section::Export, sectionArea (Section::Export).reduced (10, 7), 150);
        folderButton.setBounds (r.removeFromRight (84).withSizeKeepingCentre (80, 30));
        exportButton.setBounds (r.removeFromRight (130).withSizeKeepingCentre (126, 30));
        if (sendLiveButton.isVisible())
            sendLiveButton.setBounds (r.removeFromRight (112).withSizeKeepingCentre (108, 30));
        const int width = juce::jmin (174, r.getWidth() / 4);
        for (auto* chip : { &dragAudio, &dragMidi, &dragOrigMidi, &dragStems })
            chip->setBounds (r.removeFromLeft (width).reduced (3, 0));
    }

    guide.setBounds (getLocalBounds());
}
