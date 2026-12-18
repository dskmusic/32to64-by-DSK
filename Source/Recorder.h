#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>

namespace s2t
{
// Grabación (WAV 24 bits), reproducción de tomas y metrónomo.
// El metrónomo y la reproducción se mezclan DESPUÉS de grabar: nunca entran en la grabación.
class Recorder
{
public:
    Recorder();
    ~Recorder();

    void prepare (double sampleRate, int maxBlock);
    // Hilo de audio: `buf` ya contiene el audio del instrumento. Sin reservas.
    void process (juce::AudioBuffer<float>& buf, juce::AudioPlayHead* ph);

    // ---- metrónomo (cualquier hilo) ----
    std::atomic<bool> metroOn { false }, countIn { false }, syncDaw { false };
    std::atomic<int> bpm { 120 }, beats { 4 };
    std::atomic<float> volume { 0.6f };

    // ---- grabación (hilo de mensajes) ----
    bool startRecording (juce::String& error);   // con "cuenta previa" la grabación arranca tras 1 compás
    juce::File stopRecording();                  // devuelve el WAV (vacío si no se grababa)
    bool isRecording() const noexcept            { return recording.load(); }
    bool isCountingIn() const noexcept           { return countInRemaining.load() > 0; }
    double recordSeconds() const noexcept        { return sampleRate > 0 ? (double) recordedSamples.load() / sampleRate : 0.0; }
    bool hadOverrun() const noexcept             { return overrun.load(); }

    // ---- reproducción de tomas (hilo de mensajes) ----
    bool play (const juce::File& take, juce::String& error);
    void stopPlayback();
    bool isPlaying() const noexcept              { return transport.isPlaying() && ! transport.hasStreamFinished(); }
    double playPosition() const noexcept         { return transport.getCurrentPosition(); }
    double playLength() const noexcept           { return transport.getLengthInSeconds(); }
    void setPlayPosition (double s)              { transport.setPosition (s); }

    // ---- archivos ----
    static juce::File recordingsDir();
    static juce::Array<juce::File> listTakes();   // más recientes primero
    // Convierte/copia `src` a `dst` (.wav o .mp3 según la extensión) en un hilo; `done("")` en el hilo de mensajes.
    static void exportTake (const juce::File& src, const juce::File& dst, int mp3Kbps, std::function<void (const juce::String&)> done);

private:
    void mixMetronome (juce::AudioBuffer<float>& buf, int from, double bpmNow);

    double sampleRate = 44100.0;
    int blockSize = 512;

    // grabación
    juce::TimeSliceThread writerThread { "s2t-rec" };
    juce::SpinLock recLock;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;
    std::atomic<bool> recording { false }, overrun { false };
    std::atomic<juce::int64> recordedSamples { 0 }, countInRemaining { 0 };
    juce::File currentFile;

    // metrónomo (solo hilo de audio)
    std::atomic<bool> metroReset { true };
    bool wasOn = false;
    double phase = 0.0;
    int beat = 0, clickPos = -1;
    float clickFreq = 1000.0f;

    // reproducción
    juce::TimeSliceThread readThread { "s2t-read" };
    juce::AudioFormatManager formats;
    std::unique_ptr<juce::AudioFormatReaderSource> readerSource;
    juce::AudioTransportSource transport;
    juce::AudioBuffer<float> playBuf;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Recorder)
};
}
