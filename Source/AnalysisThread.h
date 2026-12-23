#pragma once

#include <juce_core/juce_core.h>
#include <deque>
#include <functional>

/**
    El hilo de fondo del plugin: hace los trabajos que se le dan, de uno en uno y en orden.

    No es un juce::ThreadPool porque al destruirse mata a la fuerza el hilo que tarde mas de medio segundo
    en salir (con el ordenador ahogado pasa). Un hilo muerto asi puede llevarse un cerrojo de Windows o de
    la memoria y dejar colgado el DAW entero. Aqui siempre se espera a que termine: quien lo destruye tiene
    que haber cancelado antes lo que este en marcha (bs::Cancellation).
*/
class AnalysisThread : private juce::Thread
{
public:
    AnalysisThread() : juce::Thread ("BeatShuffler analysis") {}
    ~AnalysisThread() override   { stop(); }

    void addJob (std::function<void()> job)
    {
        {
            const juce::ScopedLock sl (lock);
            jobs.push_back (std::move (job));
        }
        startThread();      // si ya esta en marcha no hace nada
        notify();
    }

    /** Olvida lo que no ha empezado y espera, sin limite, a lo que este en marcha. */
    void stop()
    {
        signalThreadShouldExit();
        notify();
        stopThread (-1);
        const juce::ScopedLock sl (lock);
        jobs.clear();
    }

private:
    void run() override
    {
        while (! threadShouldExit())
        {
            std::function<void()> job;
            {
                const juce::ScopedLock sl (lock);
                if (! jobs.empty())
                {
                    job = std::move (jobs.front());
                    jobs.pop_front();
                }
            }
            if (job != nullptr)
                job();
            else
                wait (-1);
        }
    }

    juce::CriticalSection lock;
    std::deque<std::function<void()>> jobs;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AnalysisThread)
};
