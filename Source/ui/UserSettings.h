#pragma once

#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

namespace bs
{

/** Preferencias del usuario que valen para todos los proyectos (modo dia, tamano,
    tour de bienvenida). Se guardan en la carpeta de datos de la aplicacion.

    JUCE lo destruye al cerrarse la ultima copia del plugin. No puede ser un objeto estatico: por dentro lleva
    un temporizador, y al salir el programa se quedaba esperando a un hilo que Windows ya habia quitado (el
    DAW no acababa de cerrarse). Solo desde el hilo de la interfaz. */
class UserSettings : private juce::DeletedAtShutdown
{
public:
    static UserSettings& get();
    ~UserSettings() override;

    bool isDayMode() const;
    void setDayMode (bool);

    float getScale() const;          // 0.6 .. 2.0
    void setScale (float);

    /** "No volver a mostrar este tour (en ninguna instancia)". */
    bool isTourDisabled() const;
    void setTourDisabled (bool);

private:
    UserSettings();
    std::unique_ptr<juce::PropertiesFile> file;
    static UserSettings* instance;
};

} // namespace bs
