#include "Lang.h"
#include "Recorder.h"
#include "Config.h"
#include "Mp3Encoder.h"

namespace s2t
{
Recorder::Recorder()
{
    formats.registerBasicFormats(); // WAV, MP3 (decodificador de JUCE), etc.
    writerThread.startThread();
    readThread.startThread();
}

Recorder::~Recorder()
{
    stopPlayback();
    stopRecording();
    transport.setSource (nullptr);
    writerThread.stopThread (2000);
    readThread.stopThread (2000);
}

void Recorder::prepare (double sr, int maxBlock)
{
    sampleRate = sr;
    blockSize = juce::jmax (1, maxBlock);
    transport.prepareToPlay (blockSize, sr);
    playBuf.setSize (2, blockSize);
}

// ---------------------------------------------------------------- audio

void Recorder::mixMetronome (juce::AudioBuffer<float>& buf, int from, double bpmNow)
{
    const double spb = sampleRate * 60.0 / juce::jlimit (20.0, 300.0, bpmNow);
    const int nBeats = juce::jlimit (1, 16, beats.load());
    const float vol = volume.load();
    const int clickLen = (int) (sampleRate * 0.035);
    const int n = buf.getNumSamples();

    for (int i = from; i < n; ++i)
    {
        if (phase >= spb)
        {
            phase -= spb;
            clickPos = 0;
            clickFreq = (beat % nBeats == 0) ? 1700.0f : 1100.0f; // acento en el primer tiempo
            ++beat;
        }
        phase += 1.0;

        if (clickPos >= 0)
        {
            if (clickPos >= clickLen) clickPos = -1;
            else
            {
                const float env = std::exp (-(float) clickPos / (float) (clickLen * 0.25f));
                const float s = std::sin (juce::MathConstants<float>::twoPi * clickFreq * (float) clickPos / (float) sampleRate) * env * vol * 0.6f;
                for (int c = 0; c < juce::jmin (2, buf.getNumChannels()); ++c) buf.getWritePointer (c)[i] += s; // solo la salida principal
                ++clickPos;
            }
        }
    }
}

void Recorder::process (juce::AudioBuffer<float>& buf, juce::AudioPlayHead* ph)
{
    const int n = buf.getNumSamples();

    double bpmNow = bpm.load();
    bool hostPlaying = true;
    if (syncDaw.load() && ph != nullptr)
        if (auto pos = ph->getPosition())
        {
            if (auto b = pos->getBpm()) bpmNow = *b;
            hostPlaying = pos->getIsPlaying();
        }

    // 1) Grabación: solo el audio del instrumento (antes de mezclar metrónomo / reproducción).
    int skip = 0;
    const auto cin = countInRemaining.load();
    if (cin > 0)
    {
        skip = (int) juce::jmin ((juce::int64) n, cin);
        countInRemaining = cin - skip;
    }
    if (recording.load() && skip < n && buf.getNumChannels() >= 2)
    {
        const juce::SpinLock::ScopedTryLockType sl (recLock);
        if (sl.isLocked() && writer != nullptr)
        {
            const float* ptrs[2] = { buf.getReadPointer (0) + skip, buf.getReadPointer (1) + skip };
            if (! writer->write (ptrs, n - skip)) overrun = true; // el disco no da abasto
            recordedSamples += n - skip;
        }
    }

    // 2) Metrónomo (si está activado, o durante la cuenta previa)
    const bool click = (cin > 0) || (metroOn.load() && hostPlaying);
    if (click)
    {
        if (! wasOn || metroReset.exchange (false))
        {
            phase = sampleRate * 60.0 / juce::jlimit (20.0, 300.0, bpmNow); // clic inmediato en el primer tiempo
            beat = 0;
            clickPos = -1;
        }
        mixMetronome (buf, 0, bpmNow);
    }
    wasOn = click;

    // 3) Reproducción de una toma
    if (transport.isPlaying() && n <= playBuf.getNumSamples())
    {
        juce::AudioSourceChannelInfo info (&playBuf, 0, n);
        transport.getNextAudioBlock (info);
        for (int c = 0; c < juce::jmin (2, buf.getNumChannels()); ++c)
            buf.addFrom (c, 0, playBuf, c, 0, n);
    }
}

// ---------------------------------------------------------------- grabar

juce::File Recorder::recordingsDir()
{
    auto d = Config::get().dir().getChildFile ("Recordings");
    d.createDirectory();
    return d;
}

juce::Array<juce::File> Recorder::listTakes()
{
    auto files = recordingsDir().findChildFiles (juce::File::findFiles, false, "*.wav;*.mp3");
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
               { return a.getLastModificationTime() > b.getLastModificationTime(); });
    return files;
}

bool Recorder::startRecording (juce::String& error)
{
    if (recording.load()) return true;
    const auto file = recordingsDir().getChildFile ("Grabacion_" + juce::Time::getCurrentTime().formatted ("%Y%m%d_%H%M%S") + ".wav");

    std::unique_ptr<juce::OutputStream> os = file.createOutputStream();
    if (os == nullptr) { error = s2t::tr ("No se puede escribir en ") + file.getParentDirectory().getFullPathName(); return false; }

    juce::WavAudioFormat wav;
    auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (sampleRate).withNumChannels (2).withBitsPerSample (24));
    if (w == nullptr) { error = s2t::tr ("No se pudo crear el WAV."); return false; }

    auto threaded = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (w.release(), writerThread, 1 << 17);
    recordedSamples = 0;
    overrun = false;
    currentFile = file;

    if (countIn.load()) // un compás de clics antes de empezar a grabar
    {
        const double spb = sampleRate * 60.0 / juce::jlimit (20.0, 300.0, (double) bpm.load());
        countInRemaining = (juce::int64) (spb * juce::jlimit (1, 16, beats.load()));
        metroReset = true;
    }
    { const juce::SpinLock::ScopedLockType sl (recLock); writer = std::move (threaded); }
    recording = true;
    return true;
}

juce::File Recorder::stopRecording()
{
    if (! recording.exchange (false)) return {};
    countInRemaining = 0;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> w;
    { const juce::SpinLock::ScopedLockType sl (recLock); w = std::move (writer); }
    w.reset(); // vacía el disco y cierra el archivo
    return currentFile;
}

// ---------------------------------------------------------------- reproducir

bool Recorder::play (const juce::File& take, juce::String& error)
{
    stopPlayback();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (take));
    if (reader == nullptr) { error = s2t::tr ("No se pudo abrir la toma: ") + take.getFileName(); return false; }
    const double srcRate = reader->sampleRate;
    auto src = std::make_unique<juce::AudioFormatReaderSource> (reader.release(), true);
    transport.setSource (src.get(), 1 << 16, &readThread, srcRate);
    readerSource = std::move (src);
    transport.setPosition (0.0);
    transport.start();
    return true;
}

void Recorder::stopPlayback()
{
    transport.stop();
    transport.setSource (nullptr);
    readerSource.reset();
}

// ---------------------------------------------------------------- exportar

void Recorder::exportTake (const juce::File& src, const juce::File& dst, int mp3Kbps, std::function<void (const juce::String&)> done)
{
    juce::Thread::launch ([src, dst, mp3Kbps, done]
    {
        juce::String err;
        const bool toMp3 = dst.hasFileExtension ("mp3");
        const bool srcIsMp3 = src.hasFileExtension ("mp3");

        if (toMp3 == srcIsMp3)
        {
            if (src != dst && ! src.copyFileTo (dst)) err = s2t::tr ("No se pudo copiar el archivo.");
        }
        else if (toMp3)
            encodeMp3 (src, dst, mp3Kbps, err);
        else // MP3 -> WAV
        {
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (src));
            std::unique_ptr<juce::OutputStream> os = dst.createOutputStream();
            if (rd == nullptr || os == nullptr) err = s2t::tr ("No se pudo convertir a WAV.");
            else
            {
                juce::WavAudioFormat wav;
                auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (rd->sampleRate)
                                                      .withNumChannels ((int) rd->numChannels).withBitsPerSample (24));
                if (w == nullptr || ! w->writeFromAudioReader (*rd, 0, -1)) err = s2t::tr ("No se pudo convertir a WAV.");
            }
        }
        juce::MessageManager::callAsync ([done, err] { if (done) done (err); });
    });
}
}
