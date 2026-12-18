#include "Lang.h"
#include "Dialogs.h"
#include "Config.h"
#include <BinaryData.h>

namespace s2t
{
static juce::String U (const char* s) { return s2t::tr (s); }

void confirmAsync (juce::Component* assoc, const juce::String& title, const juce::String& message,
                   const juce::String& okText, std::function<void()> onOk)
{
    juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                      .withIconType (juce::MessageBoxIconType::QuestionIcon)
                                      .withTitle (title)
                                      .withMessage (message)
                                      .withButton (okText, 1)
                                      .withButton (U ("Cancelar"), 0)
                                      .withAssociatedComponent (assoc),
                                  [onOk] (int r) { if (r == 1 && onOk) onOk(); });
}

static void launch (juce::Component* content, const juce::String& title, juce::Component* around, bool resizable)
{
    juce::DialogWindow::LaunchOptions o;
    o.dialogTitle = title;
    o.content.setOwned (content);
    o.componentToCentreAround = around;
    o.dialogBackgroundColour = content->getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId);
    o.resizable = resizable;
    o.useNativeTitleBar = true;
    o.launchAsync();
}

// ================================================================ Carpetas

class FoldersContent : public juce::Component, private juce::ListBoxModel, private juce::ChangeListener
{
public:
    FoldersContent() : laf (Config::get().dark)
    {
        setLookAndFeel (&laf);
        auto& cfg = Config::get();

        addAndMakeVisible (info);
        info.setText (U ("Carpetas donde buscar plugins. El escaneo solo se hace al pulsar «Escanear ahora»."),
                      juce::dontSendNotification);
        info.setJustificationType (juce::Justification::topLeft);
        info.setMinimumHorizontalScale (1.0f);

        addAndMakeVisible (list);
        list.setModel (this);
        list.setRowHeight (24);

        addAndMakeVisible (addBtn);     addBtn.setButtonText (U ("Añadir carpeta…"));
        addAndMakeVisible (removeBtn);  removeBtn.setButtonText (U ("Quitar seleccionada"));
        addAndMakeVisible (scanBtn);
        addAndMakeVisible (restoreBtn);
        addAndMakeVisible (closeBtn);   closeBtn.setButtonText (U ("Cerrar"));
        addAndMakeVisible (status);
        status.setColour (juce::Label::textColourId, accent());

        addBtn.onClick = [this] { addFolder(); };
        removeBtn.onClick = [this] { askRemove(); };
        scanBtn.onClick = [] { auto& c = Config::get(); if (c.isScanning()) c.cancelScan(); else c.startScan(); };
        restoreBtn.onClick = [] { Config::get().restoreExcluded(); };
        closeBtn.onClick = [this]
        {
            if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->closeButtonPressed();
        };

        cfg.addChangeListener (this);
        refresh();
        setSize (560, 380);
    }

    ~FoldersContent() override
    {
        Config::get().removeChangeListener (this);
        setLookAndFeel (nullptr);
    }

    void paint (juce::Graphics& g) override { g.fillAll (findColour (juce::ResizableWindow::backgroundColourId)); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        info.setBounds (r.removeFromTop (34));
        auto bottom = r.removeFromBottom (30);
        closeBtn.setBounds (bottom.removeFromRight (90));
        status.setBounds (bottom.reduced (4, 0));
        r.removeFromBottom (8);
        auto side = r.removeFromRight (170);
        r.removeFromRight (8);
        list.setBounds (r);
        addBtn.setBounds (side.removeFromTop (28));      side.removeFromTop (6);
        removeBtn.setBounds (side.removeFromTop (28));   side.removeFromTop (18);
        scanBtn.setBounds (side.removeFromTop (28));     side.removeFromTop (6);
        restoreBtn.setBounds (side.removeFromTop (28));
    }

private:
    int getNumRows() override { return Config::get().folders.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        auto& cfg = Config::get();
        if (! juce::isPositiveAndBelow (row, cfg.folders.size())) return;
        if (selected) g.fillAll (accent().withAlpha (0.35f));
        const juce::File f (cfg.folders[row]);
        g.setColour (findColour (juce::Label::textColourId).withAlpha (f.isDirectory() ? 1.0f : 0.45f));
        g.setFont (14.0f);
        g.drawText (cfg.folders[row] + (f.isDirectory() ? "" : U ("   (no existe)")), 8, 0, w - 12, h,
                    juce::Justification::centredLeft, true);
    }

    void deleteKeyPressed (int) override { askRemove(); }

    void addFolder()
    {
        chooser = std::make_unique<juce::FileChooser> (U ("Elegir carpeta de plugins"), juce::File ("C:\\Program Files"));
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [safe = juce::Component::SafePointer<FoldersContent> (this)] (const juce::FileChooser& fc)
                              {
                                  const auto d = fc.getResult();
                                  if (safe == nullptr || d == juce::File()) return;
                                  auto& cfg = Config::get();
                                  cfg.folders.addIfNotAlreadyThere (d.getFullPathName());
                                  cfg.save();
                                  cfg.sendChangeMessage();
                              });
    }

    void askRemove()
    {
        const int row = list.getSelectedRow();
        auto& cfg = Config::get();
        if (! juce::isPositiveAndBelow (row, cfg.folders.size())) return;
        const auto path = cfg.folders[row];
        confirmAsync (this, U ("Quitar carpeta"),
                      U ("¿Quitar esta carpeta de la lista de búsqueda?\n\n") + path + U ("\n\n(No se borra nada del disco.)"),
                      U ("Quitar"),
                      [path]
                      {
                          auto& c = Config::get();
                          c.folders.removeString (path);
                          c.save();
                          c.sendChangeMessage();
                      });
    }

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }

    void refresh()
    {
        auto& cfg = Config::get();
        list.updateContent();
        list.repaint();
        scanBtn.setButtonText (cfg.isScanning() ? U ("Cancelar escaneo") : U ("Escanear ahora"));
        restoreBtn.setButtonText (U ("Restaurar eliminados (") + juce::String (cfg.excluded.size()) + ")");
        restoreBtn.setEnabled (cfg.excluded.size() > 0);
        status.setText (cfg.getScanStatus(), juce::dontSendNotification);
    }

    S2TLookAndFeel laf;
    juce::Label info, status;
    juce::ListBox list;
    juce::TextButton addBtn, removeBtn, scanBtn, restoreBtn, closeBtn;
    std::unique_ptr<juce::FileChooser> chooser;
};

void showFoldersDialog (juce::Component* around)
{
    launch (new FoldersContent(), U ("Carpetas de plugins"), around, false);
}

// ================================================================ Ayuda / Acerca de


// ================================================================ Manual (formato rico, bilingüe)

// Texto del manual en los dos idiomas: se elige según el idioma activo.
static juce::String L (const char* es, const char* en) { return juce::String::fromUTF8 (Config::get().english() ? en : es); }

class ManualView : public juce::Component
{
public:
    ManualView()
    {
        h ("Qué es", "What is it");
        p ("32to64 es un plugin VST3 (y una aplicación independiente) que carga instrumentos VST de 32 y de 64 bits dentro de cualquier DAW de 64 bits. "
           "Cada instrumento se ejecuta en un proceso externo, así que si el plugin se cuelga, tu DAW sigue vivo.",
           "32to64 is a VST3 plugin (and a standalone app) that loads 32-bit and 64-bit VST instruments inside any 64-bit DAW. "
           "Each instrument runs in an external process, so if a plugin hangs, your DAW stays alive.");

        h ("Primeros pasos", "Getting started");
        b ("Archivo ▸ Abrir… o arrastra un .vst3, .dll o .zip (con un VST dentro) sobre la ventana.", "File ▸ Open… or drag a .vst3, .dll or .zip (with a VST inside) onto the window.");
        b ("Instrumentos ▸ Carpetas… para indicar dónde buscar y pulsa «Escanear». El escaneo solo ocurre cuando tú lo pides.",
           "Instruments ▸ Folders… to choose where to look, then press “Scan”. Scanning only happens when you ask for it.");
        b ("Lista lateral: escribe para filtrar y haz doble clic (o Intro) para cargar. Tecla Supr o clic derecho para quitar de la lista (pide confirmación; no se borra ningún archivo).",
           "Side list: type to filter and double-click (or Enter) to load. Del key or right-click removes it from the list (asks first; no file is deleted).");
        b ("Instrumentos ▸ Restaurar eliminados devuelve a la lista lo que quitaste.", "Instruments ▸ Restore removed brings back what you removed.");

        h ("Tocar", "Playing");
        b ("Teclado en pantalla: se ajusta al ancho de la ventana. Clic o arrastra para tocar.", "On-screen keyboard: it fits the window width. Click or drag to play.");
        b ("Teclado del PC (standalone): A W S E D F T G Y H U J K O L P tocan notas; Z y X bajan y suben de octava. Funciona aunque el foco esté en el plugin o en su ventana separada.",
           "PC keyboard (standalone): A W S E D F T G Y H U J K O L P play notes; Z and X shift the octave. It works even when the plugin or its detached window has focus.");
        b ("Controlador MIDI (standalone): todas las entradas MIDI se abren solas.", "MIDI controller (standalone): all MIDI inputs are opened automatically.");
        b ("«Mantener teclas»: las notas siguen sonando hasta pulsarlas otra vez (ratón, teclado del PC o MIDI). «Soltar todo» las apaga.",
           "“Hold keys”: notes keep sounding until pressed again (mouse, PC keyboard or MIDI). “Release all” stops them.");

        h ("Grabar y metrónomo", "Recording and metronome");
        b ("● Grabar graba SOLO el sonido del instrumento, en WAV de 24 bits o MP3. El metrónomo nunca entra en la grabación.",
           "● Record captures ONLY the instrument sound, as 24-bit WAV or MP3. The metronome never enters the recording.");
        b ("«Grabaciones…» abre la lista de tomas: reproducir, exportar a WAV o MP3, abrir la carpeta o eliminar (con confirmación).",
           "“Recordings…” opens the list of takes: play, export to WAV or MP3, open the folder or delete (with confirmation).");
        b ("Metrónomo: activa, ajusta el tempo y el compás, el volumen y la cuenta previa de un compás. En el plugin puede seguir el tempo del DAW.",
           "Metronome: switch it on, set tempo, time signature, volume and a one-bar count-in. In the plugin it can follow the DAW tempo.");

        h ("Ventana del instrumento", "Instrument window");
        b ("Si la interfaz del instrumento no se puede redimensionar, se muestra centrada arriba, sin tapar el teclado.",
           "If the instrument's interface cannot be resized it is shown centred at the top, never covering the keyboard.");
        b ("Ver ▸ Instrumento en ventana separada saca su interfaz a su propia ventana; ciérrala para volver.",
           "View ▸ Instrument in separate window moves its interface to its own window; close it to go back.");

        h ("32 y 64 bits", "32 and 64 bit");
        b ("La arquitectura se lee de la cabecera del archivo: los de 64 bits van a 32to64Host64.exe y los de 32 bits a 32to64Host32.exe.",
           "The architecture is read from the file header: 64-bit plugins go to 32to64Host64.exe and 32-bit ones to 32to64Host32.exe.");
        b ("Si el proceso externo falla, la salida queda en silencio y aparece un aviso. Archivo ▸ Reiniciar proceso lo recupera con el último estado.",
           "If the external process fails, the output goes silent and a warning appears. File ▸ Restart process recovers it with the last state.");
        b ("El plugin y su estado se guardan en el proyecto del DAW, y la latencia se informa al DAW.",
           "The plugin and its state are saved in the DAW project, and latency is reported to the DAW.");
        b ("Portable: los procesos externos van dentro del propio archivo y se extraen solos si no se encuentran.",
           "Portable: the external processes are embedded in the file itself and extract themselves if they are not found.");
        b ("VST2 (.dll) de 32 y 64 bits: se cargan con un alojamiento propio, sin SDK de Steinberg (solo instrumentos).", "VST2 (.dll), 32 and 64 bit: loaded with an own host, no Steinberg SDK (instruments only).");

        h ("Idioma y apariencia", "Language and appearance");
        b ("Ver ▸ Idioma: automático (según el sistema), español o English. Ver ▸ Modo oscuro cambia el tema.",
           "View ▸ Language: automatic (follows the system), Español or English. View ▸ Dark mode switches the theme.");

        h ("Licencia", "License");
        p ("Basado en JUCE (AGPLv3 / licencia comercial).", "Based on JUCE (AGPLv3 / commercial license).");
    }

    int heightFor (int w)
    {
        width = w;
        layout();
        return totalH;
    }

    void paint (juce::Graphics& g) override
    {
        const auto fg = findColour (juce::Label::textColourId);
        for (auto& bl : blocks)
        {
            if (bl.kind == 'h')
            {
                g.setColour (accent());
                g.fillRoundedRectangle (14.0f, (float) bl.y + 3, 4.0f, (float) bl.h - 8, 2.0f);
            }
            else if (bl.kind == 'b')
            {
                g.setColour (accent());
                g.fillEllipse (22.0f, (float) bl.y + 8, 6.0f, 6.0f);
            }
            g.setColour (fg);
            const int left = bl.kind == 'h' ? 28 : (bl.kind == 'b' ? 36 : 22);
            bl.layout.draw (g, juce::Rectangle<float> ((float) left, (float) bl.y, (float) (width - left - 18), (float) bl.h));
        }
    }

    void lookAndFeelChanged() override { layout(); repaint(); }

private:
    struct Block { char kind; const char* es; const char* en; juce::TextLayout layout; int y = 0, h = 0; };
    void h (const char* es, const char* en) { blocks.push_back ({ 'h', es, en, {}, 0, 0 }); }
    void p (const char* es, const char* en) { blocks.push_back ({ 'p', es, en, {}, 0, 0 }); }
    void b (const char* es, const char* en) { blocks.push_back ({ 'b', es, en, {}, 0, 0 }); }

    void layout()
    {
        const auto fg = findColour (juce::Label::textColourId);
        int y = 8;
        for (auto& bl : blocks)
        {
            juce::AttributedString as;
            const bool head = bl.kind == 'h';
            as.append (L (bl.es, bl.en),
                       juce::FontOptions (head ? 18.0f : 14.0f, head ? juce::Font::bold : juce::Font::plain),
                       head ? accent() : fg);
            as.setLineSpacing (2.0f);
            const int left = head ? 28 : (bl.kind == 'b' ? 36 : 22), right = 18;
            const int tw = juce::jmax (50, width - left - right);
            bl.layout = {};
            bl.layout.createLayout (as, (float) tw);
            const int th = (int) std::ceil (bl.layout.getHeight());
            y += head ? 14 : 2;
            bl.y = y;
            bl.h = th + 4;
            y += bl.h + (head ? 4 : 2);
        }
        totalH = y + 12;
    }

    std::vector<Block> blocks;
    int width = 600, totalH = 100;
};

class HelpContent : public juce::Component
{
public:
    HelpContent() : laf (Config::get().dark)
    {
        setLookAndFeel (&laf);
        icon = juce::ImageFileFormat::loadFrom (BinaryData::icon_png, BinaryData::icon_pngSize);

        addAndMakeVisible (view);
    view.setViewedComponent (&manual, false);
    view.setScrollBarsShown (true, false);

    addAndMakeVisible (cfgPath);
        cfgPath.setText (U ("Carpeta de configuración: ") + Config::get().dir().getFullPathName(), juce::dontSendNotification);
        cfgPath.setMinimumHorizontalScale (0.7f);

        addAndMakeVisible (openCfg);
        openCfg.setButtonText (U ("Ver carpeta de configuración"));
        openCfg.onClick = [] { Config::get().dir().startAsProcess(); };

        addAndMakeVisible (closeBtn);
        closeBtn.setButtonText (U ("Cerrar"));
        closeBtn.onClick = [this]
        {
            if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->closeButtonPressed();
        };
        setSize (680, 660);
    }

    ~HelpContent() override { setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (findColour (juce::ResizableWindow::backgroundColourId));
        if (icon.isValid()) g.drawImageWithin (icon, 20, 16, 64, 64, juce::RectanglePlacement::centred, false);

        const auto fg = findColour (juce::TextButton::textColourOffId);
        g.setColour (fg);
        g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
        g.drawText (kAppName, 96, 16, getWidth() - 110, 30, juce::Justification::centredLeft);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (U ("Versión ") + kVersion + U ("  ·  Plugin VST3 + standalone para Windows"), 96, 46, getWidth() - 110, 18, juce::Justification::centredLeft);
        g.setColour (accent());
        g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        g.drawText (kCompany, 96, 64, getWidth() - 110, 20, juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (16);
        r.removeFromTop (74);
        auto bottom = r.removeFromBottom (30);
        closeBtn.setBounds (bottom.removeFromRight (90));
        openCfg.setBounds (bottom.removeFromLeft (210));
        r.removeFromBottom (6);
        cfgPath.setBounds (r.removeFromBottom (20));
        r.removeFromBottom (6);
        view.setBounds (r);
        manual.setSize (juce::jmax (100, view.getMaximumVisibleWidth()), manual.heightFor (juce::jmax (100, view.getMaximumVisibleWidth())));
    }

private:
    S2TLookAndFeel laf;
    juce::Image icon;
    juce::Viewport view;
    ManualView manual;
    juce::Label cfgPath;
    juce::TextButton openCfg, closeBtn;
};

void showHelpDialog (juce::Component* around)
{
    launch (new HelpContent(), U ("Ayuda y acerca de 32to64"), around, true);
}
} // namespace s2t
