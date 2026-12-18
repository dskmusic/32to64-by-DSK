#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

namespace s2t
{
void showFoldersDialog (juce::Component* around); // gestor de carpetas + escaneo a demanda
void showHelpDialog (juce::Component* around);    // ayuda + acerca de + carpeta de configuración
void confirmAsync (juce::Component* assoc, const juce::String& title, const juce::String& message,
                   const juce::String& okText, std::function<void()> onOk);
}
