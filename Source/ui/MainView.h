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
#include "ui/StatusDisplay.h"
#include "ui/Guide.h"

/**
    Toda la interfaz del plugin, dibujada a un tamano fijo (1150 x 816). El
    editor la escala entera, asi todo crece o encoge en proporcion.

    Cada parte de la ventana es una seccion: un panel con su titulo, su color y un "?" que abre su guia
    (los recorridos estan en EditorHelp.cpp).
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
    /** La ventana ha cambiado de escala: la letra pequena se ajusta para seguir leyendose. */
    void scaleChanged();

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

    //==============================================================================
    // Ayuda (EditorHelp.cpp)
    enum class Section { Record, Separate, Listen, Dice, Live, Pattern, Export, Count };
    static constexpr int numSections = (int) Section::Count;
    static juce::String sectionTitle (Section);
    /** El nombre en los menus y las guias ("Dado"). */
    static juce::String sectionName (Section);
    static juce::Colour sectionColour (Section);

    /** Tour de bienvenida. Cuando se abre solo, ofrece no volver a hacerlo. */
    void startTour (bool automatic);
    void startQuickGuide();
    void startSectionGuide (Section);
    bs::Guide& getGuide() noexcept    { return guide; }

    /** Modo dia o noche; se guarda y vale para todas las ventanas abiertas. */
    void setDayMode (bool);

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
    void flash (const juce::String& message, bool warning = false);
    void showSettingsMenu();
    void showHelpMenu();
    void updateHoverHelp();
    void showDropZone (bool);
    // Ableton Live, con MASTER LINK: los dos botones solo salen cuando el dispositivo esta en el proyecto
    void updateLive();
    void loadLiveClip();
    void sendMidiToLive();
    void sendCandidatesToLive();
    /** Un clip por patron, de uno en uno: cada orden espera la respuesta de la anterior. */
    void sendToLive (const std::vector<std::pair<juce::String, bs::Pattern>>&);
    void sendNextToLive();
    void stopSending (const juce::String& message, bool warning);
    void loadDropped (const juce::StringArray&);
    /** Pone a cada control el color de su seccion en la paleta en uso. */
    void applyColours();
    void placeHelpDots();
    juce::Rectangle<int> sectionArea (Section) const;
    std::vector<bs::Guide::Step> sectionSteps (Section);

    BeatShufflerProcessor& processor;
    bs::BeatShufflerLookAndFeel lookAndFeel;
    int lookGeneration = -1;

    // Cabecera
    bs::StatusDisplay status;
    bs::LevelMeter meter;
    bs::IconButton settingsButton { bs::u8 ("Ajustes: el tamaño de la ventana, el modo día y lo que el plugin ha aprendido de tus correcciones."),
                                    bs::IconButton::Icon::Gear };
    bs::IconButton helpButton { bs::u8 ("Ayuda: el tour, la guía rápida, la guía de cada sección, el modo día y los manuales en PDF."),
                                bs::IconButton::Icon::Help };
    std::array<bs::HelpDot, (size_t) numSections> helpDots;

    // Grabar
    bs::RecordButton recordButton;
    std::array<juce::TextButton, 4> barButtons;
    static constexpr std::array<int, 4> barOptions { 2, 4, 8, 16 };
    juce::Slider sensitivity;
    juce::Label barsLabel, sensitivityLabel, sensitivityValue;
    juce::TextButton liveClipButton { "Clip de Live" };

    // Separar capas
    std::array<juce::TextButton, (size_t) bs::SeparationMode::Count> separationButtons;
    juce::Label separationText;

    // Escuchar
    juce::TextButton listenPattern, listenInput { "La entrada" };
    juce::Slider outputKnob;
    juce::Label listenLabel, outputLabel, outputValue;
    std::unique_ptr<juce::SliderParameterAttachment> outputAttachment;

    // Dado
    bs::DiceButton dice;
    std::array<juce::TextButton, 3> modeButtons;
    juce::ComboBox styleBox, fillBox, tomBox, percBox;
    juce::Slider intensity;
    juce::Label modeLabel, styleLabel, intensityLabel, intensityValue, fillLabel, tomLabel, percLabel;
    bs::CandidatesBar candidatesBar;

    // En directo
    juce::TextButton evolveButton { "Evolucionar" }, sectionFillButton { bs::u8 ("Fill de sección") }, scenesButton { bs::u8 ("Patrón por escena") };
    juce::ComboBox evolveBox;
    juce::Label evolveLabel, evolveBoxLabel;
    int lastEvolveGeneration = 0;

    // Patron
    juce::TextButton viewWave { "ONDA" }, viewLanes { "CARRILES" };
    juce::ComboBox gridBox;
    juce::Slider swing;
    juce::Label gridLabel, swingLabel, zoneLabel;
    bs::IconButton undoButton { bs::u8 ("Deshace el último cambio del patrón (Ctrl+Z)."), bs::IconButton::Icon::Undo };
    bs::IconButton redoButton { "Rehace lo que acabas de deshacer (Ctrl+Y).", bs::IconButton::Icon::Redo };
    bs::IconButton deleteButton { "Borra los golpes elegidos (Supr).", bs::IconButton::Icon::Trash };
    juce::TextButton originalButton { "Original" };
    bs::WaveformView waveform;
    bs::PatternView patternView;
    bs::ClassLegend legend;

    // Llevar al DAW
    bs::DragChip dragAudio    { "Audio", bs::u8 ("WAV del patrón"), bs::DragChip::Icon::Wave, bs::Palette::accent };
    bs::DragChip dragMidi     { "MIDI", bs::u8 ("tu patrón"), bs::DragChip::Icon::Midi, bs::Palette::good };
    bs::DragChip dragOrigMidi { "MIDI original", bs::u8 ("lo que grabaste"), bs::DragChip::Icon::Midi, bs::Palette::accent2 };
    bs::DragChip dragStems    { "Stems", "un WAV por instrumento", bs::DragChip::Icon::Stems, bs::Palette::violet };
    juce::TextButton exportButton { bs::u8 ("Exportar todo…") }, folderButton { "Carpeta" }, sendLiveButton { "MIDI a Live" };
    int liveTicket = 0;                 // la orden que espera respuesta de Live
    juce::uint32 liveSince = 0;
    struct ClipForLive { juce::String name, label; double beats; std::vector<masterlink::Note> notes; };
    std::vector<ClipForLive> toLive;    // lo que se esta enviando
    size_t inLive = 0;                  // cuantos han llegado
    bool grouping = false;              // la orden que espera es la de agrupar, no la de un clip
    std::unique_ptr<juce::FileChooser> chooser;

    juce::String flashText;
    bool flashWarning = false;
    juce::uint32 flashUntil = 0;
    bool dropZoneVisible = false;

    bs::Guide guide;
    juce::TooltipWindow tooltips { this, 700 };

    juce::String hoverHelp;
    int lastSessionVersion = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BeatShufflerMainView)
};
