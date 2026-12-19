#pragma once
// Alojamiento mínimo de plugins VST2 (.dll) para el proceso externo (32 y 64 bits).
//
// No usa el SDK de Steinberg ni el alojamiento VST2 de JUCE (que necesita sus cabeceras): la interfaz binaria
// VST2 (struct AEffect, códigos de operación, eventos MIDI) está redefinida aquí a mano, solo lo imprescindible
// para un INSTRUMENTO: audio de salida, MIDI de entrada, parámetros, editor, estado (chunk) y latencia.
// Se comprueba cargando plugins reales (ver tests). ponytail: no hay soporte de efectos con entrada ni multi-salida
// más allá de las 2 primeras salidas, ni VstSpeakerArrangement.
#include <juce_audio_utils/juce_audio_utils.h>
#include <cstdint>

#include "Vst2Abi.h"

namespace s2t::vst2
{
class Instance;
inline Instance* gCurrent = nullptr; // un único plugin por proceso externo

class Param : public juce::AudioProcessorParameter
{
public:
    Param (Instance& o, int i) : owner (o), index (i) {}
    float getValue() const override;
    void setValue (float v) override;
    float getDefaultValue() const override { return 0.0f; }
    juce::String getName (int maxLen) const override;
    juce::String getLabel() const override { return {}; }
    juce::String getText (float v, int) const override { return juce::String (v, 3); }
    float getValueForText (const juce::String& t) const override { return t.getFloatValue(); }
    void notify (float v) { sendValueChangedMessageToListeners (v); }
private:
    Instance& owner;
    const int index;
};

class Instance : public juce::AudioPluginInstance
{
public:
    // Carga la DLL y abre el plugin. Devuelve nullptr (y rellena `error`) si no es un VST2 válido.
    static std::unique_ptr<Instance> load (const juce::File& file, double sr, int block, juce::String& error)
    {
        std::unique_ptr<Instance> inst (new Instance (file));
        gCurrent = inst.get();
        inst->lib = std::make_unique<juce::DynamicLibrary>();
        if (! inst->lib->open (file.getFullPathName())) { error = "No se pudo cargar la DLL: " + file.getFullPathName(); return nullptr; }

        using Entry = AEffect* (S2T_VSTCALL*) (HostCallback);
        auto entry = (Entry) inst->lib->getFunction ("VSTPluginMain");
        if (entry == nullptr) entry = (Entry) inst->lib->getFunction ("main");
        if (entry == nullptr) { error = "La DLL no exporta un punto de entrada VST2."; return nullptr; }

        inst->fx = entry (&Instance::hostCallback);
        if (inst->fx == nullptr || inst->fx->magic != kMagic) { error = "La DLL no es un plugin VST2 válido."; return nullptr; }
        inst->fx->user = inst.get();
        inst->sampleRate = sr; inst->blockSize = block;
        inst->dispatch (effOpen);
        inst->dispatch (effSetSampleRate, 0, 0, nullptr, (float) sr);
        inst->dispatch (effSetBlockSize, 0, block);

        const auto& f = *inst->fx;
        if (f.processReplacing == nullptr && f.process == nullptr) { error = "El plugin no tiene función de proceso."; return nullptr; }
        inst->replacing = f.processReplacing != nullptr && (f.flags & (1 << 4)) != 0;
        for (int i = 0; i < f.numParams; ++i)
        {
            auto* p = new Param (*inst, i);
            inst->params.push_back (p);
            inst->juce::AudioProcessor::addParameter (p);
        }
        char buf[256] = {};
        inst->dispatch (effGetEffectName, 0, 0, buf);
        inst->name = juce::String (buf).trim();
        if (inst->name.isEmpty()) inst->name = file.getFileNameWithoutExtension();
        inst->setLatencySamples (f.initialDelay);
        inst->zeroIn.assign ((size_t) juce::jmax (1, f.numInputs), std::vector<float> ((size_t) 8192, 0.0f));
        inst->extraOut.assign ((size_t) juce::jmax (1, f.numOutputs), std::vector<float> ((size_t) 8192, 0.0f));
        inst->inPtrs.resize ((size_t) juce::jmax (1, f.numInputs));
        inst->outPtrs.resize ((size_t) juce::jmax (2, f.numOutputs));
        inst->eventMem.resize (sizeof (Events) + sizeof (void*) * 1024);
        inst->midiEvents.resize (1024);
        return inst;
    }

    ~Instance() override
    {
        if (fx != nullptr) dispatch (effClose);
        if (gCurrent == this) gCurrent = nullptr;
    }

    intptr_t dispatch (int32_t op, int32_t idx = 0, intptr_t val = 0, void* ptr = nullptr, float opt = 0.0f) const
    {
        return fx != nullptr ? fx->dispatcher (fx, op, idx, val, ptr, opt) : 0;
    }

    AEffect* effect() const noexcept { return fx; }
    void setEditorSize (int w, int h);

    // ---- AudioProcessor ----
    const juce::String getName() const override { return name; }
    void prepareToPlay (double sr, int bs) override
    {
        sampleRate = sr; blockSize = juce::jmin (bs, 8192);
        dispatch (effSetSampleRate, 0, 0, nullptr, (float) sr);
        dispatch (effSetBlockSize, 0, blockSize);
        dispatch (effMainsChanged, 0, 1);
        dispatch (effStartProcess);
        setLatencySamples (fx->initialDelay);
    }
    void releaseResources() override { dispatch (effStopProcess); dispatch (effMainsChanged, 0, 0); }

    void processBlock (juce::AudioBuffer<float>& buf, juce::MidiBuffer& midi) override
    {
        const int n = juce::jmin (buf.getNumSamples(), 8192);
        const int nOut = juce::jmax (1, fx->numOutputs), nIn = juce::jmax (1, fx->numInputs);

        // MIDI -> eventos VST2 (memoria reservada de antemano)
        int count = 0;
        auto* ev = reinterpret_cast<Events*> (eventMem.data());
        for (const auto m : midi)
        {
            if (count >= 1024) break;
            const auto msg = m.getMessage();
            if (msg.getRawDataSize() > 3 || msg.isSysEx()) continue;
            auto& e = midiEvents[(size_t) count];
            e = {};
            e.type = 1; e.byteSize = (int32_t) sizeof (MidiEvent); e.deltaFrames = juce::jlimit (0, n - 1, m.samplePosition);
            std::memcpy (e.midiData, msg.getRawData(), (size_t) msg.getRawDataSize());
            ev->events[count] = &e;
            ++count;
        }
        if (count > 0) { ev->numEvents = count; ev->reserved = 0; dispatch (effProcessEvents, 0, 0, ev); }

        // Entradas: copia del audio recibido (si no hay, silencio). No se procesa "in place": muchos VST2 antiguos fallan con entrada = salida.
        for (int i = 0; i < nIn; ++i)
        {
            auto& in = zeroIn[(size_t) i];
            if (i < buf.getNumChannels() && fx->numInputs > 0) std::memcpy (in.data(), buf.getReadPointer (i), sizeof (float) * (size_t) n);
            else std::fill (in.begin(), in.begin() + n, 0.0f);
            inPtrs[(size_t) i] = in.data();
        }
        for (int i = 0; i < nOut; ++i)
        {
            if (i < buf.getNumChannels()) { std::fill (buf.getWritePointer (i), buf.getWritePointer (i) + n, 0.0f); outPtrs[(size_t) i] = buf.getWritePointer (i); }
            else outPtrs[(size_t) i] = extraOut[(size_t) i].data();
        }
        if (replacing) fx->processReplacing (fx, inPtrs.data(), outPtrs.data(), n);
        else           fx->process (fx, inPtrs.data(), outPtrs.data(), n); // plugins antiguos: acumulan sobre la salida (ya a cero)
        if (nOut == 1 && buf.getNumChannels() > 1) buf.copyFrom (1, 0, buf, 0, 0, n); // mono -> estéreo
        midi.clear();
    }

    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool hasEditor() const override { return (fx->flags & flagHasEditor) != 0; }
    juce::AudioProcessorEditor* createEditor() override;
    int getNumPrograms() override { return juce::jmax (1, fx->numPrograms); }
    int getCurrentProgram() override { return (int) dispatch (effGetProgram); }
    void setCurrentProgram (int i) override
    {
        if (! juce::isPositiveAndBelow (i, fx->numPrograms)) return;
        dispatch (effBeginSetProgram); dispatch (effSetProgram, 0, i); dispatch (effEndSetProgram);
        for (auto* p : params) p->notify (p->getValue()); // los parámetros cambian con el preset
    }
    // Nombre del preset i SIN cambiar de preset (cambiarlo para leerlo borraría las ediciones). Vacío si el plugin no lo ofrece.
    const juce::String getProgramName (int i) override
    {
        char buf[256] = {};
        if (dispatch (effGetProgramNameIndexed, i, 0, buf) != 0) return juce::String::fromUTF8 (buf).trim();
        return {};
    }
    int numVst2Outputs() const noexcept { return fx != nullptr ? fx->numOutputs : 0; }
    int numVst2Inputs() const noexcept  { return fx != nullptr ? fx->numInputs : 0; }
    bool isSynth() const noexcept       { return fx != nullptr && (fx->flags & flagIsSynth) != 0; }
    void changeProgramName (int, const juce::String&) override {}

    // Estado: chunk del plugin si lo soporta; si no, el valor de todos los parámetros.
    void getStateInformation (juce::MemoryBlock& out) override
    {
        juce::MemoryOutputStream os (out, false);
        if (fx->flags & flagProgramChunks)
        {
            void* data = nullptr;
            const auto size = dispatch (effGetChunk, 0, 0, &data);
            if (size > 0 && data != nullptr)
            {
                os.writeInt (0x43563253); os.writeByte (1); os.write (data, (size_t) size);
                return;
            }
        }
        os.writeInt (0x43563253); os.writeByte (2);
        for (int i = 0; i < fx->numParams; ++i) os.writeFloat (fx->getParameter (fx, i));
    }
    void setStateInformation (const void* data, int size) override
    {
        if (size < 5) return;
        juce::MemoryInputStream is (data, (size_t) size, false);
        if (is.readInt() != 0x43563253) return;
        const auto kind = is.readByte();
        if (kind == 1)
            dispatch (effSetChunk, 0, size - 5, (void*) ((const char*) data + 5));
        else
            for (int i = 0; i < fx->numParams && ! is.isExhausted(); ++i) fx->setParameter (fx, i, is.readFloat());
        for (auto* p : params) p->notify (p->getValue());
    }

    void fillInPluginDescription (juce::PluginDescription& d) const override
    {
        d.name = name; d.pluginFormatName = "VST"; d.fileOrIdentifier = file.getFullPathName();
        d.isInstrument = (fx->flags & flagIsSynth) != 0;
        d.numInputChannels = fx->numInputs; d.numOutputChannels = fx->numOutputs;
    }

    int editorW = 0, editorH = 0;
    juce::Component::SafePointer<juce::AudioProcessorEditor> editor;

private:
    explicit Instance (const juce::File& f)
        : juce::AudioPluginInstance (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)), file (f) {}

    static intptr_t S2T_VSTCALL hostCallback (AEffect* e, int32_t op, int32_t index, intptr_t value, void* ptr, float opt)
    {
        auto* self = gCurrent;
        switch (op)
        {
            case amVersion:         return 2400;
            case amCurrentId:       return self != nullptr && self->fx != nullptr ? self->fx->uniqueID : 0;
            case amGetSampleRate:   return self != nullptr ? (intptr_t) self->sampleRate : 44100;
            case amGetBlockSize:    return self != nullptr ? self->blockSize : 512;
            case amWantMidi:        return 1;
            case amIOChanged:       return 1;
            case amGetLanguage:     return 1; // inglés
            case amGetVendorVersion: return 1000;
            case amGetVendorString:  if (ptr != nullptr) std::memcpy (ptr, "DSK Music", 10); return 1;
            case amGetProductString: if (ptr != nullptr) std::memcpy (ptr, "32to64", 7); return 1;
            case amCanDo:
            {
                const juce::String s ((const char*) ptr);
                return (s == "sendVstEvents" || s == "sendVstMidiEvent" || s == "sizeWindow" || s == "supplyIdle") ? 1 : 0;
            }
            case amSizeWindow:
                if (self != nullptr) self->setEditorSize (index, (int) value);
                return 1;
            case amAutomate:
                if (self != nullptr && juce::isPositiveAndBelow (index, (int) self->params.size())) self->params[(size_t) index]->notify (opt);
                return 0;
            case amGetTime:
                return self != nullptr ? (intptr_t) self->fillTime() : 0;
            default: juce::ignoreUnused (e); return 0;
        }
    }

    TimeInfo* fillTime()
    {
        time = {};
        time.sampleRate = sampleRate;
        time.tempo = 120.0; time.timeSigNumerator = 4; time.timeSigDenominator = 4;
        time.flags = timeTempoValid | timeSigValid;
        if (auto* ph = getPlayHead())
            if (auto p = ph->getPosition())
            {
                if (auto t = p->getTimeInSamples()) time.samplePos = (double) *t;
                if (auto b = p->getBpm()) time.tempo = *b;
                if (auto q = p->getPpqPosition()) { time.ppqPos = *q; time.flags |= timePpqValid; }
                if (auto ts = p->getTimeSignature()) { time.timeSigNumerator = ts->numerator; time.timeSigDenominator = ts->denominator; }
                if (p->getIsPlaying()) time.flags |= timePlaying;
            }
        return &time;
    }

    friend class Param;
    juce::File file;
    juce::String name;
    std::unique_ptr<juce::DynamicLibrary> lib;
    AEffect* fx = nullptr;
    double sampleRate = 44100.0;
    int blockSize = 512;
    bool replacing = true;
    std::vector<Param*> params;
    std::vector<std::vector<float>> zeroIn, extraOut;
    std::vector<float*> outPtrs;
    std::vector<float*> inPtrs;
    std::vector<char> eventMem;
    std::vector<MidiEvent> midiEvents;
    TimeInfo time {};
};

inline float Param::getValue() const { return owner.effect()->getParameter (owner.effect(), index); }
inline void Param::setValue (float v) { owner.effect()->setParameter (owner.effect(), index, v); }
inline juce::String Param::getName (int maxLen) const
{
    char buf[256] = {};
    owner.dispatch (effGetParamName, index, 0, buf);
    auto n = juce::String (buf).trim();
    if (n.isEmpty()) n = "Param " + juce::String (index + 1);
    return n.substring (0, maxLen);
}

// Editor: abre la ventana del plugin dentro de nuestra ventana nativa (que luego se reparenta en el DAW).
class Editor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Editor (Instance& i) : juce::AudioProcessorEditor (i), inst (i)
    {
        ERect* r = nullptr;
        inst.dispatch (effEditGetRect, 0, 0, &r);
        setSize (r != nullptr ? juce::jmax (1, r->right - r->left) : 640, r != nullptr ? juce::jmax (1, r->bottom - r->top) : 480);
        setOpaque (true); // ventana normal (no "layered"): si no, Windows no pinta las ventanas hijas del plugin
        inst.editor = this;
        startTimerHz (30);
    }
    ~Editor() override
    {
        stopTimer();
        if (opened) inst.dispatch (effEditClose);
    }
    // La ventana nativa puede crearse después de construir el editor: un temporizador la espera y entonces abre el del plugin.
    void visibilityChanged() override { tryOpen(); }
    void parentHierarchyChanged() override { tryOpen(); }
    void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
private:
    void tryOpen()
    {
        if (opened) return;
        auto* peer = getPeer();
        // Muchos plugins solo muestran su ventana si el padre ya es visible: esperamos a que lo sea.
        if (peer == nullptr || ! IsWindowVisible ((HWND) peer->getNativeHandle())) return;
        opened = true;
        inst.dispatch (effEditOpen, 0, 0, peer->getNativeHandle());
        ERect* r = nullptr;
        inst.dispatch (effEditGetRect, 0, 0, &r);
        if (r != nullptr) setSize (juce::jmax (1, r->right - r->left), juce::jmax (1, r->bottom - r->top));
    }
    void timerCallback() override { if (! opened) tryOpen(); else inst.dispatch (effEditIdle); }
    Instance& inst;
    bool opened = false;
};

inline juce::AudioProcessorEditor* Instance::createEditor() { return new Editor (*this); }
inline void Instance::setEditorSize (int w, int h) { if (editor != nullptr) editor->setSize (juce::jmax (1, w), juce::jmax (1, h)); }
} // namespace s2t::vst2
