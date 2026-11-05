#pragma once

#include "PluginProcessor.h"
#include "ui/BeatShufflerLookAndFeel.h"
#include "ui/RecordButton.h"
#include "ui/WaveformView.h"
#include "ui/PatternView.h"
#include "ui/IconButton.h"
#include "ui/ClassLegend.h"
#include "ui/DiceButton.h"
#include "ui/CandidatesBar.h"
#include "ui/DragChip.h"
#include "ui/LevelMeter.h"
#include "ui/QuickGuide.h"

/**
    Toda la interfaz del plugin, dibujada a un tamano fijo (1150 x 816). El
    editor la escala entera, asi todo crece o encoge en proporcion.
*/
class BeatShufflerMainView : public juce::Component,
                             public juce::FileDragAndDropTarget,
                             public juce::TextDragAndDropTarget,
                             private juce::Timer
{
public:
    static constexpr int baseWidth = 1150;
    static constexpr int baseHeight = 816;

    explicit BeatShufflerMainView (BeatShufflerProcessor&);
    ~BeatShufflerMainView() override;

    /** El usuario elige un tamano (0,75 / 1 / 1,25 / 1,5): lo aplica el editor. */
    std::function<void (float)> onScaleRequest;
    std::function<float()> getScale;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

    // Soltar un clip de audio desde el explorador o desde el DAW (algunos pasan la ruta como texto)
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override    { showDropZone (true); }
    void fileDragExit (const juce::StringArray&) override               { showDropZone (false); }
    void filesDropped (const juce::StringArray&, int, int) override;
    bool isInterestedInTextDrag (const juce::String&) override;
    void textDragEnter (const juce::String&, int, int) override         { showDropZone (true); }
    void textDragExit (const juce::String&) override                    { showDropZone (false); }
    void textDropped (const juce::String&, int, int) override;
    bool keyPressed (const juce::KeyPress&) override;

    /** Abre la guia rapida (la primera vez se abre sola). */
    void showGuide();
    void setTheme (bs::ThemeId);

private:
    void timerCallback() override;
    static constexpr int framesPerSecond = 30;       // a 60 la interfaz gastaba el doble de CPU mientras suena
    static constexpr int framesPerQuietRefresh = 3;
    int quietFrames = 0;
    void refreshFromProcessor();
    void updateBarButtons();
    void updateListenButtons();
    void updateSeparationButtons();
    void updateEditButtons();
    void updateGrooveControls();
    void updateGeneratorControls();
    void changeGenerator (const std::function<void (bs::GeneratorSettings&)>& change);
    juce::String describeZone() const;
    juce::StringArray exportForDrag (int what);
    void exportAllTo();
    void flash (const juce::String& message);
    void showSettingsMenu();
    void updateHoverHelp();
    void showDropZone (bool);
    void loadDropped (const juce::StringArray&);

    BeatShufflerProcessor& processor;
    bs::BeatShufflerLookAndFeel lookAndFeel;

    // Cabecera
    bs::IconButton settingsButton { "Ajustes: tema, tamano de la ventana y guia rapida", bs::IconButton::Icon::Gear };
    bs::IconButton helpButton { "Guia rapida y atajos", bs::IconButton::Icon::Help };

    // Fila superior: grabacion
    bs::RecordButton recordButton;
    bs::LevelMeter meter;
    std::array<juce::TextButton, 4> barButtons;
    static constexpr std::array<int, 4> barOptions { 2, 4, 8, 16 };
    juce::Slider sensitivity;
    juce::Label sensitivityLabel;
    juce::Slider outputKnob;
    juce::Label outputLabel;
    std::unique_ptr<juce::SliderParameterAttachment> outputAttachment;
    juce::TextButton listenPattern { "NUEVO" }, listenInput { "ENTRADA" };
    juce::Label listenLabel, barsLabel;
    std::array<juce::TextButton, (size_t) bs::SeparationMode::Count> separationButtons;
    juce::Label separationLabel;

    // Generador
    bs::DiceButton dice;
    std::array<juce::TextButton, 3> modeButtons;
    juce::Label modeLabel, styleLabel, intensityLabel, fillLabel, tomLabel, evolveLabel;
    juce::Label percLabel;
    juce::ComboBox styleBox, fillBox, tomBox, percBox, evolveBox;
    juce::Slider intensity;
    juce::TextButton evolveButton { "EVOLUCIONAR" };
    bs::CandidatesBar candidatesBar;
    int lastEvolveGeneration = 0;

    // Barra de edicion
    juce::TextButton viewWave { "ONDA" }, viewLanes { "CARRILES" };
    juce::ComboBox gridBox;
    juce::Label gridLabel;
    juce::Slider swing;
    juce::Label swingLabel;
    bs::IconButton undoButton { "Deshacer (Ctrl+Z)", bs::IconButton::Icon::Undo };
    bs::IconButton redoButton { "Rehacer (Ctrl+Y)", bs::IconButton::Icon::Redo };
    bs::IconButton deleteButton { "Borrar seleccion (Supr)", bs::IconButton::Icon::Trash };
    juce::TextButton originalButton { "ORIGINAL" };
    juce::Label zoneLabel;

    // Exportar / arrastrar al DAW
    juce::Label exportLabel;
    bs::DragChip dragAudio   { "AUDIO", "WAV del patron", bs::DragChip::Icon::Wave, bs::Palette::accent };
    bs::DragChip dragMidi    { "MIDI", "patron editado", bs::DragChip::Icon::Midi, juce::Colour (0xff4dffb8) };
    bs::DragChip dragOrigMidi { "MIDI ORIGINAL", "lo que se grabo", bs::DragChip::Icon::Midi, juce::Colour (0xffffb02e) };
    bs::DragChip dragStems   { "STEMS", "un WAV por instrumento", bs::DragChip::Icon::Stems, bs::Palette::accent2 };
    juce::TextButton exportButton { "EXPORTAR TODO..." }, folderButton { "CARPETA" };
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String flashText;
    juce::uint32 flashUntil = 0;
    bool dropZoneVisible = false;

    bs::WaveformView waveform;
    bs::PatternView patternView;
    bs::ClassLegend legend;
    bs::QuickGuide guide;
    juce::TooltipWindow tooltips { this, 700 };

    juce::String statusText;
    juce::Colour statusColour;
    juce::String hoverHelp;
    int lastSessionVersion = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BeatShufflerMainView)
};
