#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

// Configuración compartida (plugin + standalone): carpetas, lista de instrumentos, tema.
// Vive en %APPDATA%\DSK\32to64. El escaneo es SOLO bajo demanda (startScan()).
namespace s2t
{
#ifdef S2T_FX
constexpr bool kFx = true;   // plugin "32to64 FX by DSK": aloja efectos (audio de la pista -> plugin -> salida)
#else
constexpr bool kFx = false;
#endif
constexpr const char* kAppName = kFx ? "32to64 FX by DSK" : "32to64 by DSK";
constexpr const char* kVersion = "1.3.0";
constexpr const char* kCompany = "DSK Music";

// JUCE no refleja en isFullScreen() una ventana maximizada con el botón del sistema: se pregunta a Windows (PluginEditor.cpp).
bool isHwndMaximised (void* nativeHwnd);

inline juce::Colour accent() { return juce::Colour (0xff7c6cf0); } // violeta DSK

struct PluginEntry
{
    juce::String name, path, vendor;
    bool is64 = true;
    bool isVst2 = false;
    int instrument = -1; // 1 instrumento, 0 efecto, -1 desconocido (la lista de instrumentos oculta los 0; la de efectos, los 1)
};

class Config : public juce::ChangeBroadcaster, private juce::DeletedAtShutdown
{
public:
    static Config& get();

    juce::File dir() const;                       // carpeta de configuración
    void load();
    void save() const;

    // Se modifican desde el hilo de mensajes; tras cambiar, llamar save() + sendChangeMessage().
    juce::StringArray folders, excluded;
    juce::Array<PluginEntry> plugins;
    bool dark = true, showSidebar = true, showKeyboard = true;
    bool recMp3 = false;   // formato de grabación: false = WAV 24 bits, true = MP3
    int mp3Kbps = 192;
    bool rememberLast = true;     // standalone: volver a cargar el último instrumento al abrir
    bool winMax = false;          // standalone: la ventana estaba maximizada al cerrar
    bool checkUpdates = true;     // consultar GitHub (como mucho una vez al día) por una versión nueva
    juce::int64 lastUpdateCheck = 0; // ms desde 1970 de la última consulta
    juce::StringArray favorites;  // rutas de los instrumentos favoritos
    int listFilter = 0;           // 0 todos, 1 favoritos, 2 64 bits, 3 32 bits, 4 VST3, 5 VST2
    juce::uint32 keepMaxUntilMs = 0; // (no se guarda) hasta ese instante no se des-maximiza la ventana al cargar el instrumento recordado
    bool hideDuplicates = false;  // oculta el duplicado de menor prioridad (se prefiere 64 bits y VST3)
    bool isFavorite (const juce::String& path) const { return favorites.contains (path); }
    bool autoRestart = true;      // reiniciar solo el proceso externo si se cae (máximo 3 veces por minuto)
    juce::StringArray presetFavorites; // "ruta del plugin|nombre del preset": favoritos del selector de presets
    static juce::String presetKey (const juce::String& pluginPath, const juce::String& presetName) { return pluginPath + "|" + presetName.trim(); }
    bool isPresetFavorite (const juce::String& key) const { return presetFavorites.contains (key); }
    void setPresetFavorite (const juce::String& key, bool on);
    // Ruta de un plugin ya escaneado con ese nombre de archivo (para reubicar uno movido); vacío si no hay.
    juce::String findByFileName (const juce::String& fileName) const;
    void setFavorite (const juce::String& path, bool on);
    juce::String lang = "auto";   // "auto" (idioma del sistema), "es" o "en"
    bool english() const { return lang == "en" || (lang != "es" && ! juce::SystemStats::getUserLanguage().startsWithIgnoreCase ("es")); }

    // Escaneo a demanda en un hilo aparte.
    void startScan();
    void cancelScan();
    bool isScanning() const noexcept { return scanning.load(); }
    juce::String getScanStatus() const;

    // Quitar de la lista (no borra el archivo) y recordarlo para que un re-escaneo no lo reañada.
    void removePlugin (const juce::String& path);
    void restoreExcluded();

    // Versión numérica a comparar: "1.10.2" > "1.9.9". true si `a` es posterior a `b`.
    static bool isNewerVersion (const juce::String& a, const juce::String& b);

private:
    Config();
    ~Config() override;
    class ScanThread;

    std::unique_ptr<ScanThread> thread;
    std::atomic<bool> scanning { false };
    mutable juce::CriticalSection statusLock;
    juce::String scanStatus;
    friend class ScanThread;
};

// Descomprime un .zip en 'dest' y devuelve los plugins (.vst3 / .dll) que contiene. 'error' queda vacío si todo va bien.
juce::Array<juce::File> unzipPlugins (const juce::File& zip, const juce::File& dest, juce::String& error);

// LookAndFeel con la estética DSK (violeta, fondo oscuro/claro).
class S2TLookAndFeel : public juce::LookAndFeel_V4
{
public:
    explicit S2TLookAndFeel (bool dark) { setDark (dark); }
    void setDark (bool dark);

    // Tooltips discretos: texto pequeño, gris, sin llamar la atención.
    juce::Rectangle<int> getTooltipBounds (const juce::String& text, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
};
} // namespace s2t
