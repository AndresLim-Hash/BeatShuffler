// El programa suelto. Es la ventana de JUCE para plugins con una sola diferencia: guarda la sesion en su
// propio archivo. La de serie usa %APPDATA%/BeatShuffler/BeatShuffler.settings, que es el de los ajustes del
// plugin (tamaño, modo dia, tour): cada uno borraba lo del otro.
// Solo se compila en BeatShuffler_Standalone, con JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1 (ver CMakeLists).

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#include "dsp/UserData.h"

namespace bs
{

class StandaloneApp final : public juce::JUCEApplication
{
public:
    StandaloneApp()
    {
        juce::PropertiesFile::Options options;
        options.applicationName = "BeatShuffler";
        options.filenameSuffix = "-programa.settings";
        options.folderName = "BeatShuffler";
        options.osxLibrarySubFolder = "Application Support";

        const auto folder = userDataOverride();
        session = folder != juce::File() ? std::make_unique<juce::PropertiesFile> (folder.getChildFile ("BeatShuffler-programa.settings"), options)
                                         : std::make_unique<juce::PropertiesFile> (options);
    }

    const juce::String getApplicationName() override      { return "BeatShuffler"; }
    const juce::String getApplicationVersion() override   { return BEATSHUFFLER_VERSION; }
    bool moreThanOneInstanceAllowed() override            { return false; }     // comparten el archivo de la sesion

    void initialise (const juce::String&) override
    {
        if (juce::Desktop::getInstance().getDisplays().displays.isEmpty())
            return quit();

        window = std::make_unique<juce::StandaloneFilterWindow> (getApplicationName(), juce::Colour (0xff0c0e12), session.get(), false);
        window->setVisible (true);
    }

    void anotherInstanceStarted (const juce::String&) override
    {
        if (window != nullptr)
        {
            window->setMinimised (false);
            window->toFront (true);
        }
    }

    void shutdown() override
    {
        window = nullptr;
        session->saveIfNeeded();
    }

    void systemRequestedQuit() override
    {
        if (window != nullptr)
            window->pluginHolder->savePluginState();

        if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents())
            juce::Timer::callAfterDelay (100, [] { if (auto* app = juce::JUCEApplicationBase::getInstance()) app->systemRequestedQuit(); });
        else
            quit();
    }

private:
    std::unique_ptr<juce::PropertiesFile> session;
    std::unique_ptr<juce::StandaloneFilterWindow> window;
};

} // namespace bs

JUCE_CREATE_APPLICATION_DEFINE (bs::StandaloneApp)
