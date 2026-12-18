#pragma once
#include <juce_core/juce_core.h>
#include <functional>

namespace s2t
{
// Consulta la última release de GitHub (hilo aparte; el resultado vuelve al hilo de mensajes).
// Solo envía una petición HTTPS GET anónima a api.github.com: ningún dato del usuario.
// onResult(ok, version, url): ok=false si no hubo conexión; version vacía si no hay una más nueva.
void checkForUpdates (std::function<void (bool ok, const juce::String& newerVersion, const juce::String& pageUrl)> onResult);

// Consulta automática: solo si está activada en la configuración y han pasado más de 24 h desde la última.
bool autoCheckDue();
}
