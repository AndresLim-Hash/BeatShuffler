#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include "model/SessionState.h"
#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <vector>

namespace bs
{

/** Un golpe colocado en el patron: que trozo de audio suena y cuando. */
struct PatternEvent
{
    double ppq = 0.0;           // posicion dentro del loop, en negras
    juce::int64 srcStart = 0;   // en muestras de la grabacion
    juce::int64 srcLength = 0;
    float gain = 1.0f;
    int chokeGroup = 0;         // >0: corta las colas que suenan del mismo grupo
    int tag = -1;               // tipo de sonido (para exportar stems)
    int source = 0;             // 0 = grabacion, 1 = capas separadas
    /** Fundido cruzado (muestras de origen). La entrada dura fadeIn y acaba antes del
        ataque; srcLength incluye fadeOut muestras de mas tras el final del recorte, donde
        suena la salida, y fadeOut es la entrada del recorte que le sigue en la grabacion:
        dos recortes seguidos suman exactamente el original. 0: fundidos de versiones
        anteriores (1 ms de entrada, hasta 6 ms de salida dentro del recorte). */
    int fadeIn = 0, fadeOut = 0;
    int attack = 0;             // muestras desde srcStart hasta el ataque (0 = sin dato)
};

/** Patron inmutable que comparte el hilo de mensajes con el de audio. */
struct PlaybackSnapshot
{
    std::shared_ptr<const juce::AudioBuffer<float>> audio;
    std::shared_ptr<const juce::AudioBuffer<float>> layers;   // golpes separados (puede ser nullptr)
    double sourceSampleRate = 44100.0;
    double sourceSamplesPerQuarter = 22050.0;
    double loopLengthQuarters = 16.0;
    double startPpq = 0.0;              // el loop se alinea con el inicio de la grabacion
    std::vector<PatternEvent> events;   // ordenados por ppq
};

/** Fills que suenan en un sitio fijo de la cancion en vez del patron. Ordenados y sin pisarse; from y to, en
    negras del DAW. Un fill solo entra si es de la misma grabacion que el patron que suena. */
struct FillPlan
{
    struct Fill
    {
        std::shared_ptr<const PlaybackSnapshot> snapshot;
        double from = 0.0, to = 0.0;
    };
    std::vector<Fill> fills;
};

/** Filtro para leer audio a otra frecuencia de muestreo (un proyecto abierto a otra frecuencia). Una sinc
    con ventana de Kaiser, centrada en la posicion que se lee: no retrasa el audio ni cambia su fase. */
class SincKernel
{
public:
    /** sourceSamplesPerOutputSample > 1: se baja de frecuencia y el corte baja con ella. */
    explicit SincKernel (double sourceSamplesPerOutputSample);

    float sample (const float* data, int length, double position) const noexcept;

private:
    static constexpr int phases = 512;
    int taps = 0;
    std::vector<float> table;   // phases + 1 filas de taps
};

/**
    Reproduce el patron sincronizado con la posicion del DAW. Cada golpe
    conserva su tono y su duracion; solo cambia cuando suena. Si el tempo del
    DAW cambia, los golpes siguen al tempo nuevo.

    Solo funciona en el hilo de audio (process y prepare); el patron se cambia
    con setSnapshot desde el hilo de mensajes, sin bloqueos en el audio.
*/
class PatternPlayer
{
public:
    PatternPlayer();

    // --- Hilo de mensajes ----------------------------------------------------
    /** Cambia el patron ya (y anula cualquier cambio en cola). Con cutVoices = false, si es de la misma grabacion, lo que
        esta sonando termina solo y el patron nuevo empieza por su siguiente golpe. */
    void setSnapshot (std::shared_ptr<const PlaybackSnapshot> snapshot, bool cutVoices = true);
    void clear()                                            { setSnapshot (nullptr); }

    /** Cambia el patron cuando el DAW llegue a hostPpq (inicio de un compas),
        sin cortar lo que esta sonando. nullptr anula el cambio en cola. */
    void queueSnapshot (std::shared_ptr<const PlaybackSnapshot> snapshot, double hostPpq);
    /** Fills en posiciones de la cancion (nullptr los quita). No cambia el patron ni lo que esta en cola. */
    void setFills (std::shared_ptr<const FillPlan>);
    /** Cuantos cambios en cola se han aplicado ya (para que la interfaz se entere). */
    int getQueuedSwitchCount() const noexcept               { return queuedSwitches.load(); }
    /** Ultima posicion del DAW en negras, o negativa si esta parado. */
    double getHostPpq() const noexcept                      { return hostPpq.load(); }
    /** Libera patrones antiguos que el hilo de audio ya no usa. */
    void collectGarbage();
    /** Escucha un golpe suelto aunque el DAW este parado. */
    void audition (juce::int64 srcStart, juce::int64 srcLength, int source = 0);

    bool hasPattern() const noexcept                        { return hasSnapshot.load(); }
    /** Posicion de reproduccion dentro del loop (negras), o -1 si esta parado. */
    double getLoopPosition() const noexcept                 { return loopPosition.load(); }

    /** Solo para render offline: suena solo un tipo de sonido (stems). Los demas
        siguen "sonando" en silencio para que los cortes entre ellos se respeten. */
    void setSoloTag (int tag) noexcept                      { soloTag = tag; }

    // --- Hilo de audio -------------------------------------------------------
    void prepare (double sampleRate);
    /** Suma lo que suena en el buffer. Con playPattern = false solo suenan las
        escuchas sueltas (el patron no se dispara). */
    void process (juce::AudioBuffer<float>& output,
                  const juce::Optional<juce::AudioPlayHead::PositionInfo>& position,
                  bool playPattern) noexcept;

private:
    struct Voice
    {
        bool active = false;
        const juce::AudioBuffer<float>* src = nullptr;
        double pos = 0.0;       // en muestras de la grabacion
        double end = 0.0;
        int delay = 0;          // muestras de espera dentro del bloque actual
        float gain = 1.0f;
        // Fundidos anti-clic (curva coseno). Son independientes y se multiplican,
        // asi un corte nunca produce un salto de nivel.
        double fadeLength = 1.0;   // fundido de salida al final del recorte (muestras de origen)
        int fadeIn = 0;            // muestras restantes del fundido de entrada
        int fadeInTotal = 1;
        int release = -1;          // muestras restantes de un apagado (corte por instrumento, salto)
        int releaseTotal = 1;
        int chokeGroup = 0;
        int chokeAt = -1;          // muestra del bloque actual en la que empieza a apagarse
        int tag = -1;

        void startRelease (int samples) noexcept
        {
            if (release < 0 || samples < release)
            {
                release = juce::jmax (1, samples);
                releaseTotal = release;
            }
        }
    };

    void startVoice (juce::int64 srcStart, juce::int64 srcLength, double offsetIntoSlice, int delay, float gain,
                     int chokeGroup = 0, int tag = -1, int source = 0, int fadeIn = 0, int fadeOut = 0, int attack = 0,
                     double between = 0.0) noexcept;
    /** El bloque entero, cambiando entre el patron y los fills en su muestra exacta. */
    void triggerBlock (double from, double quarters, double ppq, double hostSamplesPerQuarter) noexcept;
    void triggerRange (const PlaybackSnapshot&, double from, double to, double hostSamplesPerQuarter, double firstDelay) noexcept;
    void chase (const PlaybackSnapshot&, double loopPos, double hostSamplesPerQuarter) noexcept;
    /** El primer fill que acaba despues de ppq, o nullptr. */
    const FillPlan::Fill* nextFill (double ppq) const noexcept;
    void killAllVoices() noexcept;
    void renderVoices (juce::AudioBuffer<float>& output) noexcept;
    void renderVoice (Voice&, juce::AudioBuffer<float>& output) noexcept;
    void chooseKernel (double sourceSampleRate);

    // Compartido entre hilos
    juce::SpinLock pendingLock;
    std::shared_ptr<const PlaybackSnapshot> pending;
    bool pendingValid = false, pendingCut = false;
    std::shared_ptr<const PlaybackSnapshot> pendingQueued;
    double pendingQueuedPpq = 0.0;
    bool pendingQueuedValid = false;
    std::shared_ptr<const FillPlan> pendingFills;
    bool pendingFillsValid = false;
    std::atomic<int> queuedSwitches { 0 };
    std::atomic<double> hostPpq { -1.0 };
    std::vector<std::shared_ptr<const PlaybackSnapshot>> keepAlive;   // solo hilo de mensajes
    std::vector<std::shared_ptr<const FillPlan>> keepFills;
    std::atomic<bool> hasSnapshot { false };
    std::atomic<double> loopPosition { -1.0 };
    std::atomic<juce::int64> auditionStart { 0 }, auditionLength { 0 };
    std::atomic<int> auditionSeq { 0 }, auditionSource { 0 };
    juce::CriticalSection kernelLock;                                 // fuera del hilo de audio
    std::map<juce::int64, std::unique_ptr<SincKernel>> kernels;       // viven tanto como el reproductor
    std::atomic<const SincKernel*> kernel { nullptr };                // null: misma frecuencia
    double lastSourceRate = 0.0;

    // Solo hilo de audio
    std::shared_ptr<const PlaybackSnapshot> current;
    std::shared_ptr<const PlaybackSnapshot> previous;   // mantiene vivo el audio de voces que aun suenan
    std::shared_ptr<const PlaybackSnapshot> queued;     // espera a queuedAt para entrar
    double queuedAt = 0.0;
    std::shared_ptr<const FillPlan> fills;
    std::array<Voice, 64> voices;
    double hostSampleRate = 44100.0;
    double srcStep = 1.0;
    double expectedPpq = -1.0e9;
    double nextLoopPos = -1.0;
    bool wasPlaying = false;
    bool needsRechase = false;
    int lastAuditionSeq = 0;
    int soloTag = -1;
};

} // namespace bs
