#pragma once
#include "PluginProcessor.h"
#include "Config.h"

class PluginListPanel;
class TransportBar;
class S2TKeyboard;
class DetachedWindow;
class PcKeyHook;
class WheelsPanel;

class S2TEditor : public juce::AudioProcessorEditor,
                  public juce::FileDragAndDropTarget,
                  private juce::MenuBarModel,
                  private InnerHost::Listener,
                  private juce::ChangeListener,
                  private juce::Timer
{
public:
    void openFile (const juce::File&);
    explicit S2TEditor (S2TProcessor&);
    ~S2TEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override            { dragOver = false; repaint(); }

    void showNotice (const juce::String& text); // mensaje temporal en la franja de estado

private:
    juce::TooltipWindow tooltipWindow { nullptr, 700 }; // sin esto no se mostrarían los tooltips; en el escritorio (no hijo) para quedar POR ENCIMA de la ventana nativa del plugin
    static constexpr int menuH = 24, transportH = 36, stripH = 28, sideW = 250, minW = 820, minH = 520;

    // MenuBarModel
    juce::StringArray getMenuBarNames() override;
    juce::PopupMenu getMenuForIndex (int index, const juce::String& name) override;
    void menuItemSelected (int id, int index) override;

    // InnerHost::Listener (hilo de mensajes)
    void innerAboutToUnload() override;
    void innerLoaded() override { progNames.clear(); attachView(); }
    void innerProgramChanged (int current, int count) override;
    void innerEditorResized (int w, int h) override;

    void changeListenerCallback (juce::ChangeBroadcaster*) override; // Config
    void timerCallback() override;

    void attachView();
    void fitWindow (bool allowMaximise = true);
    juce::ResizableWindow* topWindow() const;
    void applyUpdateUi();
    void chooseFile (bool folder);
    void openZip (const juce::File&);
    void toggleRecording();
    void askUnload();
    void toggleDetach();
    void showPresetMenu();
    void stepPreset (int delta);
    void updatePresetUi();
    void retranslate();
    juce::HWNDComponent& activeView();
    int keyboardHeight() const;
    bool sidebarVisible() const;

    S2TProcessor& proc;
    s2t::S2TLookAndFeel laf;
    juce::MenuBarComponent menuBar;
    std::unique_ptr<TransportBar> transport;
    std::unique_ptr<PluginListPanel> sidebar;
    std::unique_ptr<S2TKeyboard> keyboard;
    juce::Label status;
    double loadProgress = -1.0; // indeterminada
    juce::ProgressBar loadBar { loadProgress };
    juce::Label loadLabel;
    juce::Rectangle<int> centerArea;
    bool loadingShown = false;
    void updateLoading();
    juce::ToggleButton holdBtn, bypassBtn;
    juce::Rectangle<int> meterArea;   // efecto: medidores de entrada/salida
    float meterIn = 0.0f, meterOut = 0.0f;
    juce::TextButton presetBtn, prevPresetBtn, nextPresetBtn; // selector de presets del instrumento cargado
    juce::TextButton updateBtn;   // aparece si hay una versión nueva en GitHub
    juce::Component::SafePointer<juce::DialogWindow> midiDialog;
    bool wasFull = false;
    juce::StringArray progNames;
    int progCur = 0, progCount = 0;
    juce::TextButton releaseBtn;                 // en el instrumento: «Pánico»
    juce::Slider gainSlider, mixSlider;          // ganancia de salida (instrumento y FX) y mezcla seco/húmedo (FX)
    juce::Rectangle<int> gainLabel, mixLabel;
    juce::TextButton locateBtn;                  // «Localizar…» cuando el plugin guardado en el proyecto ya no está en su sitio
    std::unique_ptr<WheelsPanel> wheels;
    juce::Component::SafePointer<juce::DialogWindow> filterDialog;
    bool missingShown = false;
    void locatePlugin();
    void updateLocateUi();
    juce::HWNDComponent view;
    std::unique_ptr<DetachedWindow> detached;
    std::unique_ptr<PcKeyHook> pcKeys;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Component::SafePointer<juce::DialogWindow> recDialog;

    juce::String notice;
    juce::uint32 noticeUntil = 0;
    int tick = 0;
    bool wasEnglish = false;
    bool hasView = false, viewResizable = false, dragOver = false, adjusting = false;
    int innerW = 0, innerH = 0;
    juce::uint32 lastUserResizeMs = 0;

    friend class TransportBar;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (S2TEditor)
};
