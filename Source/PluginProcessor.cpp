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

// Salida principal estéreo (activa) + 7 salidas estéreo opcionales (desactivadas por defecto: el DAW las activa si las quieres).
juce::AudioProcessor::BusesProperties S2TProcessor::makeBuses()
{
    auto b = BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true);
    if (s2t::kFx) return b.withInput ("Input", juce::AudioChannelSet::stereo(), true); // efecto: una entrada y una salida estéreo
    for (int i = 2; i <= InnerHost::kMaxPairs; ++i)
        b = b.withOutput ("Output " + juce::String (i), juce::AudioChannelSet::stereo(), false);
    return b;
}

S2TProcessor::S2TProcessor()
    : AudioProcessor (makeBuses())
{
    for (int i = 0; i < InnerHost::kMaxParams; ++i)
        addParameter (new Slot (host, i));
    holdScratch.ensureSize (4096); // sin reservas en el hilo de audio
    for (auto& c : ccSlot) c = -1;
    for (auto& d : ccDirty) d = false;
    for (auto& v : ccVal) v = 0.0f;
    host.setFxMode (s2t::kFx);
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
    int top = 0; // índice de la última salida estéreo activa (pueden quedar huecos: salida 2 apagada y 3 encendida)
    for (int i = 1; i < getBusCount (false); ++i) if (getBus (false, i)->isEnabled()) top = i;
    host.setOutputPairs (top + 1);
    if (s2t::kFx) { bypassDelay.setSize (2, kDelayLen); bypassDelay.clear(); bypassPos = 0; }
    wideCap = juce::jmax (block, 8192);
    wide.setSize (2 * InnerHost::kMaxPairs, wideCap); // sin reservas en el hilo de audio
    host.prepare (sr, block);
    recorder.prepare (sr, block);
    setLatencySamples (host.getLatency());
}
void S2TProcessor::releaseResources() { host.release(); }

bool S2TProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    if (s2t::kFx) // efecto: entrada y salida iguales, estéreo o mono
        return l.getMainInputChannelSet() == l.getMainOutputChannelSet()
            && (l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo() || l.getMainOutputChannelSet() == juce::AudioChannelSet::mono());
    if (l.getMainOutputChannelSet() != juce::AudioChannelSet::stereo() || ! l.getMainInputChannelSet().isDisabled()) return false;
    for (int i = 1; i < l.outputBuses.size(); ++i)
        if (! l.outputBuses.getReference (i).isDisabled() && l.outputBuses.getReference (i) != juce::AudioChannelSet::stereo()) return false;
    return true;
}

void S2TProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    if (s2t::kFx)
    {
        const int n = buffer.getNumSamples();
        auto peak = [&] { float p = 0; for (int c = 0; c < buffer.getNumChannels(); ++c) p = juce::jmax (p, buffer.getMagnitude (c, 0, n)); return p; };
        inPeak = juce::jmax (inPeak.load(), peak());
        applyCc (midi);
        // El bypass conserva la latencia del efecto (si no, la pista se adelantaría respecto a lo que compensa el DAW):
        // la entrada se guarda siempre en un anillo y, puenteado, se emite retrasada la latencia que se informó.
        const int mask = kDelayLen - 1, ch = juce::jmin (2, buffer.getNumChannels());
        if (bypassDelay.getNumChannels() >= ch && n < kDelayLen / 2)
        {
            for (int c = 0; c < ch; ++c)
                for (int i = 0; i < n; ++i) bypassDelay.setSample (c, (bypassPos + i) & mask, buffer.getSample (c, i));
            if (bypass.load())
            {
                const int lat = juce::jlimit (0, kDelayLen / 2, getLatencySamples());
                for (int c = 0; c < ch; ++c)
                    for (int i = 0; i < n; ++i) buffer.setSample (c, i, bypassDelay.getSample (c, (bypassPos + i - lat) & mask));
            }
            bypassPos = (bypassPos + n) & mask;
        }
        if (! bypass.load()) host.process (buffer, midi, getPlayHead());
        outPeak = juce::jmax (outPeak.load(), peak());
        recorder.process (buffer, getPlayHead()); // graba la salida procesada
        return;
    }
    keyboardState.processNextMidiBuffer (midi, 0, buffer.getNumSamples(), true); // ratón + teclado del PC
    applyHold (midi);
    applyCc (midi);
    int top = 0;
    for (int i = 1; i < getBusCount (false); ++i) if (getBus (false, i)->isEnabled()) top = i;
    const int n = buffer.getNumSamples();
    if (top == 0 || n > wideCap)
        host.process (buffer, midi, getPlayHead());
    else
    {
        // Varias salidas: el host rellena 2*(top+1) canales y se reparten por bus (los buses apagados no reciben nada).
        wide.setSize (2 * (top + 1), n, false, false, true);
        host.process (wide, midi, getPlayHead());
        for (int i = 0; i <= top; ++i)
            if (getBus (false, i)->isEnabled())
            {
                auto bb = getBusBuffer (buffer, false, i);
                for (int c = 0; c < bb.getNumChannels(); ++c) bb.copyFrom (c, 0, wide, 2 * i + c, 0, n);
            }
    }
    recorder.process (buffer, getPlayHead()); // graba el instrumento y DESPUÉS mezcla metrónomo / reproducción
}

// CC -> parámetro. Hilo de audio: sin bloqueos ni reservas (el reparto a la interfaz lo hace flushCc en el hilo de mensajes).
void S2TProcessor::applyCc (juce::MidiBuffer& midi)
{
    auto isCc = [] (const juce::MidiMessageMetadata& m) { return m.numBytes == 3 && (m.data[0] & 0xF0) == 0xB0; };
    const int learn = learnSlot.load();
    bool any = false;
    for (const auto m : midi)
        if (isCc (m) && (learn >= 0 || ccSlot[(size_t) m.data[1]].load() >= 0)) { any = true; break; }
    if (! any) return;

    holdScratch.clear();
    for (const auto m : midi)
    {
        if (isCc (m))
        {
            const int cc = m.data[1];
            const float v = (float) m.data[2] / 127.0f;
            if (const int l = learnSlot.load(); l >= 0)
            {
                for (auto& c : ccSlot) if (c.load() == l) c = -1; // un parámetro, un CC
                ccSlot[(size_t) cc] = (int16_t) l;
                learnSlot = -1;
                ++ccVersion;
            }
            if (const int sl = ccSlot[(size_t) cc].load(); sl >= 0)
            {
                host.pushParam (sl, v);
                ccVal[(size_t) sl] = v; ccDirty[(size_t) sl] = true;
                continue; // el CC asignado no llega al instrumento
            }
        }
        holdScratch.addEvent (m.data, m.numBytes, m.samplePosition);
    }
    midi.swapWith (holdScratch);
}

// Hilo de mensajes (30 Hz): refleja en el DAW los parámetros movidos por CC.
void S2TProcessor::flushCc()
{
    for (int i = 0; i < InnerHost::kMaxParams; ++i)
        if (ccDirty[(size_t) i].exchange (false))
            if (auto* s = dynamic_cast<Slot*> (getParameters()[i])) s->setFromInner (ccVal[(size_t) i].load());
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
    clearAllCc(); // las asignaciones pertenecen al instrumento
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

    // VST2 sin categoría: si el plugin se declara instrumento se recuerda (la lista de efectos lo oculta). Lo contrario no se guarda:
    // muchos VST2 instrumento no marcan "synth" y desaparecerían de la lista de instrumentos.
    if (host.getPluginIsInstrument() == 1)
    {
        auto& cfg = s2t::Config::get();
        for (auto& p : cfg.plugins)
            if (p.path == host.getPath() && p.instrument == -1) { p.instrument = 1; cfg.save(); cfg.sendChangeMessage(); break; }
    }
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
    for (int i = 0; i < 128; ++i)
        if (const int sl = ccSlot[(size_t) i].load(); sl >= 0)
        {
            auto* m = xml.createNewChildElement ("CC");
            m->setAttribute ("cc", i); m->setAttribute ("slot", sl);
        }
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
    for (auto& c : ccSlot) c = -1;
    for (auto* m : xml->getChildWithTagNameIterator ("CC"))
        if (juce::isPositiveAndBelow (m->getIntAttribute ("cc", -1), 128) && juce::isPositiveAndBelow (m->getIntAttribute ("slot", -1), InnerHost::kMaxParams))
            ccSlot[(size_t) m->getIntAttribute ("cc")] = (int16_t) m->getIntAttribute ("slot");
    ++ccVersion;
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
