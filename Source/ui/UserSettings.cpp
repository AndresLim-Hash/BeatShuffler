#include "ui/UserSettings.h"

namespace bs
{

UserSettings& UserSettings::get()
{
    static UserSettings instance;
    return instance;
}

UserSettings::UserSettings()
{
    juce::PropertiesFile::Options options;
    options.applicationName = "BeatShuffler";
    options.filenameSuffix = ".settings";
    options.folderName = "BeatShuffler";
    options.osxLibrarySubFolder = "Application Support";
    file = std::make_unique<juce::PropertiesFile> (options);
}

ThemeId UserSettings::getTheme() const
{
    return (ThemeId) juce::jlimit (0, (int) ThemeId::Count - 1, file->getIntValue ("theme", 0));
}

void UserSettings::setTheme (ThemeId t)
{
    file->setValue ("theme", (int) t);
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

bool UserSettings::wasGuideShown() const
{
    return file->getBoolValue ("guideShown", false);
}

void UserSettings::setGuideShown (bool shown)
{
    file->setValue ("guideShown", shown);
    file->saveIfNeeded();
}

} // namespace bs
