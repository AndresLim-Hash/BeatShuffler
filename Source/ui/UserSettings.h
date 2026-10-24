#pragma once

#include <juce_data_structures/juce_data_structures.h>
#include "ui/BeatShufflerLookAndFeel.h"

namespace bs
{

/** Preferencias del usuario que valen para todos los proyectos (tema, tamano,
    guia vista). Se guardan en la carpeta de datos de la aplicacion. */
class UserSettings
{
public:
    static UserSettings& get();

    ThemeId getTheme() const;
    void setTheme (ThemeId);

    float getScale() const;          // 0.6 .. 2.0
    void setScale (float);

    bool wasGuideShown() const;
    void setGuideShown (bool);

private:
    UserSettings();
    std::unique_ptr<juce::PropertiesFile> file;
};

} // namespace bs
