#include "Lang.h"
#include "MidiMapDialog.h"
#include "PluginProcessor.h"
#include "Config.h"

namespace s2t
{
static juce::String U (const char* s) { return s2t::tr (s); }

class MidiMapContent : public juce::Component, private juce::ListBoxModel, private juce::Timer
{
public:
    explicit MidiMapContent (S2TProcessor& p) : proc (p), laf (Config::get().dark)
    {
        setLookAndFeel (&laf);
        addAndMakeVisible (hint);
        hint.setFont (juce::FontOptions (12.5f));
        hint.setJustificationType (juce::Justification::topLeft);
        hint.setText (U ("Selecciona un parámetro, pulsa «Aprender» y mueve un mando o deslizador de tu controlador MIDI. "
                         "Ese CC pasará a controlar el parámetro (y ya no llegará al instrumento)."), juce::dontSendNotification);

        addAndMakeVisible (search);
        search.setTextToShowWhenEmpty (U ("Buscar parámetro…"), juce::Colours::grey);
        search.onTextChange = [this] { rebuild(); };

        addAndMakeVisible (list);
        list.setModel (this);
        list.setRowHeight (24);

        for (auto* b : { &learnBtn, &clearBtn, &clearAllBtn, &closeBtn }) addAndMakeVisible (b);
        learnBtn.onClick = [this]
        {
            const int slot = selectedSlot();
            if (slot < 0) return;
            if (proc.getCcLearn() == slot) proc.cancelCcLearn(); else proc.startCcLearn (slot);
            refresh();
        };
        clearBtn.onClick = [this] { if (const int s = selectedSlot(); s >= 0) { proc.clearCcForSlot (s); refresh(); } };
        clearAllBtn.onClick = [this] { proc.clearAllCc(); refresh(); };
        closeBtn.onClick = [this] { if (auto* d = findParentComponentOfClass<juce::DialogWindow>()) d->exitModalState (0); };
        retext();

        setSize (560, 520);
        rebuild();
        startTimer (150);
    }

    ~MidiMapContent() override
    {
        proc.cancelCcLearn();
        setLookAndFeel (nullptr);
    }

    void paint (juce::Graphics& g) override { g.fillAll (getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId)); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        hint.setBounds (r.removeFromTop (48));
        r.removeFromTop (6);
        search.setBounds (r.removeFromTop (26));
        r.removeFromTop (6);
        auto bottom = r.removeFromBottom (30);
        closeBtn.setBounds (bottom.removeFromRight (90));
        bottom.removeFromRight (8);
        clearAllBtn.setBounds (bottom.removeFromRight (130));
        bottom.removeFromRight (8);
        clearBtn.setBounds (bottom.removeFromRight (100));
        bottom.removeFromRight (8);
        learnBtn.setBounds (bottom.removeFromRight (110));
        r.removeFromBottom (8);
        list.setBounds (r);
    }

private:
    void retext()
    {
        learnBtn.setButtonText (proc.getCcLearn() >= 0 ? U ("Cancelar") : U ("Aprender"));
        clearBtn.setButtonText (U ("Quitar CC"));
        clearAllBtn.setButtonText (U ("Quitar todos"));
        closeBtn.setButtonText (U ("Cerrar"));
    }

    int selectedSlot() const
    {
        const int row = list.getSelectedRow();
        return juce::isPositiveAndBelow (row, (int) rows.size()) ? rows[(size_t) row] : -1;
    }

    juce::String nameOf (int slot) const
    {
        auto n = proc.host.getParamName (slot);
        return n.isNotEmpty() ? n : "Param " + juce::String (slot + 1);
    }

    void rebuild()
    {
        const auto q = search.getText().trim();
        rows.clear();
        for (int i = 0; i < proc.host.getNumParams(); ++i)
            if (q.isEmpty() || nameOf (i).containsIgnoreCase (q)) rows.push_back (i);
        list.updateContent();
        list.repaint();
        lastParams = proc.host.getNumParams();
    }

    void refresh()
    {
        lastVer = proc.getCcVersion(); lastLearn = proc.getCcLearn();
        retext();
        list.repaint();
    }

    void timerCallback() override
    {
        if (proc.host.getNumParams() != lastParams) rebuild();
        if (proc.getCcVersion() != lastVer || proc.getCcLearn() != lastLearn) refresh();
    }

    int getNumRows() override { return (int) rows.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, (int) rows.size())) return;
        const int slot = rows[(size_t) row];
        if (selected) g.fillAll (accent().withAlpha (0.4f));
        const auto fg = getLookAndFeel().findColour (juce::Label::textColourId);
        g.setColour (fg);
        g.setFont (juce::FontOptions (14.0f));
        g.drawText (nameOf (slot), 8, 0, w - 140, h, juce::Justification::centredLeft, true);

        const int cc = proc.getCcForSlot (slot);
        const bool learning = proc.getCcLearn() == slot;
        g.setFont (juce::FontOptions (13.0f));
        g.setColour (learning ? juce::Colour (0xffe8b923) : (cc >= 0 ? accent() : fg.withAlpha (0.4f)));
        g.drawText (learning ? U ("mueve un mando…") : (cc >= 0 ? "CC " + juce::String (cc) : juce::String ("—")),
                    w - 130, 0, 122, h, juce::Justification::centredRight);
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { list.selectRow (row); learnBtn.triggerClick(); }

    S2TProcessor& proc;
    S2TLookAndFeel laf;
    juce::Label hint;
    juce::TextEditor search;
    juce::ListBox list;
    juce::TextButton learnBtn, clearBtn, clearAllBtn, closeBtn;
    std::vector<int> rows;
    int lastParams = -1, lastLearn = -2;
    uint32_t lastVer = 0xffffffffu;
};

juce::DialogWindow* showMidiMapDialog (juce::Component* around, S2TProcessor& proc)
{
    juce::DialogWindow::LaunchOptions o;
    o.dialogTitle = U ("Controles MIDI (CC)");
    auto* content = new MidiMapContent (proc);
    o.content.setOwned (content);
    o.componentToCentreAround = around;
    o.dialogBackgroundColour = content->getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId);
    o.resizable = false;
    o.useNativeTitleBar = true;
    return o.launchAsync();
}
}
