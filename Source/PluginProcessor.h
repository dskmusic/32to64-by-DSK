#pragma once
#include "InnerHost.h"
#include "Recorder.h"

class S2TProcessor : public juce::AudioProcessor,
                     private InnerHost::Listener,
                     private juce::Timer
{
public:
    S2TProcessor();
    ~S2TProcessor() override;

    // --- AudioProcessor ---
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "32to64"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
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

    InnerHost host;

private:
    void applyHold (juce::MidiBuffer& midi);
    std::atomic<bool> holdKeys { false }, releaseAll { false };
    std::array<std::atomic<uint32_t>, 4> heldBits {};
    bool held[16][128] {};
    int heldCount = 0;
    juce::MidiBuffer holdScratch;

    class Slot;
    void timerCallback() override { host.poll(); }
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
