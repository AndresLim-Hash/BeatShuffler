#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "AnalysisThread.h"
#include "dsp/StandaloneTransport.h"
#include "dsp/SyncRecorder.h"
#include "dsp/PatternPlayer.h"
#include "model/ScenePatterns.h"
#include "model/SessionState.h"
#include "model/Pattern.h"
#include "gen/PatternGenerator.h"
#include "dsp/DrumAnalyzer.h"
#include "dsp/AudioFileLoader.h"
#include "dsp/AddedKit.h"
#include "link/MasterLink.h"
#include <map>

class BeatShufflerProcessor : public juce::AudioProcessor,
                              private juce::Timer
{
public:
    enum class ListenMode : int { Pattern, Input };

    BeatShufflerProcessor();
    ~BeatShufflerProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                      { return true; }

    const juce::String getName() const override          { return JucePlugin_Name; }
    bool acceptsMidi() const override                    { return false; }
    bool producesMidi() const override                   { return false; }
    bool isMidiEffect() const override                   { return false; }
    double getTailLengthSeconds() const override         { return 0.0; }

    int getNumPrograms() override                        { return 1; }
    int getCurrentProgram() override                     { return 0; }
    void setCurrentProgram (int) override                {}
    const juce::String getProgramName (int) override     { return "Por defecto"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==============================================================================
    // API para la interfaz (hilo de mensajes)
    void startRecording();
    void cancelRecording();

    /** Carga un archivo de audio como si se hubiera grabado. Devuelve el error para el usuario, o
        vacio si se ha empezado a cargar (se lee en segundo plano; ver takeLoadError). */
    juce::String loadAudioFile (const juce::File&, const bs::AudioFileLoader::Region* = nullptr);

    /** MASTER LINK, el dispositivo de Max for Live. Se escucha desde que se abre la ventana por primera vez. */
    masterlink::Receiver& link();
    /** La cancion y la seccion de Live, segun MASTER LINK; vacias si no se saben (o el proyecto no se ha guardado).
        La seccion es la escena del patron que se edita, la que suena, o el ultimo localizador por el que ha pasado la cancion. */
    juce::String getSongName();
    juce::String getSongSection();
    /** Un fallo al leer en segundo plano (una sola vez). */
    juce::String takeLoadError();
    /** De donde sale el tempo del archivo cargado ("del nombre"...); vacio en una grabacion. */
    juce::String getTempoSource() const                  { return tempoSource; }

    int getBars() const noexcept                         { return bars; }
    void setBars (int newBars);

    float getSensitivity() const noexcept                { return sensitivity; }
    void setSensitivity (float newSensitivity);          // vuelve a analizar

    ListenMode getListenMode() const noexcept            { return listenMode.load(); }
    void setListenMode (ListenMode m) noexcept           { listenMode = m; }

    /** Cambia el tipo de un golpe (y el plugin aprende de la correccion). */
    void setSliceClass (int sliceIndex, bs::DrumClass cls);
    /** Cambia el tipo de todos los golpes del mismo sonido que ese. */
    void setGroupClass (int sliceIndex, bs::DrumClass cls);
    int countSameSound (int sliceIndex) const;

    // --- Separacion de capas y aprendizaje -------------------------------------
    bs::SeparationMode getSeparation() const noexcept   { return separation; }
    void setSeparation (bs::SeparationMode m);           // vuelve a analizar
    float getAnalysisProgress() const noexcept           { return analysisProgress.load(); }
    juce::String getAnalysisStatus() const;
    /** Aviso del ultimo analisis (p. ej. modelo HQ no encontrado). */
    juce::String getAnalysisNote() const                 { return analysisNote; }
    int getSeparatedHits() const noexcept                { return separatedHits; }
    int getFalseHitsRemoved() const noexcept             { return falseHitsRemoved; }
    int getLearnedCount() const;
    void forgetLearning();
    void auditionSlice (int sliceIndex);

    // --- Edicion del patron (todo se puede deshacer) -------------------------
    const bs::Pattern& getPattern() const noexcept       { return session.pattern; }
    void applyPatternEdit (const bs::Pattern& newPattern, const juce::String& actionName);
    void resetToOriginal();
    void undo();
    void redo();
    bool canUndo() const                                 { return undoManager.canUndo(); }
    bool canRedo() const                                 { return undoManager.canRedo(); }

    const bs::Groove& getGroove() const noexcept         { return groove; }
    void setGroove (const bs::Groove& g);

    /** Zona de trabajo en negras (logicas). end <= start = sin zona. */
    void setSelection (double start, double end);

    // --- Mute / solo por carril ----------------------------------------------
    const bs::MixState& getMixState() const noexcept     { return mix; }
    /** Lo que se exporta: la mezcla de los carriles con el volumen de salida. */
    bs::MixState getExportMix() const;
    /** Perilla de salida (dB): el unico parametro que ve el DAW, y se puede automatizar. */
    juce::RangedAudioParameter& getOutputParameter() noexcept   { return *outputLevel; }
    void toggleMute (bs::DrumClass);
    /** additive = Ctrl / Cmd + clic (ver MixState::clickSolo). */
    void toggleSolo (bs::DrumClass, bool additive = false);

    enum class ViewMode : int { Wave, Lanes };
    ViewMode getViewMode() const noexcept                { return viewMode; }
    void setViewMode (ViewMode m) noexcept               { viewMode = m; }

    // --- Generador ------------------------------------------------------------
    const bs::GeneratorSettings& getGeneratorSettings() const noexcept { return genSettings; }
    /** Cambia estilo, modo, intensidad... Activar/desactivar 'evolve' arranca o para Evolucionar. */
    void setGeneratorSettings (const bs::GeneratorSettings&);
    void toggleLock (bs::DrumClass);

    /** El tour de bienvenida se abre solo una vez en cada instancia nueva; se guarda con el proyecto. */
    bool wasTourShown() const noexcept                   { return tourShown; }
    void setTourShown() noexcept                         { tourShown = true; }

    /** Toms de los fills cuando la grabacion no tiene. */
    bs::TomSource getTomSource() const noexcept          { return tomSource; }
    void setTomSource (bs::TomSource);
    bs::PercSource getPercSource() const noexcept        { return percSource; }
    void setPercSource (bs::PercSource);
    bool hasRecordedToms() const                         { return bs::AddedKit::hasRecordedToms (session); }

    /** Tira el dado y aplica el resultado (se puede deshacer). */
    void rollDice();

    /** Genera propuestas A/B/C/D; suena la primera. */
    void makeCandidates (int count = 4);
    int getNumCandidates() const noexcept                { return (int) candidates.size(); }
    int getActiveCandidate() const noexcept              { return activeCandidate; }
    const bs::Pattern& getCandidate (int index) const    { return candidates[(size_t) index]; }
    void auditionCandidate (int index);
    void acceptCandidate();
    void cancelCandidates();

    // --- Fill antes de cada seccion (con MASTER LINK) -------------------------
    /** Un fill justo antes de cada localizador del Arrangement de Live. Solo cambia lo que suena: ni el patron
        ni lo que se exporta desde el plugin. Encenderlo da fills nuevos; sin tocar nada son siempre los mismos. */
    bool getSectionFills() const noexcept                { return sectionFills; }
    void setSectionFills (bool);
    struct SectionMark { double beat = 0.0; juce::String name; };
    const std::vector<SectionMark>& getSections() const noexcept   { return sections; }
    /** Suenan clips de la vista Session: los localizadores no cuentan. */
    bool areSectionFillsPaused() const noexcept          { return sessionPlaying; }
    /** Fills ya preparados (todos, cuando coincide con los localizadores que caben). */
    int getNumSectionFills() const noexcept              { return (int) fillPlan.size(); }
    double getHostPpq() const noexcept                   { return player.getHostPpq(); }

    // --- Un patron por escena (con MASTER LINK) -------------------------------
    /** Encendido, cada escena de la vista Session tiene su patron: al lanzarla suena el suyo, y lo que se edita es el de
        la escena que suena. Apagado se queda el que hay; los demas se conservan. */
    bool getScenePatterns() const noexcept               { return scenePatterns; }
    void setScenePatterns (bool);
    /** La escena cuyo patron se ve y se edita, o vacio. */
    juce::String getSceneName() const;
    /** La que ya esta preparada para entrar, o vacio. */
    juce::String getNextSceneName() const;
    /** Escenas con un patron propio. */
    int getNumScenePatterns() const                      { return allScenes().countOwn(); }
    /** Si lo ultimo que se ha deshecho o rehecho era de otra escena, su nombre (una sola vez). */
    juce::String takeSceneNotice()                       { return std::exchange (sceneNotice, {}); }

    /** Numero de variaciones que ha aplicado Evolucionar (para la interfaz). */
    int getEvolveGeneration() const noexcept             { return evolveGeneration; }

    const bs::SyncRecorder& getRecorder() const noexcept { return recorder; }
    const bs::Session& getSession() const noexcept       { return session; }
    /** Cambia cada vez que la sesion cambia (nueva grabacion, analisis, edicion). */
    int getSessionVersion() const noexcept               { return sessionVersion; }
    bool isAnalyzing() const noexcept                    { return analysisRunning; }
    double getLoopPosition() const noexcept              { return player.getLoopPosition(); }
    double getHostBpm() const noexcept                   { return lastBpm.load(); }

    bool isStandalone() const noexcept                   { return wrapperType == wrapperType_Standalone; }
    /** El programa suelto no tiene DAW: lleva su propio transporte. En un plugin, nullptr. */
    bs::StandaloneTransport* getStandaloneTransport() noexcept   { return wrapperType == wrapperType_Standalone ? &standalone : nullptr; }

    /** Picos de entrada y salida desde la ultima lectura (para el medidor). */
    float takeInputPeak() noexcept                       { return inputPeak.exchange (0.0f); }
    float takeOutputPeak() noexcept                      { return outputPeak.exchange (0.0f); }

private:
    std::shared_ptr<masterlink::Receiver> masterLink;
    bs::StandaloneTransport standalone;
    struct EditState
    {
        std::vector<bs::Slice> slices;
        bs::Pattern pattern;
        int scene = 0;          // de que escena es el patron (ver ScenePatterns)
    };

    class EditAction;

    void timerCallback() override;
    void startAnalysis();
    void installRecording (bs::Recording&&);
    void followRecordingTempo();
    void finishFileLoad();
    void rememberCurrentMode();
    bool restoreMode (bs::SeparationMode);
    void rebuildPlayback();
    void performEdit (EditState after, const juce::String& actionName);
    void restoreEditState (const EditState& state);
    /** Tirada del dado sin repetir lo que sonaba, las ultimas tiradas ni 'avoid'. */
    bs::Pattern generate (const bs::Pattern& base, juce::uint32 seed, const std::vector<bs::Pattern>& avoid = {});
    void startEvolving();
    void stopEvolving();
    void queueNextEvolution();
    void updateEvolution();
    void updateSectionFills();
    void readSections();
    void publishFills();
    void updateScenes();
    void enterScene (int key, bool alreadyPlaying);
    void queueScene (int key, double beat);
    void cancelQueuedScene();
    /** Los patrones de todas las escenas, con el que se esta editando en su sitio. */
    bs::ScenePatterns allScenes() const;

    bs::SyncRecorder recorder;
    bs::PatternPlayer player;

    bs::Session session;
    int sessionVersion = 0;
    int bars = 4;
    float sensitivity = 0.5f;
    std::atomic<ListenMode> listenMode { ListenMode::Pattern };
    bs::Groove groove;
    bs::MixState mix;
    ViewMode viewMode = ViewMode::Wave;
    bool tourShown = false;
    juce::UndoManager undoManager { 0, 200 };

    bs::GeneratorSettings genSettings;
    bs::TomSource tomSource = bs::TomSource::Made;
    bs::PercSource percSource = bs::PercSource::Acoustic;
    juce::Random seedSource;
    std::vector<bs::Pattern> recentRolls;   // ultimas tiradas (para no repetirse); se vacia con cada analisis

    std::vector<bs::Pattern> candidates;
    bs::Pattern candidateBase;
    int activeCandidate = -1;

    bool evolving = false;
    bs::Pattern evolveBase, evolveStart;      // de donde parte cada variacion / estado antes de empezar
    bs::Pattern evolveQueued;
    bool evolveHasQueued = false;
    double evolveQueuedAt = 0.0;
    int lastQueuedSwitches = 0;
    int evolveGeneration = 0;

    bool sectionFills = false, sessionPlaying = false;
    juce::uint32 fillSeed = 1;
    std::vector<SectionMark> sections;                      // los ultimos que dijo Live; se guardan con el proyecto
    struct SectionFill { double at = 0.0, length = 0.0; std::shared_ptr<const bs::PlaybackSnapshot> snapshot; };
    std::vector<SectionFill> fillPlan;                      // en orden
    std::vector<double> fillsToMake;                        // el siguiente, al final
    bool fillsStale = false, fillsPublished = false;
    int sectionTicks = 0, emptyReads = 0;

    bool scenePatterns = false;
    bs::ScenePatterns scenes;
    int activeScene = 0;                    // de quien es session.pattern
    int heardScene = 0;                     // la ultima que dijo Live
    juce::uint32 sceneSince = 0;            // cuando se cambio de escena por ultima vez
    juce::StringArray sceneNames;           // la lista de Live, para seguir a las que cambian de nombre
    bool sceneQueued = false;
    int queuedScene = 0;
    double queuedSceneBeat = 0.0;
    bool holdPlayback = false;
    juce::String sceneNotice;

    std::atomic<double> lastBpm { 120.0 };
    std::atomic<double> songPpq { -1.0 };   // por donde va la cancion, tambien parada
    std::atomic<int> lastNumerator { 4 }, lastDenominator { 4 };
    std::atomic<float> inputPeak { 0.0f }, outputPeak { 0.0f };
    juce::AudioParameterFloat* outputLevel = nullptr;
    juce::SmoothedValue<float> outputGain { 1.0f };

    AnalysisThread analysisThread;
    juce::CriticalSection analysisLock;
    std::atomic<int> analysisJobId { 0 };   // solo crece: un trabajo con otro numero ya no hace falta. Se cambia con analysisLock
    int finishedJobId = 0;
    bs::AnalysisResult analysisResult;
    bool analysisRunning = false;
    std::atomic<float> analysisProgress { 0.0f };
    juce::String analysisStatus, analysisNote;
    int separatedHits = 0, falseHitsRemoved = 0;
    bs::SeparationMode separation = bs::SeparationMode::Fast;

    /** Lo que se generaba con cada modo de separacion, para volver a el sin generarlo otra vez. Solo
        en memoria y solo para la grabacion actual: el proyecto guarda el modo activo. */
    struct ModeResult
    {
        float sensitivity = 0.5f;
        std::vector<bs::Slice> slices;
        std::shared_ptr<juce::AudioBuffer<float>> layers;
        bs::ScenePatterns scenes;       // con el patron
        juce::String note;
        int separatedHits = 0, falseHitsRemoved = 0;
        bs::TomSource toms = bs::TomSource::Made;
        bs::PercSource perc = bs::PercSource::Acoustic;
    };
    std::map<bs::SeparationMode, ModeResult> modeResults;

    /** Pistas de la red de la grabacion actual: mover la sensibilidad en HQ no las repite. Solo en
        memoria. stemsOwner es la grabacion de la que son (lo protege analysisLock). */
    bs::StemSeparator::Stems networkStems;
    std::shared_ptr<juce::AudioBuffer<float>> stemsOwner;
    void resetNetworkStems();

    // Archivo cargandose: mientras tanto no se analiza lo anterior (el hilo lo protege analysisLock)
    bool loadingFile = false;
    int finishedLoadId = 0;
    bs::Recording loadedRecording;
    juce::String loadedSource, loadFailure, pendingLoadError, tempoSource;

    /** Rasgos de un golpe tal y como los ve el analisis (para aprender de correcciones). */
    bs::HitFeatures featuresOf (int sliceIndex) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BeatShufflerProcessor)
};
