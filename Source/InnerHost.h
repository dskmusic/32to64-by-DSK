#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "Ipc.h"
#include <array>
#include <atomic>
#include <functional>
#include <memory>

// Cliente del proceso externo (32to64Host64/32.exe): carga, proceso, estado, editor, latencia
// y parámetros del plugin real. Todo lo "peligroso" ocurre en el otro proceso: si cae o se
// cuelga, aquí solo se pasa a silencio + aviso (innerDied).
class InnerHost
{
public:
    static constexpr int kMaxParams = s2t::ipc::kMaxParams;
    static constexpr int kMaxPairs  = s2t::ipc::kMaxChannels / 2;

    struct Listener
    {
        virtual ~Listener() = default;
        virtual void innerAboutToUnload() {}                       // hilo de mensajes: soltar la ventana ajena
        virtual void innerLoaded() {}                              // hilo de mensajes
        virtual void innerDied (const juce::String& /*motivo*/) {} // hilo de mensajes, tras innerAboutToUnload
        virtual void innerParamChanged (int /*slot*/, float /*value*/) {}
        virtual void innerGesture (int /*slot*/, bool /*begin*/) {}
        virtual void innerEditorResized (int /*w*/, int /*h*/) {}
        virtual void innerLatencyChanged (int /*samples*/) {}
        virtual void innerNamesChanged() {}
        virtual void innerProgramChanged (int /*current*/, int /*count*/) {} // cambia el preset (desde el propio plugin o desde aquí)
    };

    InnerHost();
    ~InnerHost();

    void addListener (Listener* l)    { listeners.add (l); }
    void removeListener (Listener* l) { listeners.remove (l); }

    // ---- hilo de mensajes; todo es asíncrono (la UI nunca espera al proceso externo) ----
    void load (const juce::File& pluginFile, std::function<void (const juce::String&)> done); // done("") = OK
    void unload();
    void showEditor (std::function<void (void* hwnd, int w, int h, bool resizable, const juce::String& err)> cb);
    void hideEditor();
    // Presets del instrumento (el nombre se pide al abrir el desplegable; el índice actual llega por poll()).
    void fetchPrograms (std::function<void (const juce::StringArray& names, int current)> cb);
    void setProgram (int index);
    int getProgramCount() const noexcept   { return programCount.load(); }
    int getProgramCurrent() const noexcept { return programCurrent.load(); }
    // Pares estéreo de salida deseados (1 = estéreo). Se aplica en el siguiente prepare().
    void setOutputPairs (int pairs) noexcept { outPairsWanted = juce::jlimit (1, s2t::ipc::kMaxChannels / 2, pairs); }
    // Modo efecto: el audio de la pista entra al plugin (por defecto instrumento: sin entrada). Fijarlo antes de load().
    void setFxMode (bool on) noexcept { fxMode = on; }
    bool isFxMode() const noexcept { return fxMode.load(); }
    int getPluginIsInstrument() const noexcept { return pluginIsInstrument.load(); } // -1 aún desconocido
    void poll(); // ~30 Hz: lee el estado compartido y avisa a los listeners

    bool isLoaded() const noexcept { return state.load() == Running; }
    bool isDead() const noexcept   { return state.load() == Dead; }
    juce::String getName() const   { const juce::ScopedLock sl (infoLock); return name; }
    juce::String getPath() const   { const juce::ScopedLock sl (infoLock); return path; }
    bool isLoading() const noexcept { return state.load() == Loading; }
    juce::String getLoadingName() const { const juce::ScopedLock sl (infoLock); return loadingName; }
    int getLatency() const noexcept   { return latency.load(); }
    int getNumParams() const noexcept { return numParams.load(); }
    juce::String getParamName (int slot) const;
    float getParamValue (int slot) const;

    // ---- hilo de audio: sin reservas ni bloqueos de mutex; espera acotada al otro proceso ----
    void prepare (double sampleRate, int maxBlock);
    void release() {}
    void process (juce::AudioBuffer<float>& io, juce::MidiBuffer& midi, juce::AudioPlayHead* ph);
    void pushParam (int slot, float value) noexcept; // cualquier hilo; se aplica en el siguiente bloque

    // ---- estado (chunk) ----
    void getState (juce::MemoryBlock& dest);
    void setState (const void* data, int size);

    static juce::File normalisePluginPath (const juce::File& f);
    static juce::File findHostExe (bool is64); // ruta relativa al módulo; respaldo: registro

private:
    enum State { Idle = 0, Loading, Running, Dead };

    struct RpcReply { bool ok = false, exited = false; int result = 0; juce::String msg; int64_t a0 = 0; juce::MemoryBlock data; };

    bool ensureHost (bool is64, juce::String& err);
    void killHost();
    RpcReply rpc (s2t::ipc::Cmd cmd, int64_t a0, int64_t a1, const void* data, size_t size, int timeoutMs);
    void handleDeath (int code);
    void finishLoad (const juce::String& pluginName, const juce::File& file);

    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    juce::ThreadPool pool { 1 }; // RPCs serializados fuera del hilo de mensajes

    // Canal compartido. Orden de bloqueo: ctlLock -> chanLock.
    juce::CriticalSection ctlLock;
    juce::SpinLock chanLock; // el audio solo hace try-lock
    std::unique_ptr<s2t::ipc::Channel> chan;
    HANDLE hProc = nullptr;
    bool hostIs64 = true;

    std::atomic<int> state { Idle };
    std::atomic<int> deathCode { 0 }; // 1 = proceso cerrado, 2 = no responde (lo pone el hilo de audio)
    std::atomic<int> loadGeneration { 0 };
    int timeouts = 0;
    uint32_t localSeq = 0;
    double sampleRate = 44100.0;
    int blockSize = 512;

    std::array<std::atomic<float>, kMaxParams> pending {};
    std::array<std::atomic<bool>, kMaxParams> dirty {};
    std::atomic<int> latency { 0 }, numParams { 0 };
    std::atomic<int> programCount { 0 }, programCurrent { 0 }, outPairsWanted { 1 };
    std::atomic<bool> fxMode { false };
    std::atomic<int> pluginIsInstrument { -1 };
    int lastProgCount = 0, lastProgCurrent = 0;

    // polling
    std::array<uint32_t, kMaxParams> lastParamSerial {};
    std::array<juce::uint32, kMaxParams> lastChangeMs {};
    std::array<bool, kMaxParams> gestureOpen {};
    std::array<uint32_t, kMaxParams> snapSerial {}; // copia rápida del canal compartido (poll): chanLock se retiene microsegundos
    std::array<float, kMaxParams> snapValue {};
    std::vector<char> namesSnap;
    uint32_t lastEditorSerial = 0, lastNamesSerial = 0;
    int lastLatency = 0;

    mutable juce::CriticalSection infoLock;
    juce::String loadingName; // plugin que se está cargando (para el indicador de progreso)
    juce::String name, path;
    std::array<juce::String, kMaxParams> paramNames;
    std::array<std::atomic<float>, kMaxParams> values {};
    juce::CriticalSection cacheLock;
    juce::MemoryBlock cachedState;

    juce::ListenerList<Listener> listeners;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (InnerHost)
};
