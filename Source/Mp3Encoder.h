#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

namespace s2t
{
// Codifica cualquier audio legible (WAV, MP3...) a MP3 con el codificador de Windows (Media Foundation):
// sin librerías externas. Bloqueante: llamar desde un hilo de trabajo. Solo 32/44,1/48 kHz.
// ponytail: Windows-only; en Mac/Linux habría que enlazar LAME u otro.
bool encodeMp3 (const juce::File& src, const juce::File& dst, int kbps, juce::String& error,
                const std::function<void (float)>& progress = {});
}
