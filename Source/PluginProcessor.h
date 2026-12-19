#pragma once
#include "InnerHost.h"
#include "Recorder.h"
#include "Config.h"
#include "NoteMapper.h"
#include <limits>

class S2TProcessor : public juce::AudioProcessor,
                     private InnerHost::Listener,
                     private juce::Timer
{
public:
    S2TProcessor();
    static BusesProperties makeBuses();
    ~S2TProcessor() override;

    // --- AudioProcessor ---
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return s2t::kAppName; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return s2t::kFx ? std::numeric_limits<double>::infinity() : 0.0; } // efecto: colas de reverb; el DAW no debe dejar de llamar con silencio
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // --- Para el editor (hilo de mensajes) ---
    void loadPlugin (const juce::File& f, std::function<void (const juce::String&)> done = {}); // done("")=OK
    void unloadPlugin();
    void restartAfterFailure();       // recarga ruta + último estado tras una caída
    juce::String getStatus() const;   // texto para la franja de estado
    bool statusIsError() const;

    // --- Teclado (ratón / teclado del PC) y modo "mantener teclas" ---
    juce::MidiKeyboardState keyboardState;
    void setHoldKeys (bool on) noexcept     { holdKeys = on; }
    bool getHoldKeys() const noexcept       { return holdKeys.load(); }
    void releaseAllKeys() noexcept          { releaseAll = true; }
    bool isNoteHeld (int note) const noexcept { return (heldBits[(size_t) (note >> 5)].load() >> (note & 31)) & 1u; }

    // Grabación (instrumento solo, sin metrónomo), reproducción de tomas y metrónomo.
    s2t::Recorder recorder;
    // Para la grabación; `done(archivo, error)` se llama en el hilo de mensajes (tras convertir a MP3 si procede).
    void stopRecordingAndFinalize (std::function<void (const juce::File&, const juce::String&)> done);

    // ---- Asignación de controles MIDI (CC) a parámetros del instrumento cargado ----
    // Un CC (cualquier canal) mueve un parámetro; el CC asignado no llega al instrumento. Modo "aprender": el siguiente CC recibido se asigna.
    void startCcLearn (int slot) noexcept   { learnSlot = slot; }
    void cancelCcLearn() noexcept           { learnSlot = -1; }
    int getCcLearn() const noexcept         { return learnSlot.load(); }
    int getCcForSlot (int slot) const noexcept { for (int i = 0; i < 128; ++i) if (ccSlot[(size_t) i].load() == slot) return i; return -1; }
    void clearCcForSlot (int slot) noexcept { for (auto& c : ccSlot) if (c.load() == slot) c = -1; ++ccVersion; }
    void clearAllCc() noexcept              { for (auto& c : ccSlot) c = -1; learnSlot = -1; ++ccVersion; }
    uint32_t getCcVersion() const noexcept  { return ccVersion.load(); } // cambia al asignar/quitar (la ventana se refresca)
    InnerHost host;
    // Efecto: puentear (pasa la señal seca) y picos de entrada/salida para los medidores (el editor los lee y los baja)
    std::atomic<bool> bypass { false };
    std::atomic<float> inPeak { 0.0f }, outPeak { 0.0f };
    // ---- v1.3: ganancia de salida, mezcla (FX), filtro MIDI (transposición / rango / velocidad), ruedas en pantalla, pánico ----
    // Todo son atomics: la interfaz escribe y el hilo de audio lee. Valores neutros por defecto (los proyectos antiguos suenan igual).
    std::atomic<float> outGain { 1.0f }, mix { 1.0f };
    std::atomic<int> transpose { 0 }, lowKey { 0 }, highKey { 127 }, velCurve { 0 };
    std::atomic<int> uiPitch { 8192 }, uiMod { 0 };
    std::atomic<bool> uiSustain { false };
    void panic() noexcept { panicReq = true; releaseAll = true; }
    // Plugin guardado en el proyecto que ya no está en su sitio (carpeta movida, otro PC): la interfaz ofrece «Localizar…»
    bool isPluginMissing() const { return wantedPath.isNotEmpty() && ! juce::File (wantedPath).exists() && ! host.isLoaded() && ! host.isLoading(); }
    juce::String getMissingPath() const { return wantedPath; }
    void relocate (const juce::File& f);   // conserva el estado guardado y lo aplica al plugin nuevo
    static constexpr int kDelayLen = 1 << 17;          // retardo del bypass: se escribe SIEMPRE, así conmutar no deja huecos y la latencia sigue igual
    juce::AudioBuffer<float> bypassDelay;
    int bypassPos = 0;
    void markProjectDirty() { updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true)); } // tras cambiar de preset desde nuestra interfaz

private:
    void applyHold (juce::MidiBuffer& midi);
    void applyNoteMap (juce::MidiBuffer& midi);
    void injectControllers (juce::MidiBuffer& midi);
    void applyOutputGain (juce::AudioBuffer<float>& buffer);
    s2t::NoteMapper mapper;
    int lastPitch = 8192, lastMod = 0; bool lastSus = false;
    float lastGain = 1.0f, lastMix = 1.0f;
    juce::AudioBuffer<float> mixDry;     // señal seca retrasada (FX), reservada en prepareToPlay
    std::atomic<bool> panicReq { false };
    std::atomic<int> pendingProg { -1 }; // Program Change recibido por MIDI (se aplica en el hilo de mensajes)
    int bankMsb = 0;
    std::vector<juce::uint32> restartStamps; // reinicios automáticos recientes (máx. 3 por minuto)
    std::atomic<bool> holdKeys { false }, releaseAll { false };
    std::array<std::atomic<uint32_t>, 4> heldBits {};
    bool held[16][128] {};
    int heldCount = 0;
    juce::MidiBuffer holdScratch;
    void applyCc (juce::MidiBuffer& midi);
    void flushCc();
    std::array<std::atomic<int16_t>, 128> ccSlot;
    std::atomic<int> learnSlot { -1 };
    std::atomic<uint32_t> ccVersion { 0 };
    std::array<std::atomic<float>, InnerHost::kMaxParams> ccVal;
    std::array<std::atomic<bool>, InnerHost::kMaxParams> ccDirty;
    juce::AudioBuffer<float> wide; // salida multicanal del host antes de repartirla por buses
    int wideCap = 0;

    class Slot;
    void timerCallback() override { host.poll(); flushCc(); }
    void innerLoaded() override;
    void innerDied (const juce::String& why) override;
    void innerParamChanged (int slot, float v) override;
    void innerGesture (int slot, bool begin) override;
    void innerLatencyChanged (int samples) override;
    void innerNamesChanged() override { updateHostDisplay (ChangeDetails().withParameterInfoChanged (true)); }
    void applyWantedState();

    // Estado deseado: se conserva aunque el plugin no cargue (fichero movido, proceso caído...).
    juce::String wantedPath;
    juce::MemoryBlock wantedChunk;
    juce::String lastError;
    std::shared_ptr<bool> aliveToken = std::make_shared<bool> (true);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (S2TProcessor)
};
