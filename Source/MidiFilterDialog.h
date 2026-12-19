#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
class S2TProcessor;

namespace s2t
{
// Ventana "Filtro MIDI": transposición, rango de teclas y curva de velocidad de las notas que llegan al instrumento.
juce::DialogWindow* showMidiFilterDialog (juce::Component* around, S2TProcessor& proc);
}
