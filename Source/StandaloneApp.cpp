// Aplicación standalone de 32to64: igual que la de JUCE pero
//  - abre automáticamente TODAS las entradas MIDI (controlador externo listo para tocar),
//  - pone el icono propio en la ventana y la barra de tareas.
#include <juce_core/system/juce_TargetPlatform.h>
#include <juce_audio_plugin_client/detail/juce_CheckSettingMacros.h>
#include <juce_audio_plugin_client/detail/juce_IncludeSystemHeaders.h>
#include <juce_audio_plugin_client/detail/juce_IncludeModuleHeaders.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#include <BinaryData.h>

namespace juce
{
class S2TStandaloneApp final : public JUCEApplication
{
public:
    S2TStandaloneApp()
    {
        PropertiesFile::Options options;
        options.applicationName = CharPointer_UTF8 (JucePlugin_Name);
        options.filenameSuffix = ".settings";
        options.folderName = "";
        appProperties.setStorageParameters (options);
    }

    const String getApplicationName() override              { return CharPointer_UTF8 (JucePlugin_Name); }
    const String getApplicationVersion() override           { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override              { return true; }
    void anotherInstanceStarted (const String&) override    {}

    void initialise (const String&) override
    {
        auto holder = std::make_unique<StandalonePluginHolder> (appProperties.getUserSettings(), false, String {}, nullptr,
                                                                Array<StandalonePluginHolder::PluginInOuts>(),
                                                                true /* autoOpenMidiDevices */);
        mainWindow.reset (new StandaloneFilterWindow (getApplicationName(),
                                                      LookAndFeel::getDefaultLookAndFeel().findColour (ResizableWindow::backgroundColourId),
                                                      std::move (holder)));
        const auto icon = ImageFileFormat::loadFrom (BinaryData::icon_png, BinaryData::icon_pngSize);
        mainWindow->setTitleBarButtonsRequired (DocumentWindow::allButtons, false); // minimizar, maximizar, cerrar
        mainWindow->setVisible (true);
        if (auto* peer = mainWindow->getPeer()) peer->setIcon (icon);
    }

    void shutdown() override
    {
        mainWindow = nullptr;
        appProperties.saveIfNeeded();
    }

    void systemRequestedQuit() override
    {
        if (mainWindow != nullptr)
            mainWindow->pluginHolder->savePluginState();

        if (ModalComponentManager::getInstance()->cancelAllModalComponents())
            Timer::callAfterDelay (100, [] { if (auto* app = JUCEApplicationBase::getInstance()) app->systemRequestedQuit(); });
        else
            quit();
    }

private:
    ApplicationProperties appProperties;
    std::unique_ptr<StandaloneFilterWindow> mainWindow;
};
} // namespace juce

JUCE_CREATE_APPLICATION_DEFINE (juce::S2TStandaloneApp)
