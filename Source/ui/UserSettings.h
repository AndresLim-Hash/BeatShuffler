#pragma once

#include <juce_data_structures/juce_data_structures.h>

namespace bs
{

/** Preferencias del usuario que valen para todos los proyectos (modo dia, tamano,
    tour de bienvenida). Se guardan en la carpeta de datos de la aplicacion. */
class UserSettings
{
public:
    static UserSettings& get();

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
};

} // namespace bs
