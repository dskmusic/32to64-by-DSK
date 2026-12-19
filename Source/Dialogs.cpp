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
static juce::String L (const char* es, const char* en)
{
    auto t = juce::String::fromUTF8 (Config::get().english() ? en : es);
    if (kFx) // las secciones comunes del manual se escribieron para el instrumento: en el plugin de efectos se adaptan las palabras
        for (auto [a, b] : { std::pair<const char*, const char*> { "Teclado ▸ Controles", "MIDI ▸ Controles" }, { "Keyboard ▸ MIDI", "MIDI ▸ MIDI" },
                             { "Instrumentos ▸", "Efectos ▸" }, { "Instruments ▸", "Effects ▸" }, { "Instrumento", "Efecto" }, { "instrumento", "efecto" },
                             { "Instrument", "Effect" }, { "instrument", "effect" } })
            t = t.replace (juce::String::fromUTF8 (a), juce::String::fromUTF8 (b));
    return t;
}

class ManualView : public juce::Component
{
public:
    ManualView()
    {
        if (kFx)
        {
            h ("Qué es", "What is it");
            p ("32to64 FX by DSK es un plugin VST3 de efectos que carga efectos VST de 32 y de 64 bits dentro de cualquier DAW de 64 bits: lo insertas en una pista y el audio de la pista pasa por el efecto elegido. "
               "El efecto se ejecuta en un proceso externo, así que si se cuelga, tu DAW sigue vivo (la pista sigue sonando sin procesar).",
               "32to64 FX by DSK is a VST3 effect plugin that loads 32-bit and 64-bit VST effects inside any 64-bit DAW: insert it on a track and the track's audio goes through the chosen effect. "
               "The effect runs in an external process, so if it hangs, your DAW stays alive (the track keeps playing unprocessed).");

            h ("Primeros pasos", "Getting started");
            b ("Inserta «32to64 FX by DSK» como efecto en una pista de tu DAW. Archivo ▸ Abrir… o arrastra un .vst3, .dll o .zip (con un efecto VST dentro) sobre la ventana.",
               "Insert “32to64 FX by DSK” as an effect on a DAW track. File ▸ Open… or drag a .vst3, .dll or .zip (with a VST effect inside) onto the window.");
            b ("Efectos ▸ Carpetas… para indicar dónde buscar y pulsa «Escanear». El escaneo solo ocurre cuando tú lo pides. Esta lista es independiente de la de 32to64 y muestra solo efectos.",
               "Effects ▸ Folders… to choose where to look, then press “Scan”. Scanning only happens when you ask for it. This list is separate from the one in 32to64 and shows effects only.");
            b ("Lista lateral: escribe para filtrar y haz doble clic (o Intro) para cargar. Tecla Supr o clic derecho para quitar de la lista (pide confirmación; no se borra ningún archivo).",
               "Side list: type to filter and double-click (or Enter) to load. Del key or right-click removes it from the list (asks first; no file is deleted).");
            b ("Efectos ▸ Restaurar eliminados devuelve a la lista lo que quitaste.", "Effects ▸ Restore removed brings back what you removed.");

            h ("Procesar audio", "Processing audio");
            b ("La entrada y la salida son estéreo (o mono, si la pista lo es). Los efectos mono reciben la mezcla de L y R; si la pista es mono se duplica en los efectos estéreo.",
               "Input and output are stereo (or mono, if the track is). Mono effects receive the L+R mix; a mono track is duplicated for stereo effects.");
            b ("Puentear (bypass): el audio pasa sin procesar. Los medidores IN / OUT de la franja superior muestran el nivel de entrada y de salida (rojo = cerca de 0 dB).",
               "Bypass: the audio passes unprocessed. The IN / OUT meters in the top strip show input and output level (red = near 0 dB).");
            b ("Mix: mezcla seco / húmedo (100 % = solo el efecto). La señal seca va alineada con la latencia del efecto. Salida: ganancia de salida de −24 a +12 dB. Doble clic en el mando = valor por defecto. Se guardan con el proyecto.",
               "Mix: dry / wet blend (100 % = effect only). The dry signal is aligned with the effect's latency. Output: output gain from −24 to +12 dB. Double-click a knob = default value. Both are saved with the project.");
            b ("La latencia del efecto se informa al DAW para que la compense, y las colas (reverbs, ecos) no se cortan cuando la pista queda en silencio.",
               "The effect's latency is reported to the DAW so it can compensate it, and tails (reverbs, echoes) are not cut when the track goes silent.");
            b ("Si el efecto no se carga o su proceso externo falla, la pista sigue sonando sin procesar (nunca se queda muda).",
               "If the effect does not load or its external process fails, the track keeps playing unprocessed (it never goes mute).");
            b ("Algunos efectos reciben también las notas MIDI de la pista (afinadores, generadores de acordes…). No hay entrada sidechain en esta versión.",
               "Some effects also receive the track's MIDI notes (pitch correctors, chord tools…). There is no sidechain input in this version.");
        }
        else
        {
        h ("Qué es", "What is it");
        p ("32to64 es un plugin VST3 (y una aplicación independiente) que carga instrumentos VST de 32 y de 64 bits dentro de cualquier DAW de 64 bits. "
           "Cada instrumento se ejecuta en un proceso externo, así que si el plugin se cuelga, tu DAW sigue vivo. "
           "Para los efectos hay un plugin aparte: «32to64 FX by DSK».",
           "32to64 is a VST3 plugin (and a standalone app) that loads 32-bit and 64-bit VST instruments inside any 64-bit DAW. "
           "Each instrument runs in an external process, so if a plugin hangs, your DAW stays alive. "
           "For effects there is a separate plugin, “32to64 FX by DSK”.");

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
        b ("«Mantener teclas»: las notas siguen sonando hasta pulsarlas otra vez (ratón, teclado del PC o MIDI).",
           "“Hold keys”: notes keep sounding until pressed again (mouse, PC keyboard or MIDI).");
        b ("«Pánico» (botón de la franja superior o Teclado ▸ Pánico): apaga todas las notas y sonidos del instrumento (All Notes Off + All Sound Off en los 16 canales), suelta las teclas mantenidas y centra las ruedas. Úsalo si una nota se queda pegada.",
           "“Panic” (button in the top strip or Keyboard ▸ Panic): silences every note and sound of the instrument (All Notes Off + All Sound Off on all 16 channels), releases held keys and centres the wheels. Use it if a note gets stuck.");
        b ("A la izquierda del teclado hay rueda de pitch (vuelve sola al centro), rueda de modulación y pedal de sustain, para tocar con expresión sin controlador. Doble clic en una rueda la centra.",
           "To the left of the keyboard there are a pitch wheel (it returns to centre by itself), a modulation wheel and a sustain pedal, to play expressively without a controller. Double-click a wheel to centre it.");
        b ("Teclado ▸ Filtro MIDI…: transposición (±24 semitonos), rango de teclas (las notas fuera del rango se descartan) y curva de velocidad (lineal, suave, dura o fija en 100). Se guarda con el proyecto. Útil para instrumentos antiguos con un rango raro o que responden demasiado flojo o fuerte.",
           "Keyboard ▸ MIDI filter…: transpose (±24 semitones), key range (notes outside it are discarded) and velocity curve (linear, soft, hard or fixed at 100). It is saved with the project. Handy for old instruments with an odd range or that respond too softly or too hard.");
        b ("Vol. (franja superior): ganancia de salida del instrumento de −24 a +12 dB (doble clic = 0 dB). Se graba y se guarda con el proyecto.",
           "Vol. (top strip): the instrument's output gain from −24 to +12 dB (double-click = 0 dB). It is recorded and saved with the project.");
        }

        h ("Presets", "Presets");
        b ("Si el instrumento tiene presets, aparece un selector (◀ nombre ▶) junto a la franja de estado. Funciona aunque el plugin no traiga su propio selector.",
           "If the instrument has presets, a selector (◀ name ▶) appears next to the status strip. It works even if the plugin has no selector of its own.");
        b ("El desplegable de presets tiene buscador: escribe parte del nombre y elige (Intro elige el primero). La estrella ★ marca favoritos por plugin; «Solo favoritos» filtra la lista.",
           "The preset drop-down has a search box: type part of the name and pick (Enter picks the first). The star ★ marks favorites per plugin; “Favorites only” filters the list.");
        b ("Program Change por MIDI: un mensaje de cambio de programa de tu controlador o secuenciador elige el preset correspondiente (con el CC 0 de selección de banco se llega a más de 128 presets).",
           "MIDI Program Change: a program-change message from your controller or sequencer selects the matching preset (with CC 0 bank select you can reach more than 128 presets).");
        b ("El preset elegido se guarda dentro del proyecto del DAW (y en el standalone) junto con el estado del instrumento: al reabrir vuelve el mismo sonido.",
           "The chosen preset is saved inside the DAW project (and in the standalone) together with the instrument state: reopening brings back the same sound.");

        h ("Lista: favoritos, filtros y duplicados", "List: favorites, filters and duplicates");
        b ("Clic derecho ▸ Añadir a favoritos ★: los favoritos salen primero. El desplegable filtra por favoritos, 32/64 bits o VST2/VST3.",
           "Right-click ▸ Add to favorites ★: favorites come first. The drop-down filters by favorites, 32/64-bit or VST2/VST3.");
        b ("Instrumentos ▸ Ocultar duplicados deja solo uno de cada nombre (prefiere 64 bits y VST3). Los favoritos siempre se ven.",
           "Instruments ▸ Hide duplicates keeps only one of each name (prefers 64-bit and VST3). Favorites are always shown.");

        if (! kFx) {
        h ("Varias salidas de audio", "Multiple audio outputs");
        b ("El plugin VST3 ofrece hasta 8 salidas estéreo. Por defecto solo está activa la principal; actívalas desde el DAW (según el DAW: «salidas» o «buses» del plugin). Si el instrumento tiene varias salidas, cada una llega a su par.",
           "The VST3 plugin offers up to 8 stereo outputs. Only the main one is active by default; enable the others from your DAW (depending on the DAW: the plugin's “outputs” or “buses”). If the instrument has several outputs, each one reaches its own pair.");

        }
        h ("Controles MIDI (CC)", "MIDI controls (CC)");
        b ("Teclado ▸ Controles MIDI (CC)… muestra los parámetros del instrumento. Elige uno, pulsa «Aprender» y mueve un mando de tu controlador: ese CC controlará el parámetro.",
           "Keyboard ▸ MIDI controls (CC)… lists the instrument's parameters. Pick one, press “Learn” and move a knob on your controller: that CC will control the parameter.");
        b ("Las asignaciones se guardan con el proyecto. Un CC asignado ya no llega al instrumento.",
           "Assignments are saved with the project. An assigned CC no longer reaches the instrument.");

        h ("Actualizaciones", "Updates");
        b ("Una vez al día, como máximo, 32to64 consulta en GitHub si hay una versión nueva y lo muestra con un botón discreto. Solo se hace una petición anónima a GitHub; no se envía ningún dato tuyo. Ayuda ▸ Buscar actualizaciones automáticamente lo activa o desactiva.",
           "At most once a day, 32to64 asks GitHub whether a newer version exists and shows a discreet button. Only an anonymous request is made to GitHub; none of your data is sent. Help ▸ Check for updates automatically switches it on or off.");

        if (kFx)
        {
            h ("Grabar", "Recording");
            b ("● Grabar graba la salida del efecto (ya procesada), en WAV de 24 bits o MP3. «Grabaciones…» abre la lista de tomas: reproducir, exportar, abrir la carpeta o eliminar.",
               "● Record captures the effect output (already processed), as 24-bit WAV or MP3. “Recordings…” opens the list of takes: play, export, open the folder or delete.");
        }
        else {
        h ("Grabar y metrónomo", "Recording and metronome");
        b ("● Grabar graba SOLO el sonido del instrumento, en WAV de 24 bits o MP3. El metrónomo nunca entra en la grabación.",
           "● Record captures ONLY the instrument sound, as 24-bit WAV or MP3. The metronome never enters the recording.");
        b ("«Grabaciones…» abre la lista de tomas: reproducir, exportar a WAV o MP3, abrir la carpeta o eliminar (con confirmación).",
           "“Recordings…” opens the list of takes: play, export to WAV or MP3, open the folder or delete (with confirmation).");
        b ("Metrónomo: activa, ajusta el tempo y el compás, el volumen y la cuenta previa de un compás. En el plugin puede seguir el tempo del DAW.",
           "Metronome: switch it on, set tempo, time signature, volume and a one-bar count-in. In the plugin it can follow the DAW tempo.");

        }
        if (! kFx) {
        h ("Ventana del instrumento", "Instrument window");
        b ("Standalone: la ventana se adapta al tamaño de cada instrumento al cargarlo (si es enorme se maximiza) y recuerda si la cerraste maximizada.",
           "Standalone: the window adapts to each instrument's size when it loads (huge ones are maximised) and remembers if you closed it maximised.");
        b ("Si la interfaz del instrumento no se puede redimensionar, se muestra centrada arriba, sin tapar el teclado.",
           "If the instrument's interface cannot be resized it is shown centred at the top, never covering the keyboard.");
        b ("Ver ▸ Instrumento en ventana separada saca su interfaz a su propia ventana; ciérrala para volver.",
           "View ▸ Instrument in separate window moves its interface to its own window; close it to go back.");

        } else {
        h ("Ventana del efecto", "Effect window");
        b ("Si la interfaz del efecto no se puede redimensionar, se muestra centrada arriba. Ver ▸ Efecto en ventana separada saca su interfaz a su propia ventana; ciérrala para volver.",
           "If the effect's interface cannot be resized it is shown centred at the top. View ▸ Effect in separate window moves its interface to its own window; close it to go back.");
        }
        h ("32 y 64 bits", "32 and 64 bit");
        b ("La arquitectura se lee de la cabecera del archivo: los de 64 bits van a 32to64Host64.exe y los de 32 bits a 32to64Host32.exe.",
           "The architecture is read from the file header: 64-bit plugins go to 32to64Host64.exe and 32-bit ones to 32to64Host32.exe.");
        b ("Si el proceso externo falla, la salida queda en silencio y aparece un aviso. Archivo ▸ Reiniciar proceso lo recupera con el último estado.",
           "If the external process fails, the output goes silent and a warning appears. File ▸ Restart process recovers it with the last state.");
        b ("Reinicio automático: si el proceso externo se cae, se reinicia solo con el último estado (como mucho 3 veces por minuto; el aviso indica la causa si Windows la da). Se desactiva en Archivo ▸ Reiniciar automáticamente…",
           "Automatic restart: if the external process crashes it restarts by itself with the last state (at most 3 times per minute; the message shows the cause when Windows provides it). Switch it off in File ▸ Restart automatically…");
        b ("Plugin no encontrado: si abres un proyecto y el plugin ya no está donde se guardó (otro PC, carpeta movida), aparece el botón «Localizar…» en la franja superior. Primero se busca por nombre en tu lista escaneada; si no, eliges el archivo. El estado guardado se conserva.",
           "Plugin not found: if you open a project and the plugin is no longer where it was saved (another PC, moved folder), a “Locate…” button appears in the top strip. It first looks for the name in your scanned list; otherwise you pick the file. The saved state is kept.");
        b ("El plugin y su estado se guardan en el proyecto del DAW, y la latencia se informa al DAW.",
           "The plugin and its state are saved in the DAW project, and latency is reported to the DAW.");
        b ("Portable: los procesos externos van dentro del propio archivo y se extraen solos si no se encuentran.",
           "Portable: the external processes are embedded in the file itself and extract themselves if they are not found.");
        b ("VST2 (.dll) de 32 y 64 bits: se cargan con un alojamiento propio, sin SDK de Steinberg (instrumentos y efectos).", "VST2 (.dll), 32 and 64 bit: loaded with an own host, no Steinberg SDK (instruments and effects).");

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
        g.drawText (U ("Versión ") + kVersion + U (kFx ? "  ·  Plugin VST3 de efectos para Windows" : "  ·  Plugin VST3 + standalone para Windows"), 96, 46, getWidth() - 110, 18, juce::Justification::centredLeft);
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
    launch (new HelpContent(), U (kFx ? "Ayuda y acerca de 32to64 FX" : "Ayuda y acerca de 32to64"), around, true);
}
} // namespace s2t
