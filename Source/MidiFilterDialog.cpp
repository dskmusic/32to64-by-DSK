#include "Lang.h"
#include "MidiFilterDialog.h"
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Config.h"

namespace s2t
{
static juce::String U (const char* s) { return s2t::tr (s); }

class MidiFilterContent : public juce::Component
{
public:
    explicit MidiFilterContent (S2TProcessor& p) : proc (p), laf (Config::get().dark)
    {
        setLookAndFeel (&laf);
        addAndMakeVisible (hint);
        hint.setFont (juce::FontOptions (12.5f));
        hint.setJustificationType (juce::Justification::topLeft);
        hint.setText (U ("Se aplica a las notas que llegan al instrumento (teclado en pantalla, teclado del PC y controlador MIDI). "
                         "Las notas fuera del rango se descartan."), juce::dontSendNotification);

        setup (transposeS, transposeL, "Transposición (semitonos)", -24, 24, p.transpose.load());
        setup (lowS, lowL, "Tecla más grave", 0, 127, p.lowKey.load());
        setup (highS, highL, "Tecla más aguda", 0, 127, p.highKey.load());
        for (auto* s : { &lowS, &highS })
            s->textFromValueFunction = [] (double v) { return juce::MidiMessage::getMidiNoteName ((int) v, true, true, 4) + "  (" + juce::String ((int) v) + ")"; };
        transposeS.textFromValueFunction = [] (double v) { return (v > 0 ? "+" : "") + juce::String ((int) v); };
        for (auto* s : { &transposeS, &lowS, &highS }) s->updateText();

        addAndMakeVisible (curveL); curveL.setText (U ("Curva de velocidad"), juce::dontSendNotification);
        addAndMakeVisible (curve);
        curve.addItem (U ("Lineal"), 1); curve.addItem (U ("Suave (se llega fuerte con poca fuerza)"), 2);
        curve.addItem (U ("Dura (hay que pulsar fuerte)"), 3); curve.addItem (U ("Fija (siempre 100)"), 4);
        curve.setSelectedId (proc.velCurve.load() + 1, juce::dontSendNotification);

        transposeS.onValueChange = [this] { proc.transpose = (int) transposeS.getValue(); proc.markProjectDirty(); };
        lowS.onValueChange  = [this] { proc.lowKey = (int) lowS.getValue();  if (highS.getValue() < lowS.getValue()) highS.setValue (lowS.getValue()); proc.markProjectDirty(); };
        highS.onValueChange = [this] { proc.highKey = (int) highS.getValue(); if (lowS.getValue() > highS.getValue()) lowS.setValue (highS.getValue()); proc.markProjectDirty(); };
        curve.onChange = [this] { proc.velCurve = curve.getSelectedId() - 1; proc.markProjectDirty(); };

        addAndMakeVisible (resetBtn); resetBtn.setButtonText (U ("Restablecer"));
        resetBtn.onClick = [this] { transposeS.setValue (0); lowS.setValue (0); highS.setValue (127); curve.setSelectedId (1); };
        addAndMakeVisible (closeBtn); closeBtn.setButtonText (U ("Cerrar"));
        closeBtn.onClick = [this] { if (auto* d = findParentComponentOfClass<juce::DialogWindow>()) d->exitModalState (0); };
        setSize (460, 262);
    }
    ~MidiFilterContent() override { setLookAndFeel (nullptr); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        hint.setBounds (r.removeFromTop (44));
        r.removeFromTop (6);
        for (auto [l, c] : { std::pair<juce::Label*, juce::Component*> { &transposeL, &transposeS }, { &lowL, &lowS }, { &highL, &highS }, { &curveL, &curve } })
        {
            auto row = r.removeFromTop (30);
            l->setBounds (row.removeFromLeft (170));
            c->setBounds (row);
            r.removeFromTop (6);
        }
        auto b = r.removeFromBottom (28);
        closeBtn.setBounds (b.removeFromRight (90)); b.removeFromRight (8);
        resetBtn.setBounds (b.removeFromRight (110));
    }

private:
    void setup (juce::Slider& s, juce::Label& l, const char* text, int lo, int hi, int v)
    {
        addAndMakeVisible (s); addAndMakeVisible (l);
        l.setText (U (text), juce::dontSendNotification);
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 96, 22);
        s.setRange (lo, hi, 1); s.setValue (v, juce::dontSendNotification);
    }

    S2TProcessor& proc;
    S2TLookAndFeel laf;
    juce::Label hint, transposeL, lowL, highL, curveL;
    juce::Slider transposeS, lowS, highS;
    juce::ComboBox curve;
    juce::TextButton resetBtn, closeBtn;
};

juce::DialogWindow* showMidiFilterDialog (juce::Component* around, S2TProcessor& proc)
{
    juce::DialogWindow::LaunchOptions o;
    o.dialogTitle = U ("Filtro MIDI");
    auto* content = new MidiFilterContent (proc);
    o.content.setOwned (content);
    o.componentToCentreAround = around;
    o.dialogBackgroundColour = content->getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId);
    o.resizable = false;
    o.useNativeTitleBar = true;
    return o.launchAsync();
}
}
