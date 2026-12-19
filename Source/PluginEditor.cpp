#include "Lang.h"
#include "PluginEditor.h"
#include "Dialogs.h"
#include "RecordingsDialog.h"
#include "MidiMapDialog.h"
#include "MidiFilterDialog.h"
#include "UpdateCheck.h"
#include <map>
#include <BinaryData.h>

using s2t::Config;
static juce::String U (const char* s) { return s2t::tr (s); }
static juce::String gNewVersion, gNewUrl; // versión nueva detectada (compartida por todos los editores del proceso)
static bool gAutoChecked = false;

namespace s2t
{
bool isHwndMaximised (void* h)
{
   #if JUCE_WINDOWS
    return h != nullptr && IsZoomed ((HWND) h) != 0;
   #else
    juce::ignoreUnused (h);
    return false;
   #endif
}
}
static bool isMaximised (const juce::Component* c) { auto* p = c != nullptr ? c->getPeer() : nullptr; return p != nullptr && s2t::isHwndMaximised (p->getNativeHandle()); }

// ================================================================ Lista lateral

// Banner de marca: abre la web al pulsarlo.
class BrandBanner : public juce::Component, public juce::SettableTooltipClient
{
public:
    BrandBanner()
    {
        img = juce::ImageFileFormat::loadFrom (BinaryData::banner_jpg, BinaryData::banner_jpgSize);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setTooltip ("www.dskmusic.com");
    }
    void paint (juce::Graphics& g) override
    {
        if (img.isNull()) return;
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (img, getLocalBounds().toFloat(), juce::RectanglePlacement::centred);
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mouseWasClicked()) juce::URL ("https://www.dskmusic.com").launchInDefaultBrowser();
    }
    int heightFor (int width) const { return img.isNull() ? 0 : juce::roundToInt (width * (float) img.getHeight() / (float) img.getWidth()); }
private:
    juce::Image img;
};

class PluginListPanel : public juce::Component, private juce::ListBoxModel, private juce::ChangeListener
{
public:
    std::function<void (const juce::File&)> onOpen;

    PluginListPanel()
    {
        addAndMakeVisible (search);
        search.setTextToShowWhenEmpty ((s2t::kFx ? U ("Buscar efecto…") : U ("Buscar instrumento…")), juce::Colours::grey);
        search.onTextChange = [this] { rebuild(); };
        search.setEscapeAndReturnKeysConsumed (false);

        addAndMakeVisible (filterBox);
        filterBox.onChange = [this]
        {
            auto& c = Config::get();
            c.listFilter = juce::jmax (0, filterBox.getSelectedId() - 1);
            c.save();
            rebuild();
        };
        fillFilterBox();

        addAndMakeVisible (list);
        list.setModel (this);
        list.setRowHeight (24);
        list.setMultipleSelectionEnabled (false);

        addAndMakeVisible (count);
        addAndMakeVisible (banner);
        count.setFont (juce::FontOptions (12.0f));

        addAndMakeVisible (scanBtn);
        scanBtn.onClick = [] { auto& c = Config::get(); if (c.isScanning()) c.cancelScan(); else c.startScan(); };
        addAndMakeVisible (removeBtn);
        removeBtn.setButtonText (U ("Quitar"));
        removeBtn.onClick = [this] { askRemove(); };

        Config::get().addChangeListener (this);
        rebuild();
    }
    ~PluginListPanel() override { Config::get().removeChangeListener (this); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId).contrasting (0.05f));
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (6);
        search.setBounds (r.removeFromTop (26));
        r.removeFromTop (4);
        filterBox.setBounds (r.removeFromTop (24));
        r.removeFromTop (6);
        auto bottom = r.removeFromBottom (28);
        removeBtn.setBounds (bottom.removeFromRight (70));
        bottom.removeFromRight (6);
        scanBtn.setBounds (bottom);
        r.removeFromBottom (4);
        banner.setBounds (r.removeFromBottom (banner.heightFor (r.getWidth())));
        r.removeFromBottom (4);
        count.setBounds (r.removeFromBottom (18));
        list.setBounds (r);
    }

private:
    void fillFilterBox()
    {
        const int sel = Config::get().listFilter;
        filterBox.clear (juce::dontSendNotification);
        int id = 1;
        for (auto t : { "Todos", "Favoritos ★", "Solo 64 bits", "Solo 32 bits", "Solo VST3", "Solo VST2" })
            filterBox.addItem (U (t), id++);
        filterBox.setSelectedId (sel + 1, juce::dontSendNotification);
    }

    // Prioridad entre duplicados (mismo nombre): 64 bits antes que 32, VST3 antes que VST2.
    static int rank (const s2t::PluginEntry& p) { return (p.is64 ? 2 : 0) + (p.isVst2 ? 0 : 1); }

    void rebuild()
    {
        auto& cfg = Config::get();
        fillFilterBox();
        const auto q = search.getText().trim();
        visible.clear();
        for (int i = 0; i < cfg.plugins.size(); ++i)
        {
            const auto& p = cfg.plugins.getReference (i);
            if (p.instrument == (s2t::kFx ? 1 : 0)) continue; // la lista de instrumentos oculta los efectos conocidos y la de efectos, los instrumentos
            if (q.isNotEmpty() && ! p.name.containsIgnoreCase (q) && ! p.vendor.containsIgnoreCase (q)) continue;
            switch (cfg.listFilter)
            {
                case 1: if (! cfg.isFavorite (p.path)) continue; break;
                case 2: if (! p.is64) continue; break;
                case 3: if (p.is64) continue; break;
                case 4: if (p.isVst2) continue; break;
                case 5: if (! p.isVst2) continue; break;
                default: break;
            }
            if (cfg.hideDuplicates && ! cfg.isFavorite (p.path))
            {
                bool hasBetter = false;
                for (int j = 0; j < cfg.plugins.size() && ! hasBetter; ++j)
                {
                    const auto& o = cfg.plugins.getReference (j);
                    if (j == i || o.instrument == (s2t::kFx ? 1 : 0) || ! o.name.equalsIgnoreCase (p.name)) continue;
                    hasBetter = rank (o) > rank (p) || (rank (o) == rank (p) && j < i);
                }
                if (hasBetter) continue;
            }
            visible.push_back (i);
        }
        // los favoritos primero (el resto conserva el orden alfabético)
        std::stable_partition (visible.begin(), visible.end(), [&] (int i) { return cfg.isFavorite (cfg.plugins.getReference (i).path); });
        list.updateContent();
        list.repaint();
        scanBtn.setButtonText (cfg.isScanning() ? U ("Cancelar escaneo") : U ("Escanear"));
        scanBtn.setTooltip (U ("Busca plugins en las carpetas configuradas (solo cuando lo pides)"));
        count.setText (cfg.isScanning() ? cfg.getScanStatus()
                                        : juce::String ((int) visible.size()) + (s2t::kFx ? U (" efectos") : U (" instrumentos"))
                                              + (cfg.plugins.isEmpty() ? U (" · pulsa Escanear") : juce::String()),
                       juce::dontSendNotification);
    }

    void changeListenerCallback (juce::ChangeBroadcaster*) override { rebuild(); }

    int getNumRows() override { return (int) visible.size(); }

    const s2t::PluginEntry* entryAt (int row) const
    {
        auto& cfg = Config::get();
        if (! juce::isPositiveAndBelow (row, (int) visible.size())) return nullptr;
        const int idx = visible[(size_t) row];
        return juce::isPositiveAndBelow (idx, cfg.plugins.size()) ? &cfg.plugins.getReference (idx) : nullptr;
    }

    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        const auto* p = entryAt (row);
        if (p == nullptr) return;
        if (selected) g.fillAll (s2t::accent().withAlpha (0.4f));

        const auto fg = getLookAndFeel().findColour (juce::Label::textColourId);
        juce::String tag = p->isVst2 ? "VST2" : "VST3";
        if (! p->is64) tag = "32 " + tag;

        g.setFont (juce::FontOptions (11.0f));
        const int tagW = 62;
        g.setColour (p->is64 ? fg.withAlpha (0.5f) : s2t::accent());
        g.drawText (tag, w - tagW - 4, 0, tagW, h, juce::Justification::centredRight);

        const bool fav = Config::get().isFavorite (p->path);
        if (fav)
        {
            g.setColour (juce::Colour (0xffe8b923));
            g.setFont (juce::FontOptions (13.0f));
            g.drawText (juce::String::fromUTF8 ("\xe2\x98\x85"), 4, 0, 14, h, juce::Justification::centred);
        }
        g.setColour (fg);
        g.setFont (juce::FontOptions (14.0f));
        g.drawText (p->name, fav ? 20 : 8, 0, w - tagW - (fav ? 28 : 16), h, juce::Justification::centredLeft, true);
    }

    // Al dejar el ratón sobre un instrumento: ubicación, tamaño, fecha... y dónde están sus posibles duplicados.
    juce::String getTooltipForRow (int row) override
    {
        const auto* p = entryAt (row);
        if (p == nullptr) return {};
        const juce::File f (p->path);
        juce::int64 size = f.getSize();
        if (f.isDirectory())
            for (auto& c : f.findChildFiles (juce::File::findFiles, true)) size += c.getSize();

        juce::String t = p->name;
        if (p->vendor.isNotEmpty()) t << "  (" << p->vendor << ")";
        t << "\n" << U ("Formato: ") << (p->isVst2 ? "VST2" : "VST3") << ", " << (p->is64 ? "64 bit" : "32 bit")
          << "\n" << U ("Ubicación: ") << p->path
          << "\n" << U ("Tamaño: ") << juce::File::descriptionOfSizeInBytes (size)
          << "\n" << U ("Modificado: ") << f.getLastModificationTime().formatted ("%Y-%m-%d %H:%M");

        juce::StringArray others;
        for (auto& o : Config::get().plugins)
            if (o.path != p->path && o.instrument != (s2t::kFx ? 1 : 0) && o.name.equalsIgnoreCase (p->name))
                others.add (juce::String (o.isVst2 ? "VST2 " : "VST3 ") + (o.is64 ? "64" : "32") + " bit: " + o.path);
        if (others.isEmpty()) return t;
        return t + "\n\n" + U ("Posibles duplicados:") + "\n" + others.joinIntoString ("\n");
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { openRow (row); }
    void returnKeyPressed (int row) override { openRow (row); }
    void deleteKeyPressed (int) override { askRemove(); }

    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu()) return;
        list.selectRow (row);
        const auto* p = entryAt (row);
        if (p == nullptr) return;
        const auto path = p->path;
        const bool fav = Config::get().isFavorite (path);
        juce::PopupMenu m;
        m.addItem (1, U ("Abrir"));
        m.addItem (5, U ("Abrir carpeta del instrumento"));
        m.addItem (3, fav ? U ("Quitar de favoritos") : U ("Añadir a favoritos ★"));
        m.addItem (4, U ("Ocultar duplicados (prefiere 64 bits y VST3)"), true, Config::get().hideDuplicates);
        m.addSeparator();
        m.addItem (2, U ("Quitar de la lista…"));
        m.showMenuAsync ({}, [safe = juce::Component::SafePointer<PluginListPanel> (this), row, path, fav] (int r)
        {
            if (safe == nullptr) return;
            if (r == 1) safe->openRow (row);
            if (r == 2) safe->askRemove();
            if (r == 3) Config::get().setFavorite (path, ! fav);
            if (r == 5) { const juce::File f (path); if (f.exists()) f.revealToUser(); else f.getParentDirectory().startAsProcess(); }
            if (r == 4) { auto& c = Config::get(); c.hideDuplicates = ! c.hideDuplicates; c.save(); c.sendChangeMessage(); }
        });
    }

    void openRow (int row)
    {
        if (const auto* p = entryAt (row); p != nullptr && onOpen) onOpen (juce::File (p->path));
    }

    void askRemove()
    {
        const auto* p = entryAt (list.getSelectedRow());
        if (p == nullptr) return;
        const auto path = p->path, nm = p->name;
        s2t::confirmAsync (this, U ("Quitar instrumento"),
                           U ("¿Quitar «") + nm + U ("» de la lista?\n\nNo se borra el archivo del disco. "
                              "Puedes recuperarlo con Instrumentos ▸ Restaurar eliminados."),
                           U ("Quitar"), [path] { Config::get().removePlugin (path); });
    }

    BrandBanner banner;
    juce::TextEditor search;
    juce::ComboBox filterBox;
    juce::ListBox list;
    juce::Label count;
    juce::TextButton scanBtn, removeBtn;
    std::vector<int> visible;
};

// ================================================================ Teclado en pantalla

// Se ajusta al ancho disponible: siempre ocupa todo el ancho, sin huecos a los lados.
class S2TKeyboard : public juce::MidiKeyboardComponent
{
public:
    // ownKeys=false: las teclas del PC las gestiona PcKeyHook (standalone), así suenan con cualquier foco.
    S2TKeyboard (S2TProcessor& p, bool ownKeysIn)
        : juce::MidiKeyboardComponent (p.keyboardState, juce::MidiKeyboardComponent::horizontalKeyboard), proc (p), ownKeys (ownKeysIn)
    {
        setScrollButtonsVisible (false);
        setKeyPressBaseOctave (4);              // la tecla A del PC = Do central
        setWantsKeyboardFocus (true);
        setMidiChannel (1);
        setColour (juce::MidiKeyboardComponent::keyDownOverlayColourId, s2t::accent().withAlpha (0.85f));
        setColour (juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, s2t::accent().withAlpha (0.35f));
    }

    void resized() override
    {
        fit();
        juce::MidiKeyboardComponent::resized();
    }

    bool keyPressed (const juce::KeyPress& k) override   { return ownKeys && juce::MidiKeyboardComponent::keyPressed (k); }
    bool keyStateChanged (bool d) override               { return ownKeys && juce::MidiKeyboardComponent::keyStateChanged (d); }

protected:
    void drawWhiteNote (int note, juce::Graphics& g, juce::Rectangle<float> area, bool isDown, bool isOver,
                        juce::Colour line, juce::Colour text) override
    {
        juce::MidiKeyboardComponent::drawWhiteNote (note, g, area, isDown || proc.isNoteHeld (note), isOver, line, text);
    }
    void drawBlackNote (int note, juce::Graphics& g, juce::Rectangle<float> area, bool isDown, bool isOver,
                        juce::Colour noteFill) override
    {
        juce::MidiKeyboardComponent::drawBlackNote (note, g, area, isDown || proc.isNoteHeld (note), isOver, noteFill);
    }

private:
    static bool isWhite (int n) { const int k = n % 12; return k == 0 || k == 2 || k == 4 || k == 5 || k == 7 || k == 9 || k == 11; }

    void fit()
    {
        const int w = getWidth();
        if (w <= 0 || fitting) return;
        const juce::ScopedValueSetter<bool> guard (fitting, true);

        const int nWhite = juce::jlimit (8, 52, juce::roundToInt ((float) w / 26.0f)); // ~26 px por tecla blanca
        int start = 60 - 12 * juce::roundToInt ((float) nWhite / 14.0f);               // centrado en el Do central
        start = juce::jmax (0, start - start % 12);
        auto endFor = [&] (int s) { int n = s, c = 0; while (n <= 127) { if (isWhite (n) && ++c == nWhite) return n; ++n; } return 127; };
        int end = endFor (start);
        while (end >= 127 && start >= 12) { start -= 12; end = endFor (start); }

        // contamos las blancas reales del rango para repartir el ancho exacto
        int whites = 0;
        for (int n = start; n <= end; ++n) if (isWhite (n)) ++whites;
        if (start != lastStart || end != lastEnd) { setAvailableRange (start, end); lastStart = start; lastEnd = end; }
        setLowestVisibleKey (start);
        const float kw = (float) w / (float) juce::jmax (1, whites);
        if (std::abs (kw - getKeyWidth()) > 0.001f) setKeyWidth (kw);
    }

    S2TProcessor& proc;
    const bool ownKeys;
    bool fitting = false;
    int lastStart = -1, lastEnd = -1;
};


// ================================================================ Teclado del PC con cualquier foco (solo standalone)

#if JUCE_WINDOWS
// Gancho de teclado de bajo nivel: mientras la app sea la ventana activa (ventana principal, separada, o el propio
// plugin incrustado) las teclas A-W-S-E-D-F-T-G-Y-H-U-J-K-O-L-P tocan notas; Z / X cambian de octava.
class PcKeyHook
{
public:
    explicit PcKeyHook (S2TProcessor& p) : proc (p)
    {
        self = this;
        hook = SetWindowsHookExW (WH_KEYBOARD_LL, &PcKeyHook::cb, GetModuleHandleW (nullptr), 0);
    }
    ~PcKeyHook()
    {
        if (hook != nullptr) UnhookWindowsHookEx (hook);
        for (auto& kv : pressed) proc.keyboardState.noteOff (1, kv.second, 0.0f);
        self = nullptr;
    }
    std::atomic<bool> enabled { true };

private:
    static int semitone (DWORD vk)
    {
        static const char keys[] = "AWSEDFTGYHUJKOLP";
        for (int i = 0; keys[i] != 0; ++i) if ((DWORD) keys[i] == vk) return i;
        return -1;
    }
    static bool ours()
    {
        DWORD pid = 0;
        GetWindowThreadProcessId (GetForegroundWindow(), &pid);
        return pid == GetCurrentProcessId();
    }
    bool handle (WPARAM w, const KBDLLHOOKSTRUCT& k)
    {
        static const bool allowInjected = juce::SystemStats::getEnvironmentVariable ("S2T_ALLOW_INJECTED_KEYS", {}) == "1"; // solo para grabar demos
        if ((k.flags & LLKHF_INJECTED) && ! allowInjected) return false;
        const DWORD vk = k.vkCode;
        if (w == WM_KEYUP || w == WM_SYSKEYUP)
        {
            auto it = pressed.find (vk);
            if (it == pressed.end()) return false;
            proc.keyboardState.noteOff (1, it->second, 0.0f);
            pressed.erase (it);
            return true;
        }
        if (w != WM_KEYDOWN && w != WM_SYSKEYDOWN) return false;
        if (! enabled.load() || ! ours()) return false;
        if ((GetKeyState (VK_CONTROL) | GetKeyState (VK_MENU)) & 0x8000) return false;
        if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0) return false;
        if (dynamic_cast<juce::TextInputTarget*> (juce::Component::getCurrentlyFocusedComponent()) != nullptr) return false;

        if (vk == 'Z' || vk == 'X') { octave = juce::jlimit (0, 8, octave + (vk == 'X' ? 1 : -1)); return true; }
        const int s = semitone (vk);
        if (s < 0) return false;
        if (pressed.count (vk) != 0) return true; // autorepetición
        const int note = 12 * (octave + 1) + s;
        if (note > 127) return true;
        pressed[vk] = note;
        proc.keyboardState.noteOn (1, note, 0.8f);
        return true;
    }
    static LRESULT CALLBACK cb (int code, WPARAM w, LPARAM l)
    {
        if (code == HC_ACTION && self != nullptr && self->handle (w, *(const KBDLLHOOKSTRUCT*) l)) return 1;
        return CallNextHookEx (nullptr, code, w, l);
    }

    S2TProcessor& proc;
    HHOOK hook = nullptr;
    std::map<DWORD, int> pressed;
    int octave = 4;
    static inline PcKeyHook* self = nullptr;
};
#else
class PcKeyHook { public: explicit PcKeyHook (S2TProcessor&) {} std::atomic<bool> enabled { true }; };
#endif

// ================================================================ Ventana separada del instrumento

class DetachedWindow : public juce::DocumentWindow
{
public:
    DetachedWindow (const juce::String& title, juce::Colour bg, std::function<void()> onCloseIn)
        : juce::DocumentWindow (title, bg, juce::DocumentWindow::allButtons), onClose (std::move (onCloseIn))
    {
        setUsingNativeTitleBar (true);
        setContentNonOwned (&view, true);
    }
    void closeButtonPressed() override { if (onClose) onClose(); }
    juce::HWNDComponent view;
private:
    std::function<void()> onClose;
};

// ================================================================ Barra de transporte (grabación + metrónomo)

class TransportBar : public juce::Component
{
public:
    TransportBar (S2TEditor& e, S2TProcessor& p, bool standalone) : editor (e), proc (p), isStandalone (standalone)
    {
        auto& r = proc.recorder;
        for (auto* c : std::initializer_list<juce::Component*> { &recBtn, &stopBtn, &playBtn, &timeLabel, &metroBtn, &bpmSlider,
                                                                  &beatsBox, &volSlider, &countBtn, &takesBtn })
            addAndMakeVisible (c);
        if (! isStandalone) addAndMakeVisible (syncBtn);

        recBtn.setButtonText (U ("● Grabar"));
        stopBtn.setButtonText (U ("■"));
        playBtn.setButtonText (U ("▶"));
        recBtn.setTooltip (s2t::kFx ? U ("Graba la salida del efecto (ya procesada)") : U ("Graba SOLO el sonido del instrumento (el metrónomo no entra en la grabación)"));
        if (s2t::kFx) for (auto* c : std::initializer_list<juce::Component*> { &metroBtn, &bpmSlider, &beatsBox, &volSlider, &countBtn, &syncBtn }) c->setVisible (false);
        stopBtn.setTooltip (U ("Detener grabación o reproducción"));
        playBtn.setTooltip (U ("Reproducir la última grabación"));
        takesBtn.setButtonText (U ("Grabaciones…"));
        timeLabel.setJustificationType (juce::Justification::centred);

        metroBtn.setButtonText (U ("Metrónomo"));
        countBtn.setButtonText (U ("Cuenta"));
        countBtn.setTooltip (U ("Un compás de clics antes de empezar a grabar"));
        syncBtn.setButtonText ("DAW");
        syncBtn.setTooltip (U ("Seguir el tempo del DAW (solo suena con el transporte en marcha)"));

        bpmSlider.setSliderStyle (juce::Slider::IncDecButtons);
        bpmSlider.setIncDecButtonsMode (juce::Slider::incDecButtonsDraggable_AutoDirection);
        bpmSlider.setRange (20, 300, 1);
        bpmSlider.setTextValueSuffix (" bpm");
        bpmSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 62, 24);
        for (int b = 2; b <= 7; ++b) beatsBox.addItem (juce::String (b) + "/4", b);
        volSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        volSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        volSlider.setRange (0.0, 1.0, 0.01);
        volSlider.setTooltip (U ("Volumen del metrónomo"));

        recBtn.onClick = [this] { editor.toggleRecording(); };
        stopBtn.onClick = [this]
        {
            if (proc.recorder.isRecording()) editor.toggleRecording();
            else proc.recorder.stopPlayback();
        };
        playBtn.onClick = [this]
        {
            if (proc.recorder.isPlaying()) { proc.recorder.stopPlayback(); return; }
            const auto takes = s2t::Recorder::listTakes();
            if (takes.isEmpty()) { editor.showNotice (U ("Todavía no hay grabaciones.")); return; }
            juce::String err;
            if (! proc.recorder.play (takes[0], err)) editor.showNotice (err);
        };
        takesBtn.onClick = [this] { editor.menuItemSelected (52, 0); };

        metroBtn.onClick = [this] { proc.recorder.metroOn = metroBtn.getToggleState(); };
        countBtn.onClick = [this] { proc.recorder.countIn = countBtn.getToggleState(); };
        syncBtn.onClick = [this] { proc.recorder.syncDaw = syncBtn.getToggleState(); };
        bpmSlider.onValueChange = [this] { proc.recorder.bpm = (int) bpmSlider.getValue(); };
        beatsBox.onChange = [this] { proc.recorder.beats = beatsBox.getSelectedId(); };
        volSlider.onValueChange = [this] { proc.recorder.volume = (float) volSlider.getValue(); };
        for (auto* b : { &metroBtn, &countBtn, &syncBtn }) b->setClickingTogglesState (true);
        (void) r;
        syncFromProcessor();
    }

    void syncFromProcessor()
    {
        auto& r = proc.recorder;
        metroBtn.setToggleState (r.metroOn.load(), juce::dontSendNotification);
        countBtn.setToggleState (r.countIn.load(), juce::dontSendNotification);
        syncBtn.setToggleState (r.syncDaw.load(), juce::dontSendNotification);
        bpmSlider.setValue (r.bpm.load(), juce::dontSendNotification);
        bpmSlider.setEnabled (! r.syncDaw.load());
        beatsBox.setSelectedId (r.beats.load(), juce::dontSendNotification);
        volSlider.setValue (r.volume.load(), juce::dontSendNotification);
    }

    void refresh() // cada ~60 ms
    {
        auto& r = proc.recorder;
        const bool rec = r.isRecording(), pl = r.isPlaying();
        recBtn.setColour (juce::TextButton::buttonColourId, rec ? juce::Colour (0xffc0392b) : getLookAndFeel().findColour (juce::TextButton::buttonColourId));
        recBtn.setButtonText (rec ? U ("● Grabando") : U ("● Grabar"));
        playBtn.setButtonText (pl ? U ("❚❚") : U ("▶"));

        juce::String t;
        if (rec) t = r.isCountingIn() ? U ("Cuenta…") : fmt (r.recordSeconds());
        else if (pl) t = fmt (r.playPosition());
        else t = "0:00.0";
        timeLabel.setText (t, juce::dontSendNotification);
        timeLabel.setColour (juce::Label::textColourId, rec ? juce::Colour (0xffff6b6b) : getLookAndFeel().findColour (juce::Label::textColourId));
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (6, 4);
        auto take = [&] (juce::Component& c, int w) { c.setBounds (r.removeFromLeft (w)); r.removeFromLeft (6); };
        take (recBtn, 92); take (stopBtn, 30); take (playBtn, 30); take (timeLabel, 66);
        r.removeFromLeft (10);
        if (s2t::kFx) { takesBtn.setBounds (r.removeFromRight (108)); return; } // efecto: sin metrónomo
        take (metroBtn, 100); take (bpmSlider, 118); take (beatsBox, 56); take (volSlider, 74); take (countBtn, 66);
        if (! isStandalone) take (syncBtn, 52);
        takesBtn.setBounds (r.removeFromRight (108));
    }

private:
    static juce::String fmt (double s)
    {
        const int t = (int) (s * 10.0);
        return juce::String::formatted ("%d:%02d.%d", t / 600, (t / 10) % 60, t % 10);
    }

    friend class S2TEditor;
    S2TEditor& editor;
    S2TProcessor& proc;
    const bool isStandalone;
    juce::TextButton recBtn, stopBtn, playBtn, takesBtn;
    juce::Label timeLabel;
    juce::ToggleButton metroBtn, countBtn, syncBtn;
    juce::Slider bpmSlider, volSlider;
    juce::ComboBox beatsBox;
};

// Ruedas de pitch y modulación + pedal de sustain en pantalla (a la izquierda del teclado). Todo por atomics del procesador.
class WheelsPanel : public juce::Component
{
public:
    explicit WheelsPanel (S2TProcessor& p) : proc (p)
    {
        for (auto* s : { &pitch, &mod })
        {
            addAndMakeVisible (*s);
            s->setSliderStyle (juce::Slider::LinearVertical);
            s->setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        }
        pitch.setRange (0, 16383, 1); pitch.setValue (8192, juce::dontSendNotification);
        pitch.setDoubleClickReturnValue (true, 8192);
        pitch.onValueChange = [this] { proc.uiPitch = (int) pitch.getValue(); };
        pitch.onDragEnd = [this] { pitch.setValue (8192); };   // la rueda vuelve al centro al soltarla
        mod.setRange (0, 127, 1); mod.setValue (0, juce::dontSendNotification);
        mod.onValueChange = [this] { proc.uiMod = (int) mod.getValue(); };
        addAndMakeVisible (pedal);
        pedal.setClickingTogglesState (true);
        pedal.onClick = [this] { proc.uiSustain = pedal.getToggleState(); };
        retranslate();
    }
    void retranslate()
    {
        pitch.setTooltip (s2t::tr ("Rueda de pitch (vuelve al centro al soltarla)"));
        mod.setTooltip (s2t::tr ("Rueda de modulación"));
        pedal.setButtonText (s2t::tr ("Pedal"));
        pedal.setTooltip (s2t::tr ("Pedal de sustain (clic para activar / desactivar)"));
    }
    void sync() // tras un pánico u otro cambio desde fuera
    {
        if (! pitch.isMouseButtonDown()) pitch.setValue (proc.uiPitch.load(), juce::dontSendNotification);
        if (! mod.isMouseButtonDown())   mod.setValue (proc.uiMod.load(), juce::dontSendNotification);
        pedal.setToggleState (proc.uiSustain.load(), juce::dontSendNotification);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (4, 3);
        r.removeFromBottom (12); // rótulos
        pitch.setBounds (r.removeFromLeft (22)); r.removeFromLeft (3);
        mod.setBounds (r.removeFromLeft (22));   r.removeFromLeft (5);
        pedal.setBounds (r.withSizeKeepingCentre (r.getWidth(), juce::jmin (r.getHeight(), 44)));
    }
    void paint (juce::Graphics& g) override
    {
        g.setColour (findColour (juce::Label::textColourId).withAlpha (0.7f));
        g.setFont (juce::FontOptions (9.5f));
        auto r = getLocalBounds().reduced (4, 3).removeFromBottom (12);
        g.drawText ("Pitch", r.removeFromLeft (28), juce::Justification::centred);
        g.drawText ("Mod", r.removeFromLeft (24), juce::Justification::centred);
    }
private:
    S2TProcessor& proc;
    juce::Slider pitch, mod;
    juce::TextButton pedal;
};

// Selector de presets con buscador y favoritos (los favoritos se guardan por plugin + nombre del preset).
class PresetPicker : public juce::Component, private juce::ListBoxModel
{
public:
    PresetPicker (const juce::String& pluginPath, const juce::StringArray& namesIn, int currentIn, std::function<void (int)> pickIn)
        : path (pluginPath), names (namesIn), current (currentIn), pick (std::move (pickIn)), laf (Config::get().dark)
    {
        setLookAndFeel (&laf);
        addAndMakeVisible (search);
        search.setTextToShowWhenEmpty (s2t::tr ("Buscar preset…"), juce::Colours::grey);
        search.onTextChange = [this] { rebuild(); };
        search.onReturnKey = [this] { if (! rows.isEmpty()) choose (rows[0]); };
        addAndMakeVisible (favOnly);
        favOnly.setButtonText (s2t::tr ("Solo favoritos ★"));
        favOnly.onClick = [this] { rebuild(); };
        addAndMakeVisible (list);
        list.setModel (this);
        list.setRowHeight (24);
        rebuild();
        const int at = rows.indexOf (current);
        if (at >= 0) { list.selectRow (at, false, true); list.scrollToEnsureRowIsOnscreen (at); }
        setSize (360, 440);
    }
    ~PresetPicker() override { setLookAndFeel (nullptr); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        search.setBounds (r.removeFromTop (26)); r.removeFromTop (4);
        favOnly.setBounds (r.removeFromTop (22)); r.removeFromTop (4);
        list.setBounds (r);
    }
    void parentHierarchyChanged() override { if (isShowing()) search.grabKeyboardFocus(); }

private:
    juce::String label (int i) const { const auto n = names[i].trim(); return juce::String (i + 1) + ".  " + (n.isNotEmpty() ? n : s2t::tr ("Preset ") + juce::String (i + 1)); }
    juce::String keyOf (int i) const { return Config::presetKey (path, names[i]); }

    void rebuild()
    {
        rows.clear();
        const auto q = search.getText().trim();
        for (int i = 0; i < names.size(); ++i)
        {
            if (q.isNotEmpty() && ! label (i).containsIgnoreCase (q)) continue;
            if (favOnly.getToggleState() && ! Config::get().isPresetFavorite (keyOf (i))) continue;
            rows.add (i);
        }
        list.updateContent(); list.repaint();
    }
    void choose (int index)
    {
        if (pick) pick (index);
        if (auto* cb = findParentComponentOfClass<juce::CallOutBox>()) cb->dismiss();
    }

    int getNumRows() override { return rows.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, rows.size())) return;
        const int i = rows[row];
        if (selected || i == current) { g.setColour (s2t::accent().withAlpha (selected ? 0.35f : 0.18f)); g.fillRect (0, 0, w, h); }
        g.setColour (findColour (juce::Label::textColourId));
        g.setFont (juce::FontOptions (14.0f));
        g.drawText (label (i), 8, 0, w - 40, h, juce::Justification::centredLeft, true);
        const bool fav = Config::get().isPresetFavorite (keyOf (i));
        g.setColour (fav ? s2t::accent() : findColour (juce::Label::textColourId).withAlpha (0.35f));
        g.drawText (fav ? juce::String::fromUTF8 ("\xe2\x98\x85") : juce::String::fromUTF8 ("\xe2\x98\x86"), w - 32, 0, 28, h, juce::Justification::centred);
    }
    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (! juce::isPositiveAndBelow (row, rows.size())) return;
        const int i = rows[row];
        if (e.x > list.getWidth() - 36) { auto& c = Config::get(); c.setPresetFavorite (keyOf (i), ! c.isPresetFavorite (keyOf (i))); if (favOnly.getToggleState()) rebuild(); else list.repaint(); return; }
        choose (i);
    }
    void returnKeyPressed (int row) override { if (juce::isPositiveAndBelow (row, rows.size())) choose (rows[row]); }

    juce::String path;
    juce::StringArray names;
    int current;
    std::function<void (int)> pick;
    s2t::S2TLookAndFeel laf;
    juce::TextEditor search;
    juce::ToggleButton favOnly;
    juce::ListBox list;
    juce::Array<int> rows;
};

// ================================================================ Editor

S2TEditor::S2TEditor (S2TProcessor& p)
    : AudioProcessorEditor (p), proc (p), laf (Config::get().dark), menuBar (this), wasEnglish (Config::get().english())
{
    setLookAndFeel (&laf);
    tooltipWindow.setLookAndFeel (&laf); // la ventana del tooltip es de escritorio: no hereda el estilo del editor

    addAndMakeVisible (menuBar);
    transport = std::make_unique<TransportBar> (*this, proc, proc.wrapperType == juce::AudioProcessor::wrapperType_Standalone);
    addAndMakeVisible (*transport);
    sidebar = std::make_unique<PluginListPanel>();
    sidebar->onOpen = [this] (const juce::File& f) { openFile (f); };
    addAndMakeVisible (*sidebar);
    addAndMakeVisible (status);
    addChildComponent (loadBar);
    addChildComponent (loadLabel);
    loadLabel.setJustificationType (juce::Justification::centred);
    loadLabel.setFont (juce::FontOptions (18.0f));
    status.setText (proc.getStatus(), juce::dontSendNotification);

    addAndMakeVisible (holdBtn);
    holdBtn.setToggleState (proc.getHoldKeys(), juce::dontSendNotification);
    holdBtn.onClick = [this] { proc.setHoldKeys (holdBtn.getToggleState()); };
    addAndMakeVisible (releaseBtn);
    addAndMakeVisible (gainSlider);
    gainSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    gainSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    gainSlider.setRange (-24.0, 12.0, 0.1);
    gainSlider.setDoubleClickReturnValue (true, 0.0);
    gainSlider.textFromValueFunction = [] (double v) { return juce::String (v, 1) + " dB"; };
    gainSlider.setPopupDisplayEnabled (true, true, this);
    gainSlider.setValue (juce::Decibels::gainToDecibels (proc.outGain.load(), -24.0f), juce::dontSendNotification);
    gainSlider.onValueChange = [this] { proc.outGain = gainSlider.getValue() <= -24.0 ? 0.0f : juce::Decibels::decibelsToGain ((float) gainSlider.getValue()); };
    if (s2t::kFx)
    {
        addAndMakeVisible (mixSlider);
        mixSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        mixSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        mixSlider.setRange (0.0, 100.0, 1.0);
        mixSlider.setDoubleClickReturnValue (true, 100.0);
        mixSlider.textFromValueFunction = [] (double v) { return juce::String ((int) v) + " %"; };
        mixSlider.setPopupDisplayEnabled (true, true, this);
        mixSlider.setValue (100.0 * proc.mix.load(), juce::dontSendNotification);
        mixSlider.onValueChange = [this] { proc.mix = (float) (mixSlider.getValue() / 100.0); };
    }
    addChildComponent (locateBtn);
    locateBtn.onClick = [this] { locatePlugin(); };
    for (auto* b : { &presetBtn, &prevPresetBtn, &nextPresetBtn }) addChildComponent (*b);
    addChildComponent (updateBtn);
    updateBtn.onClick = [] { if (gNewUrl.isNotEmpty()) juce::URL (gNewUrl).launchInDefaultBrowser(); };
    if (s2t::autoCheckDue() && ! gAutoChecked)
    {
        gAutoChecked = true;
        s2t::checkForUpdates ([safe = juce::Component::SafePointer<S2TEditor> (this)] (bool, const juce::String& v, const juce::String& url)
        {
            if (v.isNotEmpty()) { gNewVersion = v; gNewUrl = url; }
            if (safe != nullptr) safe->applyUpdateUi();
        });
    }
    prevPresetBtn.setButtonText (juce::String::fromUTF8 ("\xe2\x97\x80"));
    nextPresetBtn.setButtonText (juce::String::fromUTF8 ("\xe2\x96\xb6"));
    presetBtn.onClick = [this] { showPresetMenu(); };
    prevPresetBtn.onClick = [this] { stepPreset (-1); };
    nextPresetBtn.onClick = [this] { stepPreset (+1); };
    retranslate();
    applyUpdateUi();
    releaseBtn.onClick = [this] { proc.panic(); if (wheels != nullptr) wheels->sync(); };

    const bool standalone = proc.wrapperType == juce::AudioProcessor::wrapperType_Standalone;
    if (standalone) pcKeys = std::make_unique<PcKeyHook> (proc);
    keyboard = std::make_unique<S2TKeyboard> (proc, ! standalone);
    addChildComponent (*keyboard);
    keyboard->setVisible (! s2t::kFx && Config::get().showKeyboard);
    if (s2t::kFx)
    {
        holdBtn.setVisible (false); releaseBtn.setVisible (false);
        addAndMakeVisible (bypassBtn);
        bypassBtn.setToggleState (proc.bypass.load(), juce::dontSendNotification);
        bypassBtn.onClick = [this] { proc.bypass = bypassBtn.getToggleState(); repaint(); };
    }
    if (! s2t::kFx) { wheels = std::make_unique<WheelsPanel> (proc); addChildComponent (*wheels); }
    addAndMakeVisible (view);
    updateLocateUi();

    setSize (1000, 660);
    setResizable (true, true);
    setResizeLimits (minW, minH, 8192, 8192);

    proc.host.addListener (this);
    Config::get().addChangeListener (this);
    if (proc.host.isLoaded()) { attachView(); innerProgramChanged (proc.host.getProgramCurrent(), proc.host.getProgramCount()); }
    startTimer (60);
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<S2TEditor> (this)]
                                     { if (safe != nullptr && safe->keyboard->isVisible()) safe->keyboard->grabKeyboardFocus(); });
}

S2TEditor::~S2TEditor()
{
    stopTimer();
    tooltipWindow.setLookAndFeel (nullptr);
    if (recDialog != nullptr) recDialog->exitModalState (0); // la ventana de grabaciones usa el procesador
    if (midiDialog != nullptr) midiDialog->exitModalState (0);
    if (filterDialog != nullptr) filterDialog->exitModalState (0);
    Config::get().removeChangeListener (this);
    proc.host.removeListener (this);
    menuBar.setModel (nullptr);
    if (hasView)
    {
        view.setHWND (nullptr);   // suelta la ventana ajena...
        if (detached != nullptr) detached->view.setHWND (nullptr);
        proc.host.hideEditor();   // ...y el proceso externo cierra su editor
    }
    detached.reset();
    pcKeys.reset();
    setLookAndFeel (nullptr);
}

juce::HWNDComponent& S2TEditor::activeView() { return detached != nullptr ? detached->view : view; }

void S2TEditor::retranslate()
{
    holdBtn.setButtonText (U ("Mantener teclas"));
    holdBtn.setTooltip (U ("Las notas siguen sonando hasta pulsarlas otra vez (ratón, teclado del PC o controlador MIDI)"));
    releaseBtn.setButtonText (U ("Pánico"));
    releaseBtn.setTooltip (U ("Apaga todas las notas y sonidos del instrumento (envía All Notes Off / All Sound Off), suelta las teclas mantenidas y centra las ruedas"));
    gainSlider.setTooltip (U ("Ganancia de salida (doble clic = 0 dB)"));
    mixSlider.setTooltip (U ("Mezcla seco / húmedo (100 % = solo el efecto; doble clic = 100 %)"));
    locateBtn.setButtonText (U ("Localizar…"));
    locateBtn.setTooltip (U ("El plugin guardado en el proyecto ya no está en su sitio: elige dónde está ahora (se conserva su estado)"));
    if (wheels != nullptr) wheels->retranslate();
    bypassBtn.setButtonText (U ("Puentear (bypass)"));
    bypassBtn.setTooltip (U ("El audio pasa sin procesar por el efecto"));
    applyUpdateUi();
    presetBtn.setTooltip (U ("Presets del instrumento cargado (también puedes usar el selector del propio plugin)"));
    prevPresetBtn.setTooltip (U ("Preset anterior"));
    nextPresetBtn.setTooltip (U ("Preset siguiente"));
}

bool S2TEditor::sidebarVisible() const { return Config::get().showSidebar; }

int S2TEditor::keyboardHeight() const
{
    return ! s2t::kFx && Config::get().showKeyboard ? juce::jlimit (70, 130, getWidth() / 12) : 0;
}

void S2TEditor::mouseDown (const juce::MouseEvent&)
{
    if (keyboard->isVisible()) keyboard->grabKeyboardFocus(); // para tocar con el teclado del PC
}

void S2TEditor::showNotice (const juce::String& text)
{
    notice = text;
    noticeUntil = juce::Time::getMillisecondCounter() + 6000;
}

void S2TEditor::paint (juce::Graphics& g)
{
    auto& l = getLookAndFeel();
    g.fillAll (l.findColour (juce::ResizableWindow::backgroundColourId));

    if ((! hasView || detached != nullptr) && ! proc.host.isLoading()) // mientras carga solo se ve el indicador de carga
    {
        g.setColour (l.findColour (juce::Label::textColourId).withAlpha (0.65f));
        g.setFont (juce::FontOptions (18.0f));
        auto area = getLocalBounds().withTrimmedTop (menuH + transportH + stripH).withTrimmedBottom (keyboardHeight());
        if (sidebarVisible()) area.removeFromLeft (sideW);
        g.drawFittedText (detached != nullptr ? U ("Instrumento en ventana separada\n(Ver ▸ Instrumento en ventana separada para volver)")
                                              : U ("Arrastra aquí un plugin .vst3, .dll o .zip\no elígelo en la lista lateral"),
                          area.reduced (20), juce::Justification::centred, 3);
    }
    g.setColour (l.findColour (juce::Label::textColourId).withAlpha (0.7f));
    g.setFont (juce::FontOptions (11.0f));
    if (! gainLabel.isEmpty()) g.drawText (s2t::kFx ? U ("Salida") : U ("Vol."), gainLabel, juce::Justification::centredLeft);
    if (! mixLabel.isEmpty())  g.drawText (U ("Mix"), mixLabel, juce::Justification::centredLeft);
    if (s2t::kFx && ! meterArea.isEmpty())
    {
        auto m = meterArea;
        g.setColour (l.findColour (juce::Label::textColourId).withAlpha (0.7f));
        g.setFont (juce::FontOptions (11.0f));
        for (auto [txt, val] : { std::pair<const char*, float> { "IN", meterIn }, { "OUT", meterOut } })
        {
            auto row = m.removeFromTop (m.getHeight() / (txt[0] == 'I' ? 2 : 1)).reduced (0, 1);
            g.drawText (txt, row.removeFromLeft (28), juce::Justification::centredLeft);
            g.setColour (juce::Colours::black.withAlpha (0.35f)); g.fillRect (row);
            const float db = juce::Decibels::gainToDecibels (val, -60.0f);
            g.setColour (db > -1.0f ? juce::Colour (0xffff6b6b) : s2t::accent());
            g.fillRect (row.withWidth ((int) (row.getWidth() * (db + 60.0f) / 60.0f)));
            g.setColour (l.findColour (juce::Label::textColourId).withAlpha (0.7f));
        }
    }
    if (dragOver)
    {
        g.setColour (s2t::accent());
        g.drawRect (getLocalBounds(), 3);
    }
}

void S2TEditor::resized()
{
    if (! adjusting) lastUserResizeMs = juce::Time::getMillisecondCounter();
    if (auto* win = topWindow())
    {
        const bool full = isMaximised (win);
        if (wasFull && ! full && ! adjusting && hasView && detached == nullptr) // el usuario pasó de maximizada a normal: se adapta al plugin
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<S2TEditor> (this)] { if (safe != nullptr) safe->fitWindow (false); });
        wasFull = full;
    }

    auto r = getLocalBounds();
    {   // fila del menú: a la derecha, ganancia de salida (y mezcla en el FX), que así no ocupan la franja de estado
        auto row = r.removeFromTop (menuH);
        auto place = [&] (juce::Slider& sl, juce::Rectangle<int>& lab, int total, int labW)
        {
            auto a = row.removeFromRight (total);
            lab = a.removeFromLeft (labW);
            sl.setBounds (a.reduced (0, 3));
            row.removeFromRight (10);
        };
        row.removeFromRight (6);
        gainLabel = {}; mixLabel = {};
        place (gainSlider, gainLabel, s2t::kFx ? 150 : 140, s2t::kFx ? 46 : 32);
        if (s2t::kFx) place (mixSlider, mixLabel, 130, 30);
        menuBar.setBounds (row);
    }
    transport->setBounds (r.removeFromTop (transportH));

    const int kbH = keyboardHeight();
    keyboard->setVisible (kbH > 0);
    if (wheels != nullptr) wheels->setVisible (kbH > 0);
    if (kbH > 0)
    {
        auto kb = r.removeFromBottom (kbH); // ancho completo: sin huecos
        if (wheels != nullptr) wheels->setBounds (kb.removeFromLeft (116));
        keyboard->setBounds (kb);
    }

    sidebar->setVisible (sidebarVisible());
    if (sidebarVisible()) sidebar->setBounds (r.removeFromLeft (sideW));

    auto strip = r.removeFromTop (stripH).reduced (10, 0);
    if (locateBtn.isVisible()) { locateBtn.setBounds (strip.removeFromRight (110).reduced (0, 2)); strip.removeFromRight (6); }
    if (s2t::kFx)
    {
        bypassBtn.setBounds (strip.removeFromRight (150));
        meterArea = strip.removeFromRight (110).reduced (0, 5);
        strip.removeFromRight (8);
    }
    else
    {
        releaseBtn.setBounds (strip.removeFromRight (86).reduced (0, 2));
        strip.removeFromRight (6);
        holdBtn.setBounds (strip.removeFromRight (140));
        strip.removeFromRight (6);
    }
    if (updateBtn.isVisible()) { strip.removeFromRight (6); updateBtn.setBounds (strip.removeFromRight (120).reduced (0, 2)); }
    if (progCount > 1)
    {
        strip.removeFromRight (6);
        nextPresetBtn.setBounds (strip.removeFromRight (26).reduced (0, 2));
        presetBtn.setBounds (strip.removeFromRight (juce::jlimit (140, 260, strip.getWidth() / 2)).reduced (0, 2));
        prevPresetBtn.setBounds (strip.removeFromRight (26).reduced (0, 2));
        strip.removeFromRight (6);
    }
    status.setBounds (strip);

    centerArea = r;
    updateLoading();

    if (hasView && detached == nullptr)
    {
        // Si el plugin no se adapta al tamaño: centrado en horizontal y pegado arriba (nunca pisa el teclado).
        if (viewResizable) view.setBounds (r);
        else               view.setBounds (r.getX() + juce::jmax (0, (r.getWidth() - innerW) / 2), r.getY(),
                                           juce::jmin (innerW, r.getWidth()), juce::jmin (innerH, r.getHeight())); // nunca pisa el teclado
    }
}

// «Localizar…»: el proyecto trae un plugin que ya no está donde se guardó. Primero se busca en la lista escaneada por nombre de archivo.
void S2TEditor::updateLocateUi()
{
    const bool missing = proc.isPluginMissing();
    if (missing == missingShown) return;
    missingShown = missing;
    locateBtn.setVisible (missing);
    resized();
}

void S2TEditor::locatePlugin()
{
    const auto missing = proc.getMissingPath();
    if (missing.isEmpty()) return;
    const auto found = Config::get().findByFileName (juce::File (missing).getFileName());
    if (found.isNotEmpty())
    {
        proc.relocate (juce::File (found));
        showNotice (U ("Plugin encontrado en: ") + found);
        return;
    }
    auto start = juce::File (missing).getParentDirectory();
    while (! start.exists() && start != start.getParentDirectory()) start = start.getParentDirectory();
    chooser = std::make_unique<juce::FileChooser> (U ("Localizar el plugin"), start, "*.vst3;*.dll");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectDirectories,
                          [safe = juce::Component::SafePointer<S2TEditor> (this)] (const juce::FileChooser& fc)
    {
        if (safe != nullptr && fc.getResult() != juce::File()) safe->proc.relocate (fc.getResult());
    });
}

// Indicador de carga (instrumentos pesados): barra de progreso en la zona central mientras el proceso externo carga el plugin
void S2TEditor::updateLoading()
{
    const bool on = proc.host.isLoading();
    if (on)
    {
        loadLabel.setText ((s2t::kFx ? U ("Cargando efecto…") : U ("Cargando instrumento…")) + "\n" + proc.host.getLoadingName(), juce::dontSendNotification);
        auto c = centerArea.getCentre();
        loadLabel.setBounds (juce::Rectangle<int> (460, 70).withCentre ({ c.x, c.y - 24 }));
        loadBar.setBounds (juce::Rectangle<int> (320, 14).withCentre ({ c.x, c.y + 28 }));
    }
    if (on == loadingShown) return;
    loadingShown = on;
    repaint(); // oculta / muestra el texto de «Arrastra aquí…»
    loadBar.setVisible (on);
    loadLabel.setVisible (on);
}

// ---------------------------------------------------------------- vista del plugin

void S2TEditor::attachView()
{
    proc.host.showEditor ([safe = juce::Component::SafePointer<S2TEditor> (this)]
                          (void* hwnd, int w, int h, bool resizable, const juce::String& err)
    {
        if (safe == nullptr) return;
        if (hwnd == nullptr)
        {
            safe->hasView = false;
            safe->showNotice (err);
            safe->repaint();
            return;
        }
        safe->innerW = w; safe->innerH = h; safe->viewResizable = resizable;
        safe->hasView = true;
        if (safe->detached != nullptr)
        {
            auto& d = *safe->detached;
            d.view.setSize (w, h);
            d.view.setHWND (hwnd);
            d.setResizable (resizable, false);
            d.setContentComponentSize (w, h);
            d.setVisible (true);
        }
        else
        {
            safe->view.setHWND (hwnd);
            safe->fitWindow();
        }
        safe->repaint();
        if (safe->keyboard->isVisible()) safe->keyboard->grabKeyboardFocus();
    });
}

// ---------------------------------------------------------------- presets del instrumento

void S2TEditor::updatePresetUi()
{
    const bool show = progCount > 1;
    for (auto* b : { &presetBtn, &prevPresetBtn, &nextPresetBtn }) b->setVisible (show);
    if (show)
    {
        const auto nm = juce::isPositiveAndBelow (progCur, progNames.size()) ? progNames[progCur].trim() : juce::String();
        presetBtn.setButtonText (juce::String (progCur + 1) + "/" + juce::String (progCount) + (nm.isNotEmpty() ? "  " + nm : juce::String()));
    }
    if (keyboard != nullptr) resized();
}

void S2TEditor::innerProgramChanged (int current, int count)
{
    progCur = current; progCount = count;
    if (count > 1 && progNames.size() != count)
        proc.host.fetchPrograms ([safe = juce::Component::SafePointer<S2TEditor> (this)] (const juce::StringArray& n, int c)
        {
            if (safe == nullptr) return;
            safe->progNames = n; safe->progCur = c; safe->updatePresetUi();
        });
    updatePresetUi();
}

void S2TEditor::stepPreset (int delta)
{
    if (progCount < 2) return;
    progCur = (progCur + delta + progCount) % progCount;
    proc.host.setProgram (progCur);
    proc.markProjectDirty();
    updatePresetUi();
}

void S2TEditor::showPresetMenu()
{
    proc.host.fetchPrograms ([safe = juce::Component::SafePointer<S2TEditor> (this)] (const juce::StringArray& names, int cur)
    {
        if (safe == nullptr || names.isEmpty()) return;
        safe->progNames = names; safe->progCur = cur; safe->updatePresetUi();
        auto content = std::make_unique<PresetPicker> (safe->proc.host.getPath(), names, cur, [safe] (int index)
        {
            if (safe == nullptr) return;
            safe->progCur = index;
            safe->proc.host.setProgram (index);
            safe->proc.markProjectDirty();
            safe->updatePresetUi();
        });
        juce::CallOutBox::launchAsynchronously (std::move (content), safe->presetBtn.getScreenBounds(), nullptr);
    });
}

void S2TEditor::innerAboutToUnload()
{
    progCount = 0; progNames.clear(); updatePresetUi();
    if (hasView) { view.setHWND (nullptr); if (detached != nullptr) detached->view.setHWND (nullptr); }
    hasView = false;
    repaint();
}

juce::ResizableWindow* S2TEditor::topWindow() const
{
    return proc.wrapperType == juce::AudioProcessor::wrapperType_Standalone ? dynamic_cast<juce::ResizableWindow*> (getTopLevelComponent()) : nullptr;
}

// Adapta la ventana al tamaño del plugin cargado. Standalone: si el plugin es mayor que la pantalla, se maximiza;
// si estaba maximizada y el plugin cabe, vuelve a tamaño normal. En el VST se pide el tamaño al anfitrión.
void S2TEditor::fitWindow (bool allowMaximise)
{
    const int w = juce::jmax (minW, (sidebarVisible() ? sideW : 0) + innerW);
    const int kb = Config::get().showKeyboard ? juce::jlimit (70, 130, w / 12) : 0;
    const int h = juce::jmax (minH + 140, menuH + transportH + stripH + innerH + kb);

    if (auto* win = topWindow())
    {
        const auto area = juce::Desktop::getInstance().getDisplays().getDisplayForRect (win->getScreenBounds())->userBounds.toNearestInt();
        const int extraW = win->getWidth() - getWidth(), extraH = win->getHeight() - getHeight(); // marco y barra de título
        const bool tooBig = w + extraW > area.getWidth() || h + extraH > area.getHeight();
        if (tooBig && allowMaximise)
        {
            if (! isMaximised (win)) win->setFullScreen (true);
            resized();
            return;
        }
        if (tooBig && ! isMaximised (win))
        {
            adjusting = true;
            setSize (juce::jmin (w, area.getWidth() - extraW), juce::jmin (h, area.getHeight() - extraH));
            adjusting = false;
            resized();
            return;
        }
        if (isMaximised (win))
        {
            if (juce::Time::getMillisecondCounter() < Config::get().keepMaxUntilMs) { resized(); return; } // arranque: se respeta la ventana maximizada
            win->setFullScreen (false);
            juce::Timer::callAfterDelay (200, [safe = juce::Component::SafePointer<S2TEditor> (this)] { if (safe != nullptr) safe->fitWindow (false); });
            return;
        }
    }
    adjusting = true;
    setSize (w, h);
    adjusting = false;
    resized();
}

void S2TEditor::applyUpdateUi()
{
    updateBtn.setVisible (gNewVersion.isNotEmpty());
    updateBtn.setButtonText (juce::String::fromUTF8 ("\xe2\xac\x86 v") + gNewVersion);
    updateBtn.setTooltip (U ("Hay una versión nueva de 32to64 en GitHub. Pulsa para abrir la página de descarga."));
    if (keyboard != nullptr) resized(); // (también se llama durante la construcción)
}

void S2TEditor::innerEditorResized (int w, int h)
{
    if (! hasView || (w == innerW && h == innerH)) return;
    if (juce::Time::getMillisecondCounter() - lastUserResizeMs < 600) return; // no pelear con el arrastre del usuario
    if (detached == nullptr && view.getWidth() == w && view.getHeight() == h) return;
    innerW = w; innerH = h;
    if (detached != nullptr) { detached->setContentComponentSize (w, h); return; }
    fitWindow(); // el propio plugin cambió el tamaño de su GUI
}

// ---------------------------------------------------------------- grabación

void S2TEditor::toggleRecording()
{
    auto& r = proc.recorder;
    if (r.isRecording())
    {
        proc.stopRecordingAndFinalize ([safe = juce::Component::SafePointer<S2TEditor> (this)] (const juce::File& f, const juce::String& err)
        {
            if (safe == nullptr) return;
            safe->showNotice (err.isEmpty() ? U ("Grabación guardada: ") + f.getFileName() + U ("  (Grabación ▸ Grabaciones… para reproducir o exportar)")
                                            : err);
        });
        if (Config::get().recMp3) showNotice (U ("Convirtiendo a MP3…"));
        return;
    }
    juce::String err;
    if (! r.startRecording (err)) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "32to64", err);
}

// ---------------------------------------------------------------- menú

juce::StringArray S2TEditor::getMenuBarNames() { return { U ("Archivo"), s2t::kFx ? U ("Efectos") : U ("Instrumentos"), U ("Grabación"), s2t::kFx ? juce::String ("MIDI") : U ("Teclado"), U ("Ver"), U ("Ayuda") }; }

juce::PopupMenu S2TEditor::getMenuForIndex (int index, const juce::String&)
{
    auto& cfg = Config::get();
    auto& rec = proc.recorder;
    juce::PopupMenu m;
    switch (index)
    {
        case 0:
            m.addItem (1, U ("Abrir…"));
            m.addItem (2, U ("Abrir carpeta .vst3 (bundle)…"));
            m.addSeparator();
            m.addItem (3, U ("Quitar plugin cargado…"), proc.host.isLoaded() || proc.host.isDead());
            m.addItem (4, U ("Reiniciar proceso"), proc.host.isDead());
            m.addItem (6, U ("Reiniciar automáticamente si el proceso externo se cae"), true, cfg.autoRestart);
            break;
        case 1:
            m.addItem (10, U ("Carpetas…"));
            m.addItem (11, cfg.isScanning() ? U ("Cancelar escaneo") : U ("Escanear ahora"));
            m.addItem (12, U ("Restaurar eliminados (") + juce::String (cfg.excluded.size()) + ")", cfg.excluded.size() > 0);
            m.addSeparator();
            m.addItem (13, U ("Ocultar duplicados (prefiere 64 bits y VST3)"), true, cfg.hideDuplicates);
            break;
        case 2:
            m.addItem (50, rec.isRecording() ? U ("Detener grabación") : U ("Grabar"));
            m.addItem (51, U ("Reproducir última grabación"));
            m.addItem (52, U ("Grabaciones…"));
            m.addSeparator();
            if (! s2t::kFx) { m.addItem (53, U ("Metrónomo"), true, rec.metroOn.load());
                              m.addItem (54, U ("Cuenta previa de un compás"), true, rec.countIn.load()); }
            break;
        case 3:
            if (! s2t::kFx)
            {
                m.addItem (40, U ("Mostrar teclado"), true, cfg.showKeyboard);
                m.addItem (41, U ("Mantener teclas"), true, proc.getHoldKeys());
                m.addItem (42, U ("Pánico (apagar todas las notas y sonidos)"));
                m.addItem (45, U ("Filtro MIDI: transposición, rango y velocidad…"));
                m.addSeparator();
            }
            m.addItem (44, U ("Controles MIDI (CC)…"), proc.host.isLoaded());
            if (pcKeys != nullptr)
                m.addItem (43, U ("Teclado del PC siempre activo (aunque el foco esté en el plugin)"), true, pcKeys->enabled.load());
            break;
        case 4:
            m.addItem (20, U ("Lista lateral"), true, cfg.showSidebar);
            m.addItem (21, U ("Modo oscuro"), true, cfg.dark);
            {
                juce::PopupMenu lm;
                lm.addItem (60, U ("Automático"), true, cfg.lang == "auto");
                lm.addItem (61, juce::String::fromUTF8 ("Español"), true, cfg.lang == "es");
                lm.addItem (62, "English", true, cfg.lang == "en");
                m.addSubMenu (U ("Idioma") + " / Language", lm);
            }
            m.addItem (22, (s2t::kFx ? U ("Efecto en ventana separada") : U ("Instrumento en ventana separada")), proc.host.isLoaded(), detached != nullptr);
            if (juce::JUCEApplicationBase::isStandaloneApp())
                m.addItem (23, U ("Recordar el último instrumento al abrir"), true, cfg.rememberLast);
            break;
        default:
            m.addItem (30, (s2t::kFx ? U ("Ayuda y acerca de 32to64 FX…") : U ("Ayuda y acerca de 32to64…")));
            m.addItem (31, U ("Ver carpeta de configuración"));
            m.addSeparator();
            m.addItem (32, U ("Buscar actualizaciones automáticamente (GitHub, 1 vez al día)"), true, cfg.checkUpdates);
            m.addItem (33, U ("Buscar actualizaciones ahora"));
            break;
    }
    return m;
}

void S2TEditor::menuItemSelected (int id, int)
{
    auto& cfg = Config::get();
    switch (id)
    {
        case 1:  chooseFile (false); break;
        case 2:  chooseFile (true);  break;
        case 3:  askUnload(); break;
        case 4:  proc.restartAfterFailure(); break;
        case 6:  cfg.autoRestart = ! cfg.autoRestart; cfg.save(); break;
        case 10: s2t::showFoldersDialog (this); break;
        case 11: if (cfg.isScanning()) cfg.cancelScan(); else cfg.startScan(); break;
        case 12: cfg.restoreExcluded(); break;
        case 13: cfg.hideDuplicates = ! cfg.hideDuplicates; cfg.save(); cfg.sendChangeMessage(); break;
        case 20: cfg.showSidebar = ! cfg.showSidebar; cfg.save(); cfg.sendChangeMessage(); break;
        case 21: cfg.dark = ! cfg.dark; cfg.save(); cfg.sendChangeMessage(); break;
        case 22: toggleDetach(); break;
        case 23: cfg.rememberLast = ! cfg.rememberLast; cfg.save(); break;
        case 60: case 61: case 62:
            cfg.lang = id == 60 ? "auto" : id == 61 ? "es" : "en";
            cfg.save(); cfg.sendChangeMessage(); break;
        case 44: if (midiDialog == nullptr) midiDialog = s2t::showMidiMapDialog (this, proc); break;
        case 32: cfg.checkUpdates = ! cfg.checkUpdates; cfg.save(); break;
        case 33:
            showNotice (U ("Buscando actualizaciones…"));
            s2t::checkForUpdates ([safe = juce::Component::SafePointer<S2TEditor> (this)] (bool ok, const juce::String& v, const juce::String& url)
            {
                if (v.isNotEmpty()) { gNewVersion = v; gNewUrl = url; }
                if (safe == nullptr) return;
                safe->applyUpdateUi();
                safe->showNotice (! ok ? U ("No se pudo consultar GitHub (¿sin conexión?).")
                                  : v.isNotEmpty() ? U ("Hay una versión nueva: ") + v
                                                   : U ("Ya tienes la última versión (") + s2t::kVersion + ")");
            });
            break;
        case 43: if (pcKeys != nullptr) pcKeys->enabled = ! pcKeys->enabled.load(); break;
        case 30: s2t::showHelpDialog (this); break;
        case 31: cfg.dir().startAsProcess(); break;
        case 40: cfg.showKeyboard = ! cfg.showKeyboard; cfg.save(); cfg.sendChangeMessage(); break;
        case 41: proc.setHoldKeys (! proc.getHoldKeys()); holdBtn.setToggleState (proc.getHoldKeys(), juce::dontSendNotification); break;
        case 42: proc.panic(); if (wheels != nullptr) wheels->sync(); break;
        case 45: if (filterDialog == nullptr) filterDialog = s2t::showMidiFilterDialog (this, proc); break;
        case 50: toggleRecording(); break;
        case 51: transport->playBtn.triggerClick(); break;
        case 52: if (recDialog == nullptr) recDialog = s2t::showRecordingsDialog (this, proc); break;
        case 53: proc.recorder.metroOn = ! proc.recorder.metroOn.load(); transport->syncFromProcessor(); break;
        case 54: proc.recorder.countIn = ! proc.recorder.countIn.load(); transport->syncFromProcessor(); break;
        default: break;
    }
}

void S2TEditor::toggleDetach()
{
    if (! proc.host.isLoaded()) { showNotice (U ("Carga primero un instrumento.")); return; }
    if (hasView) { view.setHWND (nullptr); if (detached != nullptr) detached->view.setHWND (nullptr); }
    hasView = false;
    if (detached != nullptr)
        detached.reset();
    else
    {
        detached = std::make_unique<DetachedWindow> (proc.host.getName(), laf.findColour (juce::ResizableWindow::backgroundColourId),
                                                     [safe = juce::Component::SafePointer<S2TEditor> (this)] { if (safe != nullptr) safe->toggleDetach(); });
        detached->centreWithSize (innerW > 0 ? innerW : 800, innerH > 0 ? innerH : 600);
    }
    resized();
    repaint();
    attachView(); // el proceso externo recrea el editor y lo incrustamos en el nuevo destino
}

void S2TEditor::askUnload()
{
    const auto name = proc.host.getName();
    s2t::confirmAsync (this, U ("Quitar plugin"),
                       U ("¿Quitar el plugin cargado") + (name.isNotEmpty() ? U (" «") + name + U ("»") : juce::String())
                           + U ("?\n\nSe descarga del proceso externo; el archivo no se toca."),
                       U ("Quitar"),
                       [safe = juce::Component::SafePointer<S2TEditor> (this)] { if (safe != nullptr) safe->proc.unloadPlugin(); });
}

void S2TEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    auto& cfg = Config::get();
    laf.setDark (cfg.dark);
    if (cfg.english() != wasEnglish) // cambio de idioma: se reconstruyen los paneles con texto
    {
        wasEnglish = cfg.english();
        retranslate();
        const bool standalone = proc.wrapperType == juce::AudioProcessor::wrapperType_Standalone;
        transport = std::make_unique<TransportBar> (*this, proc, standalone);
        addAndMakeVisible (*transport);
        sidebar = std::make_unique<PluginListPanel>();
        sidebar->onOpen = [this] (const juce::File& f) { openFile (f); };
        addAndMakeVisible (*sidebar);
    }
    sendLookAndFeelChange();
    menuItemsChanged();
    if (hasView) fitWindow(); else resized();
    repaint();
}

void S2TEditor::timerCallback()
{
    transport->refresh();
    updateLoading();
    if (keyboard->isVisible()) keyboard->repaint(); // notas mantenidas
    if (s2t::kFx) { // medidores: el procesador guarda el pico, aquí se lee y se baja
        meterIn = juce::jmax (meterIn * 0.85f, proc.inPeak.exchange (0.0f));
        meterOut = juce::jmax (meterOut * 0.85f, proc.outPeak.exchange (0.0f));
        repaint (meterArea.expanded (2)); }

    if (++tick % 7 != 0) return; // ~400 ms
    const bool noticeActive = juce::Time::getMillisecondCounter() < noticeUntil;
    status.setText (noticeActive ? notice : proc.getStatus(), juce::dontSendNotification);
    status.setColour (juce::Label::textColourId,
                      noticeActive ? s2t::accent()
                                   : (proc.statusIsError() ? juce::Colour (0xffff6b6b) : getLookAndFeel().findColour (juce::Label::textColourId)));
    holdBtn.setToggleState (proc.getHoldKeys(), juce::dontSendNotification);
    transport->syncFromProcessor();
    if (! gainSlider.isMouseButtonDown()) gainSlider.setValue (juce::Decibels::gainToDecibels (proc.outGain.load(), -24.0f), juce::dontSendNotification);
    if (s2t::kFx)
    {
        if (! mixSlider.isMouseButtonDown()) mixSlider.setValue (100.0 * proc.mix.load(), juce::dontSendNotification);
        bypassBtn.setToggleState (proc.bypass.load(), juce::dontSendNotification);
    }
    if (wheels != nullptr && wheels->isVisible()) wheels->sync();
    updateLocateUi();
}

// ---------------------------------------------------------------- abrir / soltar

void S2TEditor::chooseFile (bool folder)
{
    auto start = juce::File ("C:\\Program Files\\Common Files\\VST3");
    if (! Config::get().folders.isEmpty()) start = juce::File (Config::get().folders[0]);

    chooser = std::make_unique<juce::FileChooser> (U ("Abrir plugin"), start, folder ? "*.vst3" : "*.vst3;*.dll;*.zip");
    const auto fcFlags = juce::FileBrowserComponent::openMode
                         | (folder ? juce::FileBrowserComponent::canSelectDirectories
                                   : juce::FileBrowserComponent::canSelectFiles);
    chooser->launchAsync (fcFlags, [safe = juce::Component::SafePointer<S2TEditor> (this)] (const juce::FileChooser& fc)
    {
        const auto f = fc.getResult();
        if (safe != nullptr && f != juce::File()) safe->openFile (f);
    });
}

static bool openInEditor (juce::Component* c, const juce::File& f) // busca el editor dentro de la ventana standalone
{
    if (auto* e = dynamic_cast<S2TEditor*> (c)) { e->openFile (f); return true; }
    for (auto* k : c->getChildren()) if (openInEditor (k, f)) return true;
    return false;
}
void s2tOpenInEditor (void* root, const char* utf8Path) { openInEditor (static_cast<juce::Component*> (root), juce::File (juce::CharPointer_UTF8 (utf8Path))); }

void S2TEditor::openFile (const juce::File& f)
{
    if (f.hasFileExtension ("zip")) { openZip (f); return; }
    proc.loadPlugin (f, [] (const juce::String& err)
    {
        if (err.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "32to64", err);
    });
}

// Un .zip con un VST dentro: se descomprime en %LOCALAPPDATA%\DSK\32to64\unzipped\<nombre> y se abre el plugin que contenga.
void S2TEditor::openZip (const juce::File& zip)
{
    showNotice (U ("Descomprimiendo…"));
    const auto dest = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                          .getChildFile ("DSK/32to64/unzipped").getChildFile (zip.getFileNameWithoutExtension());
    juce::Thread::launch ([safe = juce::Component::SafePointer<S2TEditor> (this), zip, dest]
    {
        juce::String error;
        const auto found = s2t::unzipPlugins (zip, dest, error);
        juce::MessageManager::callAsync ([safe, found, error]
        {
            if (safe == nullptr) return;
            safe->showNotice ({});
            if (error.isNotEmpty())
            {
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "32to64", error);
                return;
            }
            if (found.size() == 1) { safe->openFile (found[0]); return; }
            juce::PopupMenu m;
            m.addSectionHeader (U ("El ZIP contiene varios plugins:"));
            for (int i = 0; i < found.size(); ++i) m.addItem (i + 1, found[i].getFileName());
            m.showMenuAsync ({}, [safe, found] (int r)
            {
                if (safe != nullptr && r > 0) safe->openFile (found[r - 1]);
            });
        });
    });
}

static bool isPluginFile (const juce::String& path)
{
    const juce::File f (path);
    return f.hasFileExtension ("vst3") || f.hasFileExtension ("dll") || f.hasFileExtension ("zip");
}

bool S2TEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files) if (isPluginFile (f)) return true;
    return false;
}

void S2TEditor::filesDropped (const juce::StringArray& files, int, int)
{
    dragOver = false;
    repaint();
    for (auto& f : files)
        if (isPluginFile (f)) { openFile (juce::File (f)); return; }
}
