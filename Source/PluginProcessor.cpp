#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "dsp/Cancellation.h"
#include "dsp/DrumAnalyzer.h"
#include "dsp/HitClassifier.h"
#include "dsp/UserLearning.h"

namespace
{
    const juce::Identifier stateId       { "BeatShufflerState" };
    const juce::Identifier barsId        { "bars" };
    const juce::Identifier sensitivityId { "sensitivity" };
    const juce::Identifier listenId      { "listen" };
    const juce::Identifier gridId        { "grid" };
    const juce::Identifier swingId       { "swing" };
    const juce::Identifier viewId        { "view" };
    const juce::Identifier styleId       { "style" };      // version antigua (numero)
    const juce::Identifier styleKeyId    { "styleKey" };
    const juce::Identifier modeId        { "mode" };
    const juce::Identifier intensityId   { "intensity" };
    const juce::Identifier fillLengthId  { "fillLength" };
    const juce::Identifier evolveBarsId  { "evolveBars" };
    const juce::Identifier lockedId      { "locked" };
    const juce::Identifier mutedId       { "muted" };
    const juce::Identifier soloId        { "solo" };
    const juce::Identifier separationId  { "separation" };
    const juce::Identifier tomSourceId   { "tomSource" };
    const juce::Identifier outputId      { "output" };
    const juce::Identifier tourId        { "tourShown" };
    const juce::Identifier percSourceId  { "percSource" };
    const juce::Identifier sectionFillsId { "sectionFills" };
    const juce::Identifier fillSeedId    { "sectionFillSeed" };
    const juce::Identifier sectionsId    { "Sections" };
    const juce::Identifier sectionId     { "Section" };
    const juce::Identifier beatId        { "beat" };
    const juce::Identifier nameId        { "name" };
    const juce::Identifier scenePatternsId { "scenePatterns" };
    const juce::Identifier scenesId      { "Scenes" };
    const juce::Identifier sceneId       { "Scene" };
    const juce::Identifier indexId       { "index" };
    const juce::Identifier activeId      { "active" };

    constexpr float silenceDb = -60.0f, loudestDb = 6.0f;

    float gainOf (float db)
    {
        return db <= silenceDb ? 0.0f : juce::Decibels::decibelsToGain (db);
    }

    juce::String outputText (float db, int)
    {
        return db <= silenceDb ? juce::String ("Silencio") : juce::String (db, 1) + " dB";
    }

    /** Al reves: lo que escribe el usuario o el DAW. "Silencio" no es un numero: sin esto se leia como 0 dB, a todo volumen. */
    float outputFromText (const juce::String& text)
    {
        const auto t = text.trim();
        if (t.startsWithIgnoreCase ("sil") || t.containsIgnoreCase ("inf") || t.containsChar (juce::juce_wchar (0x221e)))
            return silenceDb;
        return juce::jlimit (silenceDb, loudestDb, t.replaceCharacter (',', '.').getFloatValue());
    }
}

/** Accion deshacible: guarda los golpes y el patron antes y despues. */
class BeatShufflerProcessor::EditAction : public juce::UndoableAction
{
public:
    EditAction (BeatShufflerProcessor& p, EditState b, EditState a)
        : processor (p), before (std::move (b)), after (std::move (a)) {}

    bool perform() override  { processor.restoreEditState (after);  return true; }
    bool undo() override     { processor.restoreEditState (before); return true; }
    int getSizeInUnits() override { return (int) (before.pattern.hits.size() + after.pattern.hits.size()) + 1; }

private:
    BeatShufflerProcessor& processor;
    EditState before, after;
};

BeatShufflerProcessor::BeatShufflerProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    addParameter (outputLevel = new juce::AudioParameterFloat (juce::ParameterID { "output", 1 }, "Salida",
                                                               juce::NormalisableRange<float> (silenceDb, loudestDb, 0.1f, 2.5f), 0.0f,
                                                               juce::AudioParameterFloatAttributes().withStringFromValueFunction (outputText)
                                                                                                    .withValueFromStringFunction (outputFromText)));
    startTimerHz (30);
}

BeatShufflerProcessor::~BeatShufflerProcessor()
{
    stopTimer();

    // Un analisis en marcha usa este objeto: se le cancela (para en decimas de segundo, ver bs::Cancellation)
    // y se le espera sin limite, porque seguir sin el destruiria lo que aun esta usando.
    {
        const juce::ScopedLock lock (analysisLock);
        ++analysisJobId;
    }
    analysisThread.stop();
}

//==============================================================================
bool BeatShufflerProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();

    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;

    return layouts.getMainInputChannelSet() == out;
}

void BeatShufflerProcessor::prepareToPlay (double sampleRate, int)
{
    player.prepare (sampleRate);
    outputGain.reset (sampleRate, 0.02);
    outputGain.setCurrentAndTargetValue (gainOf (outputLevel->get()));
}

void BeatShufflerProcessor::reset()
{
    if (getSampleRate() > 0.0)
        player.prepare (getSampleRate());
}

void BeatShufflerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numInputs = getTotalNumInputChannels();
    const int numOutputs = getTotalNumOutputChannels();
    const int numSamples = buffer.getNumSamples();

    for (int ch = numInputs; ch < numOutputs; ++ch)
        buffer.clear (ch, 0, numSamples);

    juce::Optional<juce::AudioPlayHead::PositionInfo> position;

    if (auto* own = getStandaloneTransport())
        position = own->advance (numSamples, getSampleRate());
    else if (auto* hostPlayHead = getPlayHead())
        position = hostPlayHead->getPosition();

    if (position.hasValue())
    {
        if (const auto bpm = position->getBpm(); bpm.hasValue() && *bpm > 0.0)
            lastBpm = *bpm;
        if (const auto ppq = position->getPpqPosition(); ppq.hasValue())
            songPpq = *ppq;

        if (const auto meter = position->getTimeSignature(); meter.hasValue() && meter->numerator > 0 && meter->denominator > 0)
        {
            lastNumerator = meter->numerator;
            lastDenominator = meter->denominator;
        }
    }

    auto storePeak = [] (std::atomic<float>& target, float value)
    {
        float old = target.load();
        while (value > old && ! target.compare_exchange_weak (old, value)) {}
    };

    storePeak (inputPeak, buffer.getMagnitude (0, numSamples));

    recorder.process (buffer, numSamples, position, getSampleRate());

    const auto recState = recorder.getState();
    const bool recordingActive = recState == bs::SyncRecorder::State::Armed
                              || recState == bs::SyncRecorder::State::Recording;

    // Mientras se graba se escucha la entrada; despues, el patron nuevo.
    const bool playPattern = ! recordingActive
                          && listenMode.load() == ListenMode::Pattern
                          && player.hasPattern();

    if (playPattern)
        buffer.clear();

    player.process (buffer, position, playPattern);

    outputGain.setTargetValue (gainOf (outputLevel->get()));
    outputGain.applyGain (buffer, numSamples);
    storePeak (outputPeak, buffer.getMagnitude (0, numSamples));
}

//==============================================================================
void BeatShufflerProcessor::startRecording()
{
    const int channels = juce::jmax (1, getTotalNumInputChannels());
    recorder.arm (bars, getSampleRate() > 0.0 ? getSampleRate() : 44100.0, channels, lastBpm.load());
    ++sessionVersion;
}

masterlink::Receiver& BeatShufflerProcessor::link()
{
    if (masterLink == nullptr)
        masterLink = masterlink::Receiver::shared();
    return *masterLink;
}

juce::String BeatShufflerProcessor::loadAudioFile (const juce::File& file, const bs::AudioFileLoader::Region* region)
{
    const auto state = recorder.getState();

    if (state == bs::SyncRecorder::State::Armed || state == bs::SyncRecorder::State::Recording)
        return juce::String::fromUTF8 ("Para la grabación antes de cargar un audio");

    // Lo que no sirve se rechaza antes de tocar nada: lo que hay sigue como estaba.
    if (const auto error = bs::AudioFileLoader::check (file, region); error.isNotEmpty())
        return error;

    const bs::AudioFileLoader::Context context { lastBpm.load(), getSampleRate(), lastNumerator.load(), lastDenominator.load() };
    int jobId;
    {
        const juce::ScopedLock lock (analysisLock);
        jobId = ++analysisJobId;        // un analisis en marcha se cancela
        analysisRunning = true;
        analysisStatus = "Cargando audio";
        loadingFile = true;
    }

    analysisProgress = 0.0f;
    ++sessionVersion;

    analysisThread.addJob ([this, file, context, jobId, part = region != nullptr ? std::optional (*region) : std::nullopt]
    {
        bs::Recording recording;
        juce::String source, error;
        const std::function<bool()> cancelled = [this, jobId] { return jobId != analysisJobId; };
        try
        {
            const bs::Cancellation cancellation (&cancelled);
            error = bs::AudioFileLoader::load (file, context, recording, source, part ? &*part : nullptr);
        }
        catch (const bs::Cancelled&)
        {
            return;
        }

        const juce::ScopedLock lock (analysisLock);

        if (jobId == analysisJobId)     // si no, otro archivo ha llegado detras
        {
            loadedRecording = std::move (recording);
            loadedSource = source;
            loadFailure = error;
            finishedLoadId = jobId;
        }
    });

    return {};
}

juce::String BeatShufflerProcessor::takeLoadError()
{
    return std::exchange (pendingLoadError, {});
}

void BeatShufflerProcessor::finishFileLoad()
{
    bs::Recording recording;
    juce::String source, error;
    {
        const juce::ScopedLock lock (analysisLock);

        if (! loadingFile || finishedLoadId != analysisJobId)
            return;

        recording = std::move (loadedRecording);
        loadedRecording = {};
        source = loadedSource;
        error = loadFailure;
        loadingFile = false;
    }

    if (error.isEmpty())
    {
        installRecording (std::move (recording));
        tempoSource = source;
        return;
    }

    // El analisis que se cancelo al soltar el archivo vuelve a empezar: lo que habia sigue ahi.
    pendingLoadError = error;

    if (session.recording.isValid())
    {
        startAnalysis();
    }
    else
    {
        const juce::ScopedLock lock (analysisLock);
        analysisRunning = false;
        ++sessionVersion;
    }
}

void BeatShufflerProcessor::cancelRecording()
{
    recorder.cancel();
    ++sessionVersion;
}

void BeatShufflerProcessor::setBars (int newBars)
{
    bars = juce::jlimit (1, 64, newBars);
}

void BeatShufflerProcessor::setSensitivity (float newSensitivity)
{
    newSensitivity = juce::jlimit (0.0f, 1.0f, newSensitivity);

    if (std::abs (newSensitivity - sensitivity) < 1.0e-4f)
        return;

    sensitivity = newSensitivity;

    if (session.recording.isValid())
        startAnalysis();
}

bs::HitFeatures BeatShufflerProcessor::featuresOf (int sliceIndex) const
{
    const auto& rec = session.recording;
    const auto& s = session.slices[(size_t) sliceIndex];
    const auto* src = rec.audioFor (s);
    if (src == nullptr)
        return {};

    // Mono del trozo con lo que suena antes (para restar la cola anterior como en el analisis)
    juce::int64 previous = 0;
    if (! s.isLayer())
        for (const auto& o : session.slices)
            if (! o.isLayer() && o.start < s.start)
                previous = juce::jmax (previous, o.start);

    const auto from = s.isLayer() ? s.audioStart() : previous;
    const auto to = juce::jmin ((juce::int64) src->getNumSamples(), s.audioStart() + s.length);
    std::vector<float> mono ((size_t) juce::jmax ((juce::int64) 0, to - from), 0.0f);
    for (int ch = 0; ch < src->getNumChannels(); ++ch)
        for (size_t i = 0; i < mono.size(); ++i)
            mono[i] += src->getSample (ch, (int) (from + (juce::int64) i)) / (float) src->getNumChannels();

    // Desde el mismo punto que el analisis (1 ms antes del ataque, no desde el margen).
    bs::HitClassifier classifier (rec.sampleRate);
    const auto offset = s.analysisOffset (rec.sampleRate);
    const auto start = s.audioStart() - from + offset;
    return classifier.extract (mono, start, s.length - offset, start);
}

void BeatShufflerProcessor::setSliceClass (int sliceIndex, bs::DrumClass cls)
{
    if (! juce::isPositiveAndBelow (sliceIndex, (int) session.slices.size()))
        return;

    if (! session.slices[(size_t) sliceIndex].generated)
        bs::UserLearning::getDefault().add (featuresOf (sliceIndex), cls);

    EditState after { session.slices, session.pattern };
    auto& s = after.slices[(size_t) sliceIndex];
    s.cls = cls;
    s.midiNote = bs::getInfo (cls).defaultMidiNote;
    s.userLabelled = true;
    s.confidence = 1.0f;
    performEdit (std::move (after), "Cambiar tipo");
}

int BeatShufflerProcessor::countSameSound (int sliceIndex) const
{
    if (! juce::isPositiveAndBelow (sliceIndex, (int) session.slices.size()))
        return 0;
    const int group = session.slices[(size_t) sliceIndex].group;
    if (group < 0)
        return 1;
    return (int) std::count_if (session.slices.begin(), session.slices.end(), [group] (const bs::Slice& s) { return s.group == group; });
}

void BeatShufflerProcessor::setGroupClass (int sliceIndex, bs::DrumClass cls)
{
    if (! juce::isPositiveAndBelow (sliceIndex, (int) session.slices.size()))
        return;

    const int group = session.slices[(size_t) sliceIndex].group;
    if (group < 0)
    {
        setSliceClass (sliceIndex, cls);
        return;
    }

    // Se aprende de los golpes mas fuertes del grupo (los mas limpios).
    std::vector<int> members;
    for (int i = 0; i < (int) session.slices.size(); ++i)
        if (session.slices[(size_t) i].group == group)
            members.push_back (i);
    std::sort (members.begin(), members.end(), [this] (int a, int b)
               { return session.slices[(size_t) a].velocity > session.slices[(size_t) b].velocity; });
    for (size_t k = 0; k < members.size() && k < 3; ++k)
        bs::UserLearning::getDefault().add (featuresOf (members[k]), cls);

    EditState after { session.slices, session.pattern };
    for (int i : members)
    {
        auto& s = after.slices[(size_t) i];
        s.cls = cls;
        s.midiNote = bs::getInfo (cls).defaultMidiNote;
        s.userLabelled = true;
        s.confidence = 1.0f;
    }
    performEdit (std::move (after), "Cambiar tipo (iguales)");
}

void BeatShufflerProcessor::setSeparation (bs::SeparationMode m)
{
    if (m == separation)
        return;

    rememberCurrentMode();
    separation = m;

    if (session.recording.isValid() && ! restoreMode (m))
        startAnalysis();
}

void BeatShufflerProcessor::setTomSource (bs::TomSource s)
{
    if (s == tomSource)
        return;

    tomSource = s;

    if (session.recording.isValid() && ! session.slices.empty())
    {
        bs::AddedKit::attach (session, tomSource, percSource);
        ++sessionVersion;
        rebuildPlayback();
    }
}

void BeatShufflerProcessor::setPercSource (bs::PercSource s)
{
    if (s == percSource)
        return;

    percSource = s;
    genSettings.addedPercussion = s != bs::PercSource::Off;

    if (session.recording.isValid() && ! session.slices.empty())
    {
        bs::AddedKit::attach (session, tomSource, percSource);

        // Apagada: lo que ya tocaba deja de sonar
        if (s == bs::PercSource::Off)
        {
            const auto silence = [this] (bs::Pattern& p)
            {
                p.hits.erase (std::remove_if (p.hits.begin(), p.hits.end(), [this] (const bs::PatternHit& h)
                              {
                                  const auto& slice = session.slices[(size_t) h.sliceIndex];
                                  return slice.generated && slice.cls != bs::DrumClass::Tom;
                              }),
                              p.hits.end());
            };
            silence (session.pattern);
            scenes.forEachPattern (silence);
        }
        ++sessionVersion;
        rebuildPlayback();
    }
}

void BeatShufflerProcessor::rememberCurrentMode()
{
    {
        const juce::ScopedLock lock (analysisLock);

        // Mientras se analiza, lo que hay en la sesion no es de este modo ni de esta sensibilidad.
        if (analysisRunning)
            return;
    }

    if (session.slices.empty())
        return;

    ModeResult result;
    result.sensitivity = sensitivity;
    result.slices = session.slices;
    result.layers = session.recording.layers;
    result.scenes = allScenes();
    result.note = analysisNote;
    result.separatedHits = separatedHits;
    result.falseHitsRemoved = falseHitsRemoved;
    result.toms = tomSource;
    result.perc = percSource;

    // Las capas son varias copias de la grabacion: con audios muy largos no se guarda todo.
    constexpr juce::int64 budget = 1024LL * 1024 * 1024;
    const auto bytes = [] (const ModeResult& r)
    {
        return r.layers != nullptr ? (juce::int64) r.layers->getNumChannels() * r.layers->getNumSamples() * (juce::int64) sizeof (float) : 0;
    };

    modeResults.erase (separation);
    juce::int64 total = bytes (result);

    for (const auto& kept : modeResults)
        total += bytes (kept.second);

    if (total > budget)
        modeResults.clear();

    if (bytes (result) <= budget)
        modeResults[separation] = std::move (result);
}

bool BeatShufflerProcessor::restoreMode (bs::SeparationMode m)
{
    const auto found = modeResults.find (m);

    if (found == modeResults.end() || std::abs (found->second.sensitivity - sensitivity) >= 1.0e-4f)
        return false;

    {
        const juce::ScopedLock lock (analysisLock);

        // Un archivo que esta llegando sustituira a esta grabacion
        if (loadingFile)
            return false;

        ++analysisJobId;                // lo que se estuviera generando ya no hace falta
        analysisRunning = false;
    }

    const auto& result = found->second;
    evolving = false;
    genSettings.evolve = false;
    candidates.clear();
    activeCandidate = -1;
    recentRolls.clear();
    session.slices = result.slices;
    session.recording.layers = result.layers;
    auto restored = result.scenes;
    restored.adoptScenes (scenes);
    scenes = std::move (restored);
    session.pattern = scenes.get (activeScene);
    if (result.toms != tomSource || result.perc != percSource)
        bs::AddedKit::attach (session, tomSource, percSource);
    analysisNote = result.note;
    separatedHits = result.separatedHits;
    falseHitsRemoved = result.falseHitsRemoved;
    undoManager.clearUndoHistory();
    ++sessionVersion;
    rebuildPlayback();
    return true;
}

juce::String BeatShufflerProcessor::getAnalysisStatus() const
{
    const juce::ScopedLock lock (analysisLock);
    return analysisStatus;
}

bs::MixState BeatShufflerProcessor::getExportMix() const
{
    auto exported = mix;
    exported.outputGain = gainOf (outputLevel->get());
    return exported;
}

int BeatShufflerProcessor::getLearnedCount() const
{
    return bs::UserLearning::getDefault().size();
}

void BeatShufflerProcessor::forgetLearning()
{
    bs::UserLearning::getDefault().clear();
}

void BeatShufflerProcessor::applyPatternEdit (const bs::Pattern& newPattern, const juce::String& actionName)
{
    performEdit ({ session.slices, newPattern, activeScene }, actionName);
}

void BeatShufflerProcessor::resetToOriginal()
{
    if (session.recording.isValid() && ! session.slices.empty())
        performEdit ({ session.slices, bs::PatternOps::makeOriginal (session.recording, session.slices) }, "Original");
}

void BeatShufflerProcessor::undo()
{
    cancelCandidates();
    undoManager.undo();
}

void BeatShufflerProcessor::redo()
{
    cancelCandidates();
    undoManager.redo();
}

void BeatShufflerProcessor::performEdit (EditState after, const juce::String& actionName)
{
    // Editar mientras se escuchan propuestas: la que suena se da por buena.
    if (! candidates.empty())
        acceptCandidate();

    after.scene = activeScene;
    undoManager.beginNewTransaction (actionName);
    undoManager.perform (new EditAction (*this, { session.slices, session.pattern, activeScene }, std::move (after)));
}

void BeatShufflerProcessor::restoreEditState (const EditState& state)
{
    session.slices = state.slices;

    if (state.scene == activeScene)
    {
        session.pattern = state.pattern;

        // Evolucionando: los cambios del usuario pasan a ser la base de las variaciones.
        if (evolving)
            evolveBase = state.pattern;
    }
    else
    {
        // Deshacer algo de otra escena: cambia alli, y aqui solo si esta escena usa el comun
        const auto* active = scenes.find (activeScene);
        const bool shared = state.scene == 0 && ! evolving && active != nullptr && ! active->own && bs::ScenePatterns::same (session.pattern, scenes.common);
        scenes.store (state.scene, state.pattern);
        if (shared)
            session.pattern = state.pattern;
        else
            sceneNotice = state.scene == 0 ? juce::String::fromUTF8 ("las que no tienen patrón propio") : scenes.find (state.scene) != nullptr ? scenes.find (state.scene)->scene.label() : juce::String();
    }

    ++sessionVersion;
    rebuildPlayback();
}

//==============================================================================
void BeatShufflerProcessor::setGeneratorSettings (const bs::GeneratorSettings& s)
{
    const bool wasEvolving = genSettings.evolve;
    genSettings = s;
    genSettings.intensity = juce::jlimit (0.0f, 1.0f, genSettings.intensity);
    ++sessionVersion;

    if (genSettings.evolve && ! wasEvolving)
        startEvolving();
    else if (! genSettings.evolve && wasEvolving)
        stopEvolving();
    else if (evolving)
        queueNextEvolution();   // nuevos ajustes: la siguiente variacion ya los usa

    fillsStale = true;
}

void BeatShufflerProcessor::toggleLock (bs::DrumClass c)
{
    auto s = genSettings;
    s.lockedClasses ^= 1u << (int) c;
    setGeneratorSettings (s);
}

bs::Pattern BeatShufflerProcessor::generate (const bs::Pattern& base, juce::uint32 seed, const std::vector<bs::Pattern>& avoid)
{
    // Sin repetirse: ni lo que sonaba ni las ultimas tiradas (ver generateDistinct).
    auto avoidAll = recentRolls;
    avoidAll.insert (avoidAll.end(), avoid.begin(), avoid.end());
    auto result = bs::PatternGenerator::generateDistinct (session, base, genSettings, session.selectionStart, session.selectionEnd,
                                                          seed, avoidAll);
    recentRolls.push_back (result);
    if (recentRolls.size() > 6)
        recentRolls.erase (recentRolls.begin());
    return result;
}

void BeatShufflerProcessor::rollDice()
{
    if (! session.recording.isValid() || session.slices.empty())
        return;

    if (! candidates.empty())
        cancelCandidates();

    performEdit ({ session.slices, generate (session.pattern, (juce::uint32) seedSource.nextInt()) },
                 "Dado: " + bs::getModeName (genSettings.mode));
}

void BeatShufflerProcessor::makeCandidates (int count)
{
    if (! session.recording.isValid() || session.slices.empty())
        return;

    if (! candidates.empty())
        cancelCandidates();

    candidateBase = session.pattern;

    // Cada propuesta evita tambien las anteriores: A, B, C y D suenan distintas.
    for (int i = 0; i < count; ++i)
        candidates.push_back (generate (candidateBase, (juce::uint32) seedSource.nextInt(), candidates));

    auditionCandidate (0);
}

void BeatShufflerProcessor::auditionCandidate (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) candidates.size()))
        return;

    activeCandidate = index;
    session.pattern = candidates[(size_t) index];
    ++sessionVersion;
    rebuildPlayback();
}

void BeatShufflerProcessor::acceptCandidate()
{
    if (candidates.empty())
        return;

    auto chosen = session.pattern;
    session.pattern = candidateBase;
    candidates.clear();
    activeCandidate = -1;

    performEdit ({ session.slices, chosen }, "Dado: propuesta");
}

void BeatShufflerProcessor::cancelCandidates()
{
    if (candidates.empty())
        return;

    session.pattern = candidateBase;
    candidates.clear();
    activeCandidate = -1;
    ++sessionVersion;
    rebuildPlayback();
}

//==============================================================================
// Evolucionar: cada N compases suena una variacion nueva de evolveBase. Se
// prepara con antelacion y el reproductor la cambia justo al empezar el compas.

void BeatShufflerProcessor::startEvolving()
{
    if (! candidates.empty())
        acceptCandidate();

    evolving = true;
    evolveBase = session.pattern;
    evolveStart = session.pattern;
    evolveHasQueued = false;
    evolveGeneration = 0;
    lastQueuedSwitches = player.getQueuedSwitchCount();
    queueNextEvolution();
}

void BeatShufflerProcessor::stopEvolving()
{
    if (! evolving)
        return;

    evolving = false;
    evolveHasQueued = false;
    player.queueSnapshot (nullptr, 0.0);
    genSettings.evolve = false;

    // Te quedas con lo que suena, y se puede deshacer hasta antes de empezar.
    auto current = session.pattern;
    session.pattern = evolveStart;
    performEdit ({ session.slices, current }, "Evolucionar");
}

void BeatShufflerProcessor::queueNextEvolution()
{
    evolveHasQueued = false;
    if (sceneQueued)
        return;     // el sitio de espera es para la escena; al entrar se sigue desde ella

    const double host = player.getHostPpq();
    const auto& rec = session.recording;

    if (! evolving || host < 0.0 || ! rec.isValid() || session.slices.empty())
        return;   // se reintenta desde el temporizador cuando el DAW este sonando

    // Siguiente multiplo de N compases contado desde donde empezo la grabacion,
    // con un poco de margen para que el audio lo reciba a tiempo.
    const double period = juce::jmax (1, genSettings.evolveBars) * rec.quartersPerBar();
    const double margin = 0.25;
    const double k = std::ceil ((host + margin - rec.startPpq) / period);
    evolveQueuedAt = rec.startPpq + k * period;

    evolveQueued = generate (evolveBase, (juce::uint32) seedSource.nextInt());
    player.queueSnapshot (bs::PatternOps::buildSnapshot (rec, session.slices, evolveQueued, groove, mix), evolveQueuedAt);
    evolveHasQueued = true;
}

void BeatShufflerProcessor::updateEvolution()
{
    if (! evolving || sceneQueued)
        return;

    const int switches = player.getQueuedSwitchCount();

    if (switches != lastQueuedSwitches)
    {
        // El reproductor ya ha cambiado: la interfaz muestra lo que suena.
        lastQueuedSwitches = switches;

        if (evolveHasQueued)
        {
            session.pattern = evolveQueued;
            ++evolveGeneration;
            fillsStale = true;
            ++sessionVersion;
        }

        queueNextEvolution();
        return;
    }

    const double host = player.getHostPpq();

    if (host < 0.0)
        return;

    // Sin nada en cola (estaba parado) o el DAW salto lejos del cambio previsto.
    const double period = juce::jmax (1, genSettings.evolveBars) * session.recording.quartersPerBar();

    if (! evolveHasQueued || host < evolveQueuedAt - period - 0.5 || host > evolveQueuedAt + 0.5)
        queueNextEvolution();
}

//==============================================================================
// Fill antes de cada seccion: los localizadores de Live se saben de antemano, asi que los fills se preparan todos
// (unos pocos en cada vuelta del temporizador, empezando por el que viene) y el reproductor los cambia solo. Asi
// llegan a tiempo tambien al exportar la cancion, que va mas deprisa que el temporizador.

void BeatShufflerProcessor::setSectionFills (bool shouldFill)
{
    if (shouldFill == sectionFills)
        return;

    sectionFills = shouldFill;
    fillSeed = (juce::uint32) seedSource.nextInt();
    fillPlan.clear();
    fillsToMake.clear();
    fillsStale = true;
    sectionTicks = emptyReads = 0;
    ++sessionVersion;
    updateSectionFills();
}

void BeatShufflerProcessor::readSections()
{
    auto& live = link();
    if (! live.alive())
        return;     // Live calla mientras exporta: valen los ultimos

    const auto info = live.info();
    if (sessionPlaying != (info.scene >= 0))
    {
        sessionPlaying = ! sessionPlaying;
        publishFills();
    }

    std::vector<SectionMark> now;
    for (const auto& l : info.locators)
        if (l.beat > 0.01)
            now.push_back ({ l.beat, juce::String::fromUTF8 (l.name.c_str()).trim() });
    std::stable_sort (now.begin(), now.end(), [] (const auto& a, const auto& b) { return a.beat < b.beat; });
    now.erase (std::unique (now.begin(), now.end(), [] (const auto& a, const auto& b) { return b.beat - a.beat < 0.01; }), now.end());

    // Al conectar, la lista tarda un momento: no se dan por borrados hasta pasados 2 segundos
    emptyReads = info.locators.empty() ? emptyReads + 1 : 0;
    if (info.locators.empty() && emptyReads < 10)
        return;

    const bool moved = now.size() != sections.size()
                    || ! std::equal (now.begin(), now.end(), sections.begin(), [] (const auto& a, const auto& b) { return std::abs (a.beat - b.beat) < 1.0e-6; });
    sections = std::move (now);
    fillsStale = fillsStale || moved;
}

void BeatShufflerProcessor::updateSectionFills()
{
    if (! sectionFills)
    {
        if (fillsPublished)
            publishFills();
        return;
    }

    if (sectionTicks++ % 6 == 0)        // 5 veces por segundo
        readSections();

    const auto& rec = session.recording;
    if (! rec.isValid() || session.slices.empty())
    {
        fillPlan.clear();
        fillsToMake.clear();
        fillsStale = true;
        if (fillsPublished)
            publishFills();
        return;
    }

    bool changed = false;
    if (fillsStale)
    {
        // Mientras se hacen los nuevos siguen valiendo los anteriores
        fillsStale = false;
        changed = true;

        // Un localizador puesto a ojo cae en el tiempo mas cercano: un fill que acaba entre dos tiempos suena a error
        const double beat = 4.0 / juce::jmax (1, rec.denominator);
        std::vector<double> targets;
        for (const auto& s : sections)
        {
            const double at = rec.startPpq + std::round ((s.beat - rec.startPpq) / beat) * beat;
            if (at > 1.0e-6 && (targets.empty() || at > targets.back() + 1.0e-6))
                targets.push_back (at);
        }

        fillPlan.erase (std::remove_if (fillPlan.begin(), fillPlan.end(), [&] (const SectionFill& f)
        {
            return f.snapshot->audio != rec.audio || f.snapshot->layers != rec.layers
                || std::none_of (targets.begin(), targets.end(), [&] (double at) { return std::abs (at - f.at) < 1.0e-6; });
        }), fillPlan.end());

        // Primero el que viene; los que ya han pasado, los ultimos
        fillsToMake = std::move (targets);
        const auto next = std::partition_point (fillsToMake.begin(), fillsToMake.end(), [host = player.getHostPpq()] (double at) { return at <= host; });
        std::rotate (fillsToMake.begin(), next, fillsToMake.end());
        std::reverse (fillsToMake.begin(), fillsToMake.end());
    }

    auto settings = genSettings;
    settings.mode = bs::GenMode::Fill;
    const double length = rec.lengthInQuarters();
    const auto started = juce::Time::getMillisecondCounterHiRes();

    while (! fillsToMake.empty() && juce::Time::getMillisecondCounterHiRes() - started < 6.0)
    {
        const double at = fillsToMake.back();
        fillsToMake.pop_back();
        changed = true;

        // El trozo del loop que suena justo antes del localizador
        double end = std::fmod (at - rec.startPpq, length);
        if (end < 0.0)
            end += length;
        if (end < 1.0e-6)
            end = length;

        fillPlan.erase (std::remove_if (fillPlan.begin(), fillPlan.end(), [at] (const auto& f) { return std::abs (f.at - at) < 1.0e-6; }), fillPlan.end());

        const auto zone = bs::PatternGenerator::getTargetZone (session, settings, juce::jmax (0.0, end - rec.quartersPerBar()), end);
        if (zone.getLength() < 0.25)
            continue;       // un localizador pegado al principio del loop: no cabe

        const auto seed = fillSeed ^ ((juce::uint32) std::llround (at * 960.0) * 2654435761u);
        const auto pattern = bs::PatternGenerator::generate (session, session.pattern, settings, zone.getStart(), zone.getEnd(), seed);
        SectionFill fill { at, zone.getLength(), bs::PatternOps::buildSnapshot (rec, session.slices, pattern, groove, mix) };
        fillPlan.insert (std::upper_bound (fillPlan.begin(), fillPlan.end(), at, [] (double v, const auto& f) { return v < f.at; }), std::move (fill));
    }

    if (changed)
        publishFills();
}

void BeatShufflerProcessor::publishFills()
{
    if (! sectionFills || sessionPlaying || fillPlan.empty())
    {
        if (fillsPublished)
            player.setFills (nullptr);
        fillsPublished = false;
        return;
    }

    // Fuera de su zona un fill es igual que el patron. Entra un pelo antes, para que un golpe tocado con adelanto no
    // suene dos veces, y sale tras el primer golpe de la seccion, que puede llevar el crash.
    constexpr double early = 0.06, late = 0.1;
    auto plan = std::make_shared<bs::FillPlan>();
    double previousAt = -1.0e9;
    for (const auto& f : fillPlan)
    {
        const double from = juce::jmax (f.at - f.length, previousAt) - early;
        if (! plan->fills.empty())
            plan->fills.back().to = juce::jmin (plan->fills.back().to, from);
        plan->fills.push_back ({ f.snapshot, from, f.at + late });
        previousAt = f.at;
    }
    player.setFills (std::move (plan));
    fillsPublished = true;
}

//==============================================================================
// Un patron por escena. MASTER LINK avisa cuando una escena esta lanzada y espera su turno: su patron se deja en cola y
// entra en su compas. Si no da tiempo (o se lanza con Live parado) se cambia en cuanto Live dice que suena.

bs::ScenePatterns BeatShufflerProcessor::allScenes() const
{
    auto all = scenes;
    all.store (activeScene, ! candidates.empty() ? candidateBase : evolving ? evolveBase : session.pattern);
    return all;
}

juce::String BeatShufflerProcessor::getSongName()
{
    auto& live = link();
    return live.alive() ? juce::String::fromUTF8 (live.info().songName.c_str()).trim() : juce::String();
}

juce::String BeatShufflerProcessor::getSongSection()
{
    auto& live = link();
    if (! live.alive())
        return {};
    if (scenePatterns && getSceneName().isNotEmpty())
        return getSceneName();

    const auto info = live.info();
    if (info.scene >= 0)
        return juce::String::fromUTF8 (info.sceneName.c_str()).trim();

    const masterlink::Section* section = nullptr;
    for (const auto& l : info.locators)
        if (l.beat <= songPpq + 1.0e-3 && (section == nullptr || l.beat >= section->beat))
            section = &l;
    return section != nullptr ? juce::String::fromUTF8 (section->name.c_str()).trim() : juce::String();
}

juce::String BeatShufflerProcessor::getSceneName() const
{
    const auto* e = scenes.find (activeScene);
    return e != nullptr ? e->scene.label() : juce::String();
}

juce::String BeatShufflerProcessor::getNextSceneName() const
{
    const auto* e = sceneQueued ? scenes.find (queuedScene) : nullptr;
    return e != nullptr ? e->scene.label() : juce::String();
}

void BeatShufflerProcessor::setScenePatterns (bool shouldFollow)
{
    if (shouldFollow == scenePatterns)
        return;

    scenePatterns = shouldFollow;
    heardScene = 0;
    ++sessionVersion;

    if (scenePatterns)
        updateScenes();
    else
        cancelQueuedScene();
}

void BeatShufflerProcessor::enterScene (int key, bool alreadyPlaying)
{
    // Escuchando propuestas: la que suena se da por buena, como al editar
    if (! candidates.empty())
    {
        const juce::ScopedValueSetter<bool> hold (holdPlayback, true);
        acceptCandidate();
    }

    scenes.store (activeScene, evolving ? evolveBase : session.pattern);
    activeScene = key;
    sceneSince = juce::Time::getMillisecondCounter();
    session.pattern = scenes.get (key);
    ++sessionVersion;
    fillsStale = true;

    // Sin cortar lo que suena: un golpe del patron nuevo no empieza por la mitad
    if (! alreadyPlaying)
    {
        sceneQueued = false;
        player.setSnapshot (bs::PatternOps::buildSnapshot (session.recording, session.slices, session.pattern, groove, mix), false);
    }

    if (evolving)
    {
        evolveBase = evolveStart = session.pattern;
        lastQueuedSwitches = player.getQueuedSwitchCount();
        queueNextEvolution();
    }
}

void BeatShufflerProcessor::queueScene (int key, double beat)
{
    evolveHasQueued = false;
    lastQueuedSwitches = player.getQueuedSwitchCount();
    sceneQueued = true;
    queuedScene = key;
    queuedSceneBeat = beat;
    player.queueSnapshot (bs::PatternOps::buildSnapshot (session.recording, session.slices, scenes.get (key), groove, mix), beat);
}

void BeatShufflerProcessor::cancelQueuedScene()
{
    if (! sceneQueued)
        return;

    sceneQueued = false;
    player.queueSnapshot (nullptr, 0.0);
    if (evolving)
        queueNextEvolution();
}

void BeatShufflerProcessor::updateScenes()
{
    if (! scenePatterns)
        return;

    // La que estaba en cola ya ha entrado: la ventana pasa a ella
    if (sceneQueued && player.getQueuedSwitchCount() != lastQueuedSwitches)
    {
        lastQueuedSwitches = player.getQueuedSwitchCount();
        if (const double host = player.getHostPpq(); host < 0.0 || host > queuedSceneBeat - 0.5)
        {
            sceneQueued = false;
            enterScene (queuedScene, true);
        }
    }

    auto& live = link();
    if (! live.alive() || ! session.recording.isValid() || session.slices.empty())
    {
        cancelQueuedScene();
        return;
    }

    const auto info = live.info();
    const auto textOf = [] (const std::string& s) { return juce::String::fromUTF8 (s.c_str()).trim(); };

    // Los nombres de la lista tardan hasta 10 segundos; el de la que suena llega al momento
    juce::StringArray names;
    for (const auto& s : info.scenes)
        names.add (textOf (s.name));
    if (juce::isPositiveAndBelow (info.scene, names.size()))
        names.set (info.scene, textOf (info.sceneName));
    if (! names.isEmpty() && names != sceneNames)
    {
        scenes.store (activeScene, evolving ? evolveBase : candidates.empty() ? session.pattern : candidateBase);
        scenes.follow (sceneNames, names);
        sceneNames = names;
        ++sessionVersion;
    }

    // La que esta lanzada y espera
    const double host = player.getHostPpq();
    const int next = info.nextScene >= 0 && host >= 0.0 ? scenes.keyOf ({ textOf (info.nextSceneName), info.nextScene }) : 0;

    // Live la da por lanzada unos milisegundos antes de que el audio llegue al compas: a punto de entrar, se la deja entrar
    const bool entering = sceneQueued && host > queuedSceneBeat - 0.5 && host < queuedSceneBeat;

    if (info.scene >= 0)
    {
        const int playing = scenes.keyOf ({ textOf (info.sceneName), info.scene });
        const bool isNew = playing != heardScene;
        heardScene = playing;

        // Al entrar la que estaba en cola, Live aun dice la anterior un momento. Si pasado un segundo no la confirma, manda Live
        if (playing != activeScene && ! (entering && playing == queuedScene) && (next == 0 || next != activeScene) && (isNew || juce::Time::getMillisecondCounter() - sceneSince > 1000))
            enterScene (playing, false);
    }
    else
        heardScene = 0;     // nada en Session: se queda la ultima, para seguir editandola

    if (next == 0 || next == activeScene)
    {
        if (! entering)
            cancelQueuedScene();
    }
    else if (! sceneQueued || queuedScene != next || std::abs (queuedSceneBeat - info.nextSceneBeat) > 1.0e-3)
        queueScene (next, info.nextSceneBeat);
}

void BeatShufflerProcessor::setGroove (const bs::Groove& g)
{
    groove = g;
    groove.swing = juce::jlimit (0.0f, 1.0f, groove.swing);
    ++sessionVersion;
    rebuildPlayback();
}

void BeatShufflerProcessor::toggleMute (bs::DrumClass c)
{
    mix.muted ^= 1u << (int) c;
    ++sessionVersion;
    rebuildPlayback();
}

void BeatShufflerProcessor::toggleSolo (bs::DrumClass c, bool additive)
{
    mix.clickSolo (c, additive);
    ++sessionVersion;
    rebuildPlayback();
}

void BeatShufflerProcessor::setSelection (double start, double end)
{
    const double length = session.recording.isValid() ? session.recording.lengthInQuarters() : 0.0;
    session.selectionStart = juce::jlimit (0.0, length, juce::jmin (start, end));
    session.selectionEnd   = juce::jlimit (0.0, length, juce::jmax (start, end));
    ++sessionVersion;
}

void BeatShufflerProcessor::auditionSlice (int sliceIndex)
{
    if (juce::isPositiveAndBelow (sliceIndex, (int) session.slices.size()))
    {
        const auto& s = session.slices[(size_t) sliceIndex];
        player.audition (s.audioStart(), s.length, s.isLayer() ? 1 : 0);
    }
}

//==============================================================================
void BeatShufflerProcessor::timerCallback()
{
    // Grabacion terminada: pasa a la sesion y se analiza.
    if (recorder.getState() == bs::SyncRecorder::State::Finished)
    {
        bs::Recording rec;

        if (recorder.takeResult (rec))
            installRecording (std::move (rec));
    }

    finishFileLoad();

    // Analisis terminado.
    {
        const juce::ScopedLock lock (analysisLock);

        if (analysisRunning && finishedJobId == analysisJobId)
        {
            // Un analisis nuevo cambia los recortes: el patron vuelve al original.
            evolving = false;
            genSettings.evolve = false;
            candidates.clear();
            activeCandidate = -1;
            recentRolls.clear();
            session.slices = std::move (analysisResult.slices);
            session.recording.layers = analysisResult.layers;
            session.pattern = bs::PatternOps::makeOriginal (session.recording, session.slices);
            scenes.reset (session.pattern);
            bs::AddedKit::attach (session, tomSource, percSource);
            analysisNote = analysisResult.note;
            separatedHits = analysisResult.separatedHits;
            falseHitsRemoved = analysisResult.falseHitsRemoved;
            analysisResult = {};
            analysisRunning = false;
            undoManager.clearUndoHistory();
            ++sessionVersion;
            rebuildPlayback();
        }
    }

    updateEvolution();
    updateScenes();
    updateSectionFills();
    player.collectGarbage();
}

/** Sin DAW, el tempo es el de lo que se carga: asi suena como era. Luego se cambia en la barra. */
void BeatShufflerProcessor::followRecordingTempo()
{
    if (auto* own = getStandaloneTransport(); own != nullptr && session.recording.bpm > 0.0)
        own->setBpm (session.recording.bpm);
}

void BeatShufflerProcessor::installRecording (bs::Recording&& recording)
{
    evolving = false;
    genSettings.evolve = false;
    candidates.clear();
    activeCandidate = -1;
    session.recording = std::move (recording);
    session.slices.clear();
    session.pattern = {};
    scenes.reset ({});
    followRecordingTempo();
    session.selectionStart = session.selectionEnd = 0.0;
    modeResults.clear();
    resetNetworkStems();
    tempoSource.clear();
    undoManager.clearUndoHistory();
    ++sessionVersion;
    rebuildPlayback();
    startAnalysis();
}

void BeatShufflerProcessor::resetNetworkStems()
{
    const juce::ScopedLock lock (analysisLock);
    networkStems = {};
    stemsOwner = session.recording.audio;
}

void BeatShufflerProcessor::startAnalysis()
{
    int jobId;
    bs::StemSeparator::Stems knownStems;
    {
        const juce::ScopedLock lock (analysisLock);

        // El archivo que se esta cargando se analizara con los ajustes de ahora.
        if (loadingFile)
            return;

        jobId = ++analysisJobId;
        analysisRunning = true;

        if (stemsOwner == session.recording.audio)
            knownStems = networkStems;
    }

    ++sessionVersion;

    analysisProgress = 0.0f;

    // Un analisis anterior que siga en marcha (p. ej. separando en HQ) se cancela.
    analysisThread.addJob ([this, rec = session.recording, sens = sensitivity, sep = separation, jobId, knownStems]
    {
        bs::AnalysisOptions options;
        options.sensitivity = sens;
        options.separation = sep;
        options.learning = &bs::UserLearning::getDefault();
        options.knownStems = knownStems;
        options.cancelled = [this, jobId] { return jobId != analysisJobId; };
        options.progress = [this, jobId] (float p, const juce::String& what)
        {
            const juce::ScopedLock lock (analysisLock);
            if (jobId != analysisJobId)
                return false;
            analysisProgress = p;
            analysisStatus = what;
            return true;
        };

        auto result = bs::DrumAnalyzer::analyze (rec, options);

        const juce::ScopedLock lock (analysisLock);

        // Sirven aunque este analisis ya no haga falta, mientras la grabacion sea la misma. Con audios
        // muy largos ocupan demasiado: como mucho 1 GB.
        if (result.stems[0] != nullptr && rec.audio == stemsOwner)
        {
            juce::int64 bytes = 0;
            for (const auto& stem : result.stems)
                if (stem != nullptr)
                    bytes += (juce::int64) stem->getNumChannels() * stem->getNumSamples() * (juce::int64) sizeof (float);

            if (bytes <= 1024LL * 1024 * 1024)
                networkStems = result.stems;
        }

        if (jobId == analysisJobId && ! result.cancelled)   // descarta resultados de analisis viejos
        {
            analysisResult = std::move (result);
            finishedJobId = jobId;
        }
    });
}

void BeatShufflerProcessor::rebuildPlayback()
{
    fillsStale = true;
    if (holdPlayback)
        return;

    sceneQueued = false;    // un cambio inmediato anula lo que estaba en cola; updateScenes la vuelve a poner
    player.setSnapshot (bs::PatternOps::buildSnapshot (session.recording, session.slices, session.pattern, groove, mix));

    // Un cambio inmediato anula el que estaba en cola: preparar el siguiente.
    if (evolving)
        queueNextEvolution();
}

//==============================================================================
void BeatShufflerProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::ValueTree tree (stateId);
    tree.setProperty (barsId, bars, nullptr)
        .setProperty (sensitivityId, sensitivity, nullptr)
        .setProperty (listenId, (int) listenMode.load(), nullptr)
        .setProperty (gridId, (int) groove.grid, nullptr)
        .setProperty (swingId, groove.swing, nullptr)
        .setProperty (viewId, (int) viewMode, nullptr)
        .setProperty (styleKeyId, juce::String (bs::getStyle (genSettings.style).key), nullptr)
        .setProperty (modeId, (int) genSettings.mode, nullptr)
        .setProperty (intensityId, genSettings.intensity, nullptr)
        .setProperty (fillLengthId, (int) genSettings.fillLength, nullptr)
        .setProperty (evolveBarsId, genSettings.evolveBars, nullptr)
        .setProperty (lockedId, (int) genSettings.lockedClasses, nullptr)
        .setProperty (mutedId, (int) mix.muted, nullptr)
        .setProperty (soloId, (int) mix.solo, nullptr)
        .setProperty (separationId, (int) separation, nullptr)
        .setProperty (tomSourceId, (int) tomSource, nullptr)
        .setProperty (percSourceId, (int) percSource, nullptr)
        .setProperty (outputId, outputLevel->get(), nullptr)
        .setProperty (tourId, tourShown, nullptr)
        .setProperty (sectionFillsId, sectionFills, nullptr)
        .setProperty (scenePatternsId, scenePatterns, nullptr)
        .setProperty (fillSeedId, (int) fillSeed, nullptr);

    // Los localizadores tambien: el proyecto suena igual aunque MASTER LINK no este
    if (sectionFills)
    {
        juce::ValueTree marks (sectionsId);
        for (const auto& s : sections)
        {
            juce::ValueTree mark (sectionId);
            mark.setProperty (beatId, s.beat, nullptr).setProperty (nameId, s.name, nullptr);
            marks.appendChild (mark, nullptr);
        }
        tree.appendChild (marks, nullptr);
    }

    if (const auto all = allScenes(); activeScene != 0 && session.recording.isValid())
    {
        juce::ValueTree saved (scenesId);
        saved.appendChild (bs::SessionIO::toValueTree (all.common), nullptr);
        for (const auto& e : all.entries)
        {
            if (! e.own && e.key != activeScene)
                continue;
            juce::ValueTree scene (sceneId);
            scene.setProperty (nameId, e.scene.name, nullptr).setProperty (indexId, e.scene.index, nullptr).setProperty (activeId, e.key == activeScene, nullptr);
            if (e.own)
                scene.appendChild (bs::SessionIO::toValueTree (e.pattern), nullptr);
            saved.appendChild (scene, nullptr);
        }
        tree.appendChild (saved, nullptr);
    }

    tree.appendChild (bs::SessionIO::toValueTree (session), nullptr);

    juce::MemoryOutputStream stream (destData, false);
    tree.writeToStream (stream);
}

void BeatShufflerProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const auto tree = juce::ValueTree::readFromData (data, (size_t) sizeInBytes);

    if (! tree.hasType (stateId))
        return;

    bars = juce::jlimit (1, 64, (int) tree.getProperty (barsId, 4));
    sensitivity = juce::jlimit (0.0f, 1.0f, (float) tree.getProperty (sensitivityId, 0.5f));
    listenMode = (ListenMode) juce::jlimit (0, 1, (int) tree.getProperty (listenId, 0));
    groove.grid = (bs::GridDivision) juce::jlimit (0, (int) bs::GridDivision::Count - 1,
                                                   (int) tree.getProperty (gridId, (int) bs::GridDivision::Sixteenth));
    groove.swing = juce::jlimit (0.0f, 1.0f, (float) tree.getProperty (swingId, 0.0f));
    viewMode = (ViewMode) juce::jlimit (0, 1, (int) tree.getProperty (viewId, 0));
    tourShown = (bool) tree.getProperty (tourId, true);   // un proyecto anterior al tour no es una instancia nueva

    // Evolucionar no se reanuda solo al abrir el proyecto.
    stopEvolving();
    candidates.clear();
    activeCandidate = -1;
    // El genero se guarda por nombre; los proyectos anteriores guardaban un numero.
    genSettings.style = tree.hasProperty (styleKeyId) ? bs::findStyle (tree.getProperty (styleKeyId).toString())
                                                      : bs::styleFromLegacyIndex ((int) tree.getProperty (styleId, 0));
    genSettings.mode = (bs::GenMode) juce::jlimit (0, (int) bs::GenMode::Count - 1, (int) tree.getProperty (modeId, 0));
    genSettings.intensity = juce::jlimit (0.0f, 1.0f, (float) tree.getProperty (intensityId, 0.5f));
    genSettings.fillLength = (bs::FillLength) juce::jlimit (0, (int) bs::FillLength::Count - 1, (int) tree.getProperty (fillLengthId, 1));
    genSettings.evolveBars = juce::jlimit (1, 64, (int) tree.getProperty (evolveBarsId, 4));
    genSettings.lockedClasses = (juce::uint32) (int) tree.getProperty (lockedId, 0);
    mix.muted = (juce::uint32) (int) tree.getProperty (mutedId, 0);
    mix.solo = (juce::uint32) (int) tree.getProperty (soloId, 0);
    separation = (bs::SeparationMode) juce::jlimit (0, (int) bs::SeparationMode::Count - 1,
                                                    (int) tree.getProperty (separationId, (int) bs::SeparationMode::Fast));
    genSettings.evolve = false;
    tomSource = (bs::TomSource) juce::jlimit (0, (int) bs::TomSource::Count - 1, (int) tree.getProperty (tomSourceId, 0));
    *outputLevel = juce::jlimit (silenceDb, loudestDb, (float) tree.getProperty (outputId, 0.0f));
    percSource = (bs::PercSource) juce::jlimit (0, (int) bs::PercSource::Count - 1, (int) tree.getProperty (percSourceId, 0));
    genSettings.addedPercussion = percSource != bs::PercSource::Off;

    sectionFills = (bool) tree.getProperty (sectionFillsId, false);
    fillSeed = (juce::uint32) (int) tree.getProperty (fillSeedId, 1);
    sections.clear();
    for (const auto& mark : tree.getChildWithName (sectionsId))
        if (const double beat = mark.getProperty (beatId, 0.0); std::isfinite (beat) && beat > (sections.empty() ? 0.0 : sections.back().beat))
            sections.push_back ({ beat, mark.getProperty (nameId).toString() });
    fillPlan.clear();
    fillsToMake.clear();
    fillsStale = true;
    sessionPlaying = false;
    sectionTicks = emptyReads = 0;

    scenePatterns = (bool) tree.getProperty (scenePatternsId, false);
    scenes = {};
    activeScene = heardScene = 0;
    sceneNames.clear();
    sceneNotice.clear();
    cancelQueuedScene();

    bs::Session loaded;

    if (bs::SessionIO::fromValueTree (tree.getChildWithName ("Session"), loaded))
    {
        session = std::move (loaded);
        followRecordingTempo();
        modeResults.clear();
        resetNetworkStems();
        recentRolls.clear();

        // Proyectos guardados antes de existir el editor: patron original.
        if (session.pattern.hits.empty() && ! session.slices.empty())
            session.pattern = bs::PatternOps::makeOriginal (session.recording, session.slices);

        // El patron de la escena activa es el de la sesion
        const auto saved = tree.getChildWithName (scenesId);
        scenes.common = saved.isValid() ? bs::SessionIO::patternFrom (saved.getChildWithName ("Pattern"), session) : session.pattern;
        for (const auto& s : saved)
        {
            const bs::SceneId scene { s.getProperty (nameId).toString(), juce::jmax (0, (int) s.getProperty (indexId, 0)) };
            if (! s.hasType (sceneId))
                continue;
            const int key = scenes.keyOf (scene);
            if (const auto p = s.getChildWithName ("Pattern"); p.isValid())
                scenes.store (key, bs::SessionIO::patternFrom (p, session));
            if ((bool) s.getProperty (activeId, false))
                activeScene = key;
        }

        undoManager.clearUndoHistory();
        ++sessionVersion;
        rebuildPlayback();

        if (session.slices.empty())
            startAnalysis();
    }
}

//==============================================================================
juce::AudioProcessorEditor* BeatShufflerProcessor::createEditor()
{
    return new BeatShufflerEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new BeatShufflerProcessor();
}
