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
#include "Config.h"
void s2tOpenInEditor (void* rootComponent, const char* utf8Path); // PluginEditor.cpp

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
        if (! s2t::Config::get().rememberLast)
            appProperties.getUserSettings()->removeValue ("filterState"); // arrancar sin instrumento
        auto holder = std::make_unique<StandalonePluginHolder> (appProperties.getUserSettings(), false, String {}, nullptr,
                                                                Array<StandalonePluginHolder::PluginInOuts>(),
                                                                true /* autoOpenMidiDevices */);
        mainWindow.reset (new StandaloneFilterWindow (String ("32to64 by DSK"), // título completo; getApplicationName() sigue siendo el nombre interno (carpeta de ajustes)
                                                      LookAndFeel::getDefaultLookAndFeel().findColour (ResizableWindow::backgroundColourId),
                                                      std::move (holder)));
        const auto icon = ImageFileFormat::loadFrom (BinaryData::icon_png, BinaryData::icon_pngSize);
        mainWindow->setTitleBarButtonsRequired (DocumentWindow::allButtons, false); // minimizar, maximizar, cerrar
        mainWindow->setVisible (true);
        if (s2t::Config::get().winMax) // la ventana se cerró maximizada: se abre igual
        {
            s2t::Config::get().keepMaxUntilMs = Time::getMillisecondCounter() + 15000; // el instrumento recordado no la des-maximiza
            mainWindow->setFullScreen (true);
        }
        if (auto* peer = mainWindow->getPeer()) peer->setIcon (icon);

        // Un .vst3 / .dll / .zip pasado por línea de comandos (arrastrado sobre el exe, "Abrir con…") se carga al arrancar.
        for (auto& a : getCommandLineParameterArray())
        {
            const File f (a.unquoted());
            if (! f.exists() || ! (f.hasFileExtension ("vst3;dll;zip"))) continue;
            MessageManager::callAsync ([this, f]
            {
                if (mainWindow != nullptr) s2tOpenInEditor (static_cast<Component*> (mainWindow.get()), f.getFullPathName().toRawUTF8());
            });
            break;
        }
    }

    // El botón de cerrar de la ventana llama a quit() sin pasar por systemRequestedQuit(): el estado de la ventana se guarda aquí.
    void saveWindowState()
    {
        if (mainWindow == nullptr || mainWindow->getPeer() == nullptr) return;
        auto& c = s2t::Config::get();
        c.winMax = s2t::isHwndMaximised (mainWindow->getPeer()->getNativeHandle());
        c.save();
    }

    void shutdown() override
    {
        saveWindowState();
        mainWindow = nullptr;
        appProperties.saveIfNeeded();
    }

    void systemRequestedQuit() override
    {
        if (mainWindow != nullptr)
        {
            saveWindowState();
            mainWindow->pluginHolder->savePluginState();
        }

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
