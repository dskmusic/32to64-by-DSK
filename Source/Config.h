#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

// Configuración compartida (plugin + standalone): carpetas, lista de instrumentos, tema.
// Vive en %APPDATA%\DSK\32to64. El escaneo es SOLO bajo demanda (startScan()).
namespace s2t
{
constexpr const char* kAppName = "32to64 by DSK";
constexpr const char* kVersion = "1.0.3";
constexpr const char* kCompany = "DSK Music";

inline juce::Colour accent() { return juce::Colour (0xff7c6cf0); } // violeta DSK

struct PluginEntry
{
    juce::String name, path, vendor;
    bool is64 = true;
    bool isVst2 = false;
    int instrument = -1; // 1 instrumento, 0 efecto (se oculta), -1 desconocido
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
