#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

class S2TProcessor;

namespace s2t
{
// Ventana "Controles MIDI (CC)": lista de los parámetros del instrumento cargado y el CC asignado a cada uno.
// Modo aprender: selecciona un parámetro, pulsa Aprender y mueve un mando del controlador.
juce::DialogWindow* showMidiMapDialog (juce::Component* around, S2TProcessor& proc);
}
