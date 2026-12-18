#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

class S2TProcessor;

namespace s2t
{
// Ventana de grabaciones: lista de tomas, reproducir, exportar (WAV/MP3), eliminar (con confirmación) y formato.
// Devuelve la ventana (el editor la cierra si se destruye antes).
juce::DialogWindow* showRecordingsDialog (juce::Component* around, S2TProcessor& proc);
}
