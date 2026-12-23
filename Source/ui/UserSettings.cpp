#include "ui/UserSettings.h"
#include "dsp/UserData.h"

namespace bs
{

UserSettings* UserSettings::instance = nullptr;

UserSettings& UserSettings::get()
{
    if (instance == nullptr)
        instance = new UserSettings();
    return *instance;
}

UserSettings::~UserSettings()
{
    instance = nullptr;
}

UserSettings::UserSettings()
{
    juce::PropertiesFile::Options options;
    options.applicationName = "BeatShuffler";
    options.filenameSuffix = ".settings";
    options.folderName = "BeatShuffler";
    options.osxLibrarySubFolder = "Application Support";

    if (const auto folder = userDataOverride(); folder != juce::File())
        file = std::make_unique<juce::PropertiesFile> (folder.getChildFile ("BeatShuffler.settings"), options);
    else
        file = std::make_unique<juce::PropertiesFile> (options);
}

bool UserSettings::isDayMode() const
{
    // Hasta la ronda 15 habia cuatro temas: quien usaba el claro (el 3) pasa al modo dia, los demas a la noche
    return file->getBoolValue ("dayMode", file->getIntValue ("theme", 0) == 3);
}

void UserSettings::setDayMode (bool day)
{
    file->setValue ("dayMode", day);
    file->saveIfNeeded();
}

float UserSettings::getScale() const
{
    return juce::jlimit (0.6f, 2.0f, (float) file->getDoubleValue ("scale", 1.0));
}

void UserSettings::setScale (float s)
{
    file->setValue ("scale", juce::jlimit (0.6, 2.0, (double) s));
    file->saveIfNeeded();
}

bool UserSettings::isTourDisabled() const
{
    return file->getBoolValue ("tourNever", false);
}

void UserSettings::setTourDisabled (bool disabled)
{
    file->setValue ("tourNever", disabled);
    file->saveIfNeeded();
}

} // namespace bs
