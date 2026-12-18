#include "Lang.h"
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Config.h"
#include "Mp3Encoder.h"

// Parámetro "slot": el VST3 necesita una lista fija al arrancar, así que exponemos
// kMaxParams slots genéricos que se renombran según el plugin cargado.
class S2TProcessor::Slot : public juce::HostedAudioProcessorParameter
{
public:
    Slot (InnerHost& h, int i) : host (h), index (i) {}

    juce::String getParameterID() const override { return "slot" + juce::String (index); }
    juce::String getName (int maxLen) const override
    {
        auto n = host.getParamName (index);
        if (n.isEmpty() && index < host.getNumParams()) n = "Param " + juce::String (index + 1);
        return n.substring (0, maxLen);
    }
    juce::String getLabel() const override { return {}; }
    float getValue() const override { return value.load(); }
    void setValue (float v) override { value = v; host.pushParam (index, v); } // lo aplica process()
    float getDefaultValue() const override { return 0.0f; }
    juce::String getText (float v, int) const override { return index < host.getNumParams() ? juce::String (v, 3) : juce::String(); }
    float getValueForText (const juce::String& t) const override { return t.getFloatValue(); }
    bool isAutomatable() const override { return index < host.getNumParams(); }

    void setFromInner (float v) // cambio originado en el plugin real: avisa al DAW sin eco
    {
        value = v;
        sendValueChangedMessageToListeners (v);
    }

private:
    InnerHost& host;
    const int index;
    std::atomic<float> value { 0.0f };
};

S2TProcessor::S2TProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    for (int i = 0; i < InnerHost::kMaxParams; ++i)
        addParameter (new Slot (host, i));
    holdScratch.ensureSize (4096); // sin reservas en el hilo de audio
    host.addListener (this);
    startTimerHz (30);
}

S2TProcessor::~S2TProcessor()
{
    *aliveToken = false;
    stopTimer();
    host.removeListener (this);
}

void S2TProcessor::prepareToPlay (double sr, int block)
{
    host.prepare (sr, block);
    recorder.prepare (sr, block);
    setLatencySamples (host.getLatency());
}
void S2TProcessor::releaseResources() { host.release(); }

bool S2TProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
           && l.getMainInputChannelSet().isDisabled();
}

void S2TProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    keyboardState.processNextMidiBuffer (midi, 0, buffer.getNumSamples(), true); // ratón + teclado del PC
    applyHold (midi);
    host.process (buffer, midi, getPlayHead());
    recorder.process (buffer, getPlayHead()); // graba el instrumento y DESPUÉS mezcla metrónomo / reproducción
}

void S2TProcessor::stopRecordingAndFinalize (std::function<void (const juce::File&, const juce::String&)> done)
{
    const auto wav = recorder.stopRecording();
    if (wav == juce::File()) return;
    const auto& cfg = s2t::Config::get();
    if (! cfg.recMp3)
    {
        if (done) done (wav, {});
        return;
    }
    juce::Thread::launch ([wav, kbps = cfg.mp3Kbps, done]
    {
        juce::String err;
        const auto mp3 = wav.withFileExtension ("mp3");
        const bool ok = s2t::encodeMp3 (wav, mp3, kbps, err);
        if (ok) wav.deleteFile();
        juce::MessageManager::callAsync ([=] { if (done) done (ok ? mp3 : wav, ok ? juce::String() : err + s2t::tr (" Se conserva el WAV.")); });
    });
}

// Modo "mantener teclas": una nota queda sonando hasta que se vuelve a pulsar (o "Soltar todo").
// Vale para cualquier origen: ratón, teclado del PC o controlador MIDI externo.
void S2TProcessor::applyHold (juce::MidiBuffer& midi)
{
    const bool hold = holdKeys.load();
    const bool rel = releaseAll.exchange (false);
    if (! hold && ! rel && heldCount == 0) return; // camino rápido

    holdScratch.clear();
    if (rel || ! hold)
    {
        for (int ch = 0; ch < 16; ++ch)
            for (int n = 0; n < 128; ++n)
                if (held[ch][n]) { holdScratch.addEvent (juce::MidiMessage::noteOff (ch + 1, n), 0); held[ch][n] = false; }
        heldCount = 0;
    }

    for (const auto meta : midi)
    {
        if (! hold || meta.numBytes > 3) { holdScratch.addEvent (meta.data, meta.numBytes, meta.samplePosition); continue; }
        const auto msg = meta.getMessage();
        const int ch = msg.getChannel() - 1;
        if (msg.isNoteOn())
        {
            auto& h = held[ch][msg.getNoteNumber()];
            if (h) { holdScratch.addEvent (juce::MidiMessage::noteOff (ch + 1, msg.getNoteNumber()), meta.samplePosition); h = false; --heldCount; }
            else   { holdScratch.addEvent (meta.data, meta.numBytes, meta.samplePosition); h = true; ++heldCount; }
        }
        else if (! msg.isNoteOff())
            holdScratch.addEvent (meta.data, meta.numBytes, meta.samplePosition); // el resto pasa tal cual
    }
    midi.swapWith (holdScratch);

    std::array<uint32_t, 4> bits {};
    for (int ch = 0; ch < 16; ++ch)
        for (int n = 0; n < 128; ++n)
            if (held[ch][n]) bits[(size_t) (n >> 5)] |= 1u << (n & 31);
    for (size_t i = 0; i < 4; ++i) heldBits[i] = bits[i];
}

juce::AudioProcessorEditor* S2TProcessor::createEditor() { return new S2TEditor (*this); }

// ---------------------------------------------------------------- carga / estado

void S2TProcessor::loadPlugin (const juce::File& f, std::function<void (const juce::String&)> done)
{
    lastError = {};
    host.load (f, [this, alive = aliveToken, done] (const juce::String& err)
    {
        if (! *alive) return;
        lastError = err;
        if (err.isEmpty() && host.isLoaded())
        {
            wantedPath = host.getPath();
            wantedChunk.reset();
        }
        if (done) done (err);
    });
}

void S2TProcessor::unloadPlugin()
{
    host.unload();
    wantedPath = {};
    wantedChunk.reset();
    lastError = {};
}

void S2TProcessor::restartAfterFailure()
{
    if (wantedPath.isEmpty()) return;
    juce::MemoryBlock last;
    host.getState (last); // tras una caída devuelve el último estado conocido
    if (last.getSize() > 0) wantedChunk = last;
    lastError = {};
    applyWantedState();
}

juce::String S2TProcessor::getStatus() const
{
    if (host.isLoaded())
        return host.getName() + s2t::tr ("   ·   latencia: ") + juce::String (host.getLatency()) + s2t::tr (" muestras");
    if (lastError.isNotEmpty()) return lastError.upToFirstOccurrenceOf ("\n", false, false);
    return s2t::tr ("Sin plugin: usa Archivo ▸ Abrir…, la lista lateral o arrastra un .vst3 aquí");
}

bool S2TProcessor::statusIsError() const { return ! host.isLoaded() && lastError.isNotEmpty(); }

void S2TProcessor::innerLoaded()
{
    JUCE_ASSERT_MESSAGE_THREAD
    for (int i = 0; i < InnerHost::kMaxParams; ++i)
        if (auto* s = dynamic_cast<Slot*> (getParameters()[i]))
            s->setFromInner (i < host.getNumParams() ? host.getParamValue (i) : 0.0f);

    setLatencySamples (host.getLatency()); // informa al DAW de la latencia del plugin
    updateHostDisplay (ChangeDetails().withParameterInfoChanged (true).withLatencyChanged (true));
}

void S2TProcessor::innerDied (const juce::String& why)
{
    lastError = why + s2t::tr (" Salida en silencio. Archivo ▸ Reiniciar proceso para recuperarlo.");
    setLatencySamples (0);
}

void S2TProcessor::innerLatencyChanged (int samples)
{
    setLatencySamples (samples);
    updateHostDisplay (ChangeDetails().withLatencyChanged (true));
}

void S2TProcessor::innerParamChanged (int slot, float v)
{
    if (auto* s = dynamic_cast<Slot*> (getParameters()[slot])) s->setFromInner (v);
}

void S2TProcessor::innerGesture (int slot, bool begin)
{
    if (auto* p = getParameters()[slot])
    {
        if (begin) p->beginChangeGesture(); else p->endChangeGesture();
    }
}

void S2TProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    if (wantedPath.isNotEmpty() && host.getPath() == wantedPath)
    {
        juce::MemoryBlock live;
        host.getState (live);
        if (live.getSize() > 0) wantedChunk = live;
    }

    juce::XmlElement xml ("S2T");
    xml.setAttribute ("path", wantedPath);
    xml.setAttribute ("chunk", wantedChunk.toBase64Encoding());
    xml.setAttribute ("hold", holdKeys.load());
    xml.setAttribute ("metro", recorder.metroOn.load());
    xml.setAttribute ("bpm", recorder.bpm.load());
    xml.setAttribute ("beats", recorder.beats.load());
    xml.setAttribute ("mvol", (double) recorder.volume.load());
    xml.setAttribute ("countin", recorder.countIn.load());
    xml.setAttribute ("sync", recorder.syncDaw.load());
    copyXmlToBinary (xml, dest);
}

void S2TProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName ("S2T")) return;

    holdKeys = xml->getBoolAttribute ("hold", false);
    recorder.metroOn = xml->getBoolAttribute ("metro", false);
    recorder.bpm = juce::jlimit (20, 300, xml->getIntAttribute ("bpm", 120));
    recorder.beats = juce::jlimit (1, 16, xml->getIntAttribute ("beats", 4));
    recorder.volume = (float) xml->getDoubleAttribute ("mvol", 0.6);
    recorder.countIn = xml->getBoolAttribute ("countin", false);
    recorder.syncDaw = xml->getBoolAttribute ("sync", false);
    wantedPath = xml->getStringAttribute ("path");
    wantedChunk.reset();
    wantedChunk.fromBase64Encoding (xml->getStringAttribute ("chunk"));

    if (juce::MessageManager::getInstance()->isThisTheMessageThread())
        applyWantedState();
    else
        juce::MessageManager::callAsync ([this, alive = aliveToken] { if (*alive) applyWantedState(); });
}

void S2TProcessor::applyWantedState()
{
    if (wantedPath.isEmpty()) { host.unload(); lastError = {}; return; }

    if (host.isLoaded() && host.getPath() == wantedPath)
    {
        if (wantedChunk.getSize() > 0) host.setState (wantedChunk.getData(), (int) wantedChunk.getSize());
        return;
    }

    host.load (juce::File (wantedPath), [this, alive = aliveToken, path = wantedPath, chunk = wantedChunk] (const juce::String& err)
    {
        if (! *alive) return;
        lastError = err;
        wantedPath = path;     // se conserva aunque falle (fichero movido): se guardará de nuevo en el proyecto
        wantedChunk = chunk;
        if (err.isEmpty() && host.isLoaded())
        {
            wantedPath = host.getPath();
            if (chunk.getSize() > 0) host.setState (chunk.getData(), (int) chunk.getSize());
        }
    });
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new S2TProcessor(); }
