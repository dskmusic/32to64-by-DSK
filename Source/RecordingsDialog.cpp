#include "Lang.h"
#include "RecordingsDialog.h"
#include "PluginProcessor.h"
#include "Config.h"
#include "Dialogs.h"

namespace s2t
{
static juce::String U (const char* s) { return s2t::tr (s); }

static juce::String fmtTime (double s)
{
    const int t = (int) s;
    return juce::String::formatted ("%d:%02d", t / 60, t % 60);
}

class RecordingsContent : public juce::Component, private juce::ListBoxModel, private juce::Timer
{
public:
    explicit RecordingsContent (S2TProcessor& p) : proc (p), laf (Config::get().dark)
    {
        setLookAndFeel (&laf);

        addAndMakeVisible (list);
        list.setModel (this);
        list.setRowHeight (26);

        for (auto* b : { &playBtn, &exportBtn, &deleteBtn, &folderBtn, &closeBtn }) addAndMakeVisible (b);
        playBtn.setButtonText (U ("Reproducir"));
        exportBtn.setButtonText (U ("Exportar…"));
        deleteBtn.setButtonText (U ("Eliminar…"));
        folderBtn.setButtonText (U ("Abrir carpeta"));
        closeBtn.setButtonText (U ("Cerrar"));

        addAndMakeVisible (posSlider);
        posSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        posSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        posSlider.setRange (0.0, 1.0);
        posSlider.onDragEnd = [this] { proc.recorder.setPlayPosition (posSlider.getValue() * proc.recorder.playLength()); };
        addAndMakeVisible (timeLabel);

        addAndMakeVisible (fmtLabel);
        fmtLabel.setText (U ("Grabar en:"), juce::dontSendNotification);
        addAndMakeVisible (fmtBox);
        fmtBox.addItem ("WAV 24 bits", 1);
        fmtBox.addItem ("MP3 128 kbps", 2);
        fmtBox.addItem ("MP3 192 kbps", 3);
        fmtBox.addItem ("MP3 256 kbps", 4);
        fmtBox.addItem ("MP3 320 kbps", 5);
        auto& cfg = Config::get();
        fmtBox.setSelectedId (! cfg.recMp3 ? 1 : (cfg.mp3Kbps <= 128 ? 2 : cfg.mp3Kbps <= 192 ? 3 : cfg.mp3Kbps <= 256 ? 4 : 5),
                              juce::dontSendNotification);
        fmtBox.onChange = [this]
        {
            auto& c = Config::get();
            const int id = fmtBox.getSelectedId();
            c.recMp3 = id > 1;
            static const int kb[] = { 128, 192, 256, 320 };
            if (id > 1) c.mp3Kbps = kb[id - 2];
            c.save();
        };

        addAndMakeVisible (status);
        status.setColour (juce::Label::textColourId, accent());

        playBtn.onClick = [this] { togglePlay(); };
        exportBtn.onClick = [this] { exportSelected(); };
        deleteBtn.onClick = [this] { askDelete(); };
        folderBtn.onClick = [] { Recorder::recordingsDir().startAsProcess(); };
        closeBtn.onClick = [this]
        {
            if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->closeButtonPressed();
        };

        refresh();
        startTimerHz (4);
        setSize (640, 420);
    }

    ~RecordingsContent() override
    {
        stopTimer();
        proc.recorder.stopPlayback();
        setLookAndFeel (nullptr);
    }

    void paint (juce::Graphics& g) override { g.fillAll (findColour (juce::ResizableWindow::backgroundColourId)); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto top = r.removeFromBottom (30);
        closeBtn.setBounds (top.removeFromRight (90));
        status.setBounds (top.reduced (4, 0));
        r.removeFromBottom (6);

        auto fmtRow = r.removeFromBottom (28);
        fmtLabel.setBounds (fmtRow.removeFromLeft (80));
        fmtBox.setBounds (fmtRow.removeFromLeft (170));
        r.removeFromBottom (6);

        auto transport = r.removeFromBottom (28);
        timeLabel.setBounds (transport.removeFromRight (90));
        posSlider.setBounds (transport);
        r.removeFromBottom (6);

        auto side = r.removeFromRight (140);
        r.removeFromRight (8);
        list.setBounds (r);
        playBtn.setBounds (side.removeFromTop (28));   side.removeFromTop (6);
        exportBtn.setBounds (side.removeFromTop (28)); side.removeFromTop (6);
        deleteBtn.setBounds (side.removeFromTop (28)); side.removeFromTop (18);
        folderBtn.setBounds (side.removeFromTop (28));
    }

private:
    struct Take { juce::File file; double seconds = 0; juce::int64 size = 0; };

    void refresh()
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        takes.clear();
        for (auto& f : Recorder::listTakes())
        {
            Take t { f, 0.0, f.getSize() };
            if (std::unique_ptr<juce::AudioFormatReader> rd { fm.createReaderFor (f) })
                t.seconds = (double) rd->lengthInSamples / rd->sampleRate;
            takes.push_back (t);
        }
        list.updateContent();
        list.repaint();
    }

    int getNumRows() override { return (int) takes.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, (int) takes.size())) return;
        const auto& t = takes[(size_t) row];
        if (selected) g.fillAll (accent().withAlpha (0.35f));
        const auto fg = findColour (juce::Label::textColourId);
        g.setColour (fg);
        g.setFont (14.0f);
        const bool playingThis = proc.recorder.isPlaying() && playing == t.file;
        g.drawText ((playingThis ? s2t::tr ("▶ ") : juce::String()) + t.file.getFileNameWithoutExtension(),
                    8, 0, w - 200, h, juce::Justification::centredLeft, true);
        g.setColour (fg.withAlpha (0.6f));
        g.drawText (t.file.getFileExtension().toUpperCase().substring (1) + "   " + fmtTime (t.seconds) + "   "
                        + juce::File::descriptionOfSizeInBytes (t.size),
                    w - 200, 0, 192, h, juce::Justification::centredRight);
    }

    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override { togglePlay (true); }
    void deleteKeyPressed (int) override { askDelete(); }
    void selectedRowsChanged (int) override {}

    const Take* selected() const
    {
        const int r = list.getSelectedRow();
        return juce::isPositiveAndBelow (r, (int) takes.size()) ? &takes[(size_t) r] : nullptr;
    }

    void togglePlay (bool forceRestart = false)
    {
        if (proc.recorder.isPlaying() && ! forceRestart) { proc.recorder.stopPlayback(); playing = juce::File(); return; }
        const auto* t = selected();
        if (t == nullptr) { status.setText (U ("Selecciona una grabación."), juce::dontSendNotification); return; }
        juce::String err;
        if (proc.recorder.play (t->file, err)) { playing = t->file; status.setText ({}, juce::dontSendNotification); }
        else status.setText (err, juce::dontSendNotification);
    }

    void exportSelected()
    {
        const auto* t = selected();
        if (t == nullptr) { status.setText (U ("Selecciona una grabación."), juce::dontSendNotification); return; }
        const auto src = t->file;
        chooser = std::make_unique<juce::FileChooser> (U ("Exportar grabación"),
                                                       juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile (src.getFileName()),
                                                       "*.wav;*.mp3");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe = juce::Component::SafePointer<RecordingsContent> (this), src] (const juce::FileChooser& fc)
                              {
                                  auto dst = fc.getResult();
                                  if (safe == nullptr || dst == juce::File()) return;
                                  if (! dst.hasFileExtension ("wav;mp3")) dst = dst.withFileExtension (src.getFileExtension());
                                  safe->status.setText (U ("Exportando…"), juce::dontSendNotification);
                                  Recorder::exportTake (src, dst, Config::get().mp3Kbps,
                                                        [safe, dst] (const juce::String& err)
                                                        {
                                                            if (safe == nullptr) return;
                                                            safe->status.setText (err.isEmpty() ? U ("Exportado: ") + dst.getFullPathName() : err,
                                                                                  juce::dontSendNotification);
                                                        });
                              });
    }

    void askDelete()
    {
        const auto* t = selected();
        if (t == nullptr) return;
        const auto f = t->file;
        confirmAsync (this, U ("Eliminar grabación"),
                      U ("¿Eliminar la grabación «") + f.getFileNameWithoutExtension() + U ("»?\n\nSe enviará a la papelera de reciclaje."),
                      U ("Eliminar"),
                      [safe = juce::Component::SafePointer<RecordingsContent> (this), f]
                      {
                          if (safe != nullptr && safe->playing == f) { safe->proc.recorder.stopPlayback(); safe->playing = juce::File(); }
                          if (! f.moveToTrash()) f.deleteFile();
                          if (safe != nullptr) safe->refresh();
                      });
    }

    void timerCallback() override
    {
        // refrescar si aparecen/desaparecen tomas (p. ej. al terminar de grabar o convertir a MP3)
        const auto now = Recorder::listTakes();
        bool changed = now.size() != (int) takes.size();
        for (int i = 0; ! changed && i < now.size(); ++i) changed = now[i] != takes[(size_t) i].file;
        if (changed) refresh();

        const bool pl = proc.recorder.isPlaying();
        playBtn.setButtonText (pl ? U ("Detener") : U ("Reproducir"));
        if (! pl && playing != juce::File()) { playing = juce::File(); list.repaint(); }
        const double len = proc.recorder.playLength(), pos = proc.recorder.playPosition();
        if (pl && ! posSlider.isMouseButtonDown()) posSlider.setValue (len > 0 ? pos / len : 0.0, juce::dontSendNotification);
        timeLabel.setText (pl ? fmtTime (pos) + " / " + fmtTime (len) : juce::String(), juce::dontSendNotification);
    }

    S2TProcessor& proc;
    S2TLookAndFeel laf;
    juce::ListBox list;
    juce::TextButton playBtn, exportBtn, deleteBtn, folderBtn, closeBtn;
    juce::Slider posSlider;
    juce::Label timeLabel, status, fmtLabel;
    juce::ComboBox fmtBox;
    std::unique_ptr<juce::FileChooser> chooser;
    std::vector<Take> takes;
    juce::File playing;
};

juce::DialogWindow* showRecordingsDialog (juce::Component* around, S2TProcessor& proc)
{
    juce::DialogWindow::LaunchOptions o;
    o.dialogTitle = U ("Grabaciones");
    auto* content = new RecordingsContent (proc);
    o.content.setOwned (content);
    o.componentToCentreAround = around;
    o.dialogBackgroundColour = content->getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId);
    o.resizable = false;
    o.useNativeTitleBar = true;
    return o.launchAsync();
}
}
