// 32to64Host64.exe / 32to64Host32.exe: proceso externo que carga el plugin real.
// Uso: 32to64HostNN.exe --id <id> --parent <pid>
#include <juce_audio_utils/juce_audio_utils.h>
#include "Ipc.h"
#include "Vst2Host.h"
#include <avrt.h>
#pragma comment (lib, "avrt.lib")

using namespace s2t::ipc;

namespace
{
// Playhead que lee de la memoria compartida (lo rellena el plugin con el del DAW).
struct SharedPlayHead : juce::AudioPlayHead
{
    Shared* sh = nullptr;
    juce::Optional<PositionInfo> getPosition() const override
    {
        if (sh == nullptr || sh->hasPlayhead == 0) return {};
        PositionInfo p;
        p.setBpm (sh->bpm);
        p.setPpqPosition (sh->ppq);
        p.setIsPlaying (sh->playing != 0);
        p.setTimeInSamples (sh->samplePos);
        TimeSignature ts; ts.numerator = sh->tsNum; ts.denominator = sh->tsDen;
        p.setTimeSignature (ts);
        return p;
    }
};

double bitsToDouble (int64_t v) { double d; std::memcpy (&d, &v, sizeof d); return d; }
} // namespace

class Core : private juce::AudioProcessorParameter::Listener,
             private juce::ComponentListener
{
public:
    Channel ch;
    Shared* sh = nullptr;

    bool start (const std::wstring& id)
    {
        if (! ch.open (id)) return false;
        sh = ch.sh;
        playHead.sh = sh;
        formats.addFormat (std::make_unique<juce::VST3PluginFormat>());
        midi.ensureSize (16384);
        return true;
    }

    ~Core() { unloadInternal(); }

    // ---------- hilo de audio (llamado por AudioThread) ----------
    void processBlock()
    {
        const int n = juce::jlimit (0, kMaxBlock, sh->numSamples);
        const juce::SpinLock::ScopedTryLockType sl (lock);
        const int oc = juce::jlimit (2, kMaxChannels, sh->outChannels);
        // Instrumento: silencio. Efecto: la señal pasa seca (la entrada ya está en audio[0..ic)), nunca se silencia la pista.
        auto silence = [&]
        {
            const int ic = juce::jlimit (0, 2, sh->inChannels);
            for (int c = 0; c < oc; ++c)
                if (ic == 0) std::fill (sh->audio[c], sh->audio[c] + n, 0.0f);
                else if (c >= ic) std::memcpy (sh->audio[c], sh->audio[ic - 1], sizeof (float) * (size_t) n);
        };

        if (! sl.isLocked() || inner == nullptr || n > scratchCapacity) { silence(); return; }

        applying = true;
        for (int i = 0; i < sh->numParams; ++i)
        {
            const auto pc = sh->params[i];
            if (juce::isPositiveAndBelow (pc.idx, (int) params.size())) params[(size_t) pc.idx]->setValue (pc.v);
        }
        applying = false;

        midi.clear();
        for (int i = 0; i < juce::jmin (sh->numMidi, kMaxMidi); ++i)
        {
            const auto& e = sh->midi[i];
            midi.addEvent (e.d, juce::jmin ((int) e.len, 3), e.pos);
        }

        scratch.setSize (scratch.getNumChannels(), n, false, false, true); // no reserva: capacidad fijada en prepare
        scratch.clear();
        feedInputs (n);
        inner->setPlayHead (&playHead);
        inner->processBlock (scratch, midi);

        for (int c = 0; c < oc; ++c)
        {
            // mono -> estéreo (duplica); canales que el plugin no tiene -> silencio
            const int src = innerOut == 1 ? 0 : c;
            if (innerOut <= 0 || src >= innerOut) { std::fill (sh->audio[c], sh->audio[c] + n, 0.0f); continue; }
            std::memcpy (sh->audio[c], scratch.getReadPointer (src), sizeof (float) * (size_t) n);
        }
    }

    // Efecto: copia el audio de entrada (1..2 canales) a los canales de entrada del plugin. Mono -> (L+R)/2; mono de origen -> se duplica.
    void feedInputs (int n)
    {
        const int ic = juce::jlimit (0, 2, sh->inChannels), pin = juce::jmin (innerIn, scratch.getNumChannels());
        if (ic == 0 || pin <= 0) return;
        if (pin == 1)
        {
            auto* d = scratch.getWritePointer (0);
            if (ic == 1) std::memcpy (d, sh->audio[0], sizeof (float) * (size_t) n);
            else for (int i = 0; i < n; ++i) d[i] = 0.5f * (sh->audio[0][i] + sh->audio[1][i]);
            return;
        }
        for (int c = 0; c < juce::jmin (pin, 2); ++c)
            std::memcpy (scratch.getWritePointer (c), sh->audio[juce::jmin (c, ic - 1)], sizeof (float) * (size_t) n);
    }

    // ---------- comandos (hilo de mensajes) ----------
    void handleCommand()
    {
        switch (sh->cmd)
        {
            case CmdLoad:       doLoad(); break;
            case CmdUnload:     unloadInternal(); reply (0); break;
            case CmdPrepare:    doPrepare (bitsToDouble (sh->arg0), (int) sh->arg1); reply (0); break;
            case CmdGetState:   doGetState(); break;
            case CmdSetState:   doSetState(); break;
            case CmdShowEditor: doShowEditor(); break;
            case CmdHideEditor: hideEditor(); reply (0); break;
            case CmdGetPrograms: doGetPrograms(); break;
            case CmdSetProgram:  doSetProgram ((int) sh->arg0); break;
            case CmdQuit:       reply (0); juce::JUCEApplicationBase::quit(); break;
            default:            reply (99, "comando desconocido"); break;
        }
    }

private:
    void reply (int result, const juce::String& msg = {}, int64_t a0 = 0, int64_t a1 = 0)
    {
        const auto utf8 = msg.toRawUTF8();
        const auto len = juce::jmin ((size_t) kPayload - 1, std::strlen (utf8));
        std::memcpy (sh->payload, utf8, len);
        sh->payload[len] = 0;
        sh->payloadSize = (uint32_t) len;
        sh->result = result; sh->arg0 = a0; sh->arg1 = a1;
        SetEvent (ch.ctlDone);
    }

    void doLoad()
    {
        unloadInternal();
        const juce::File file (juce::String::fromUTF8 (sh->payload, (int) sh->payloadSize));
        sampleRate = bitsToDouble (sh->arg0);
        blockSize = juce::jmax (1, (int) sh->arg1);

        if (file.hasFileExtension ("dll")) // VST2: alojamiento propio (Vst2Host.h)
        {
            juce::String err;
            auto v2 = s2t::vst2::Instance::load (file, sampleRate, blockSize, err);
            if (v2 == nullptr) return reply (1, juce::String::fromUTF8 ("Error al cargar el VST2: ") + err);
            const auto nm = v2->getName();
            sh->pluginIsInstrument = v2->isSynth() ? 1 : 0;
            return finishLoad (std::move (v2), nm);
        }
        if (! file.hasFileExtension ("vst3"))
            return reply (1, juce::String::fromUTF8 ("Tipo de archivo no admitido (usa .vst3 o .dll)."));

        juce::OwnedArray<juce::PluginDescription> descs;
        formats.getFormat (0)->findAllTypesForFile (descs, file.getFullPathName());
        if (descs.isEmpty())
            return reply (1, juce::String::fromUTF8 ("No se pudo leer el plugin (no contiene ningún VST3 válido)."));

        const juce::PluginDescription* chosen = descs[0];
        const bool wantFx = sh->fxMode.load() != 0;
        for (auto* d : descs) if (d->isInstrument != wantFx) { chosen = d; break; } // modo efecto: prefiere la clase que no es instrumento

        formats.getFormat (0)->createPluginInstanceAsync (*chosen, sampleRate, blockSize,
            [this, name = chosen->name, isInst = chosen->isInstrument] (std::unique_ptr<juce::AudioPluginInstance> inst, const juce::String& err)
            {
                if (inst == nullptr) return reply (1, juce::String::fromUTF8 ("Error al cargar el plugin: ") + err);
                sh->pluginIsInstrument = isInst ? 1 : 0;
                finishLoad (std::move (inst), name);
            });
    }

    void finishLoad (std::unique_ptr<juce::AudioPluginInstance> instance, const juce::String& name)
    {
        const int nOut = configureOutputs (*instance);
        const int nIn = inputsOf (*instance);
        instance->setPlayConfigDetails (nIn, nOut, sampleRate, blockSize);
        instance->prepareToPlay (sampleRate, blockSize);

        std::vector<juce::AudioProcessorParameter*> ps;
        for (auto* p : instance->getParameters())
            if ((int) ps.size() < kMaxParams) ps.push_back (p);

        for (int i = 0; i < kMaxParams; ++i)
        {
            std::memset (sh->paramName[i], 0, kNameLen);
            if (i < (int) ps.size())
            {
                const auto n = ps[(size_t) i]->getName (kNameLen - 1);
                std::memcpy (sh->paramName[i], n.toRawUTF8(), juce::jmin ((size_t) kNameLen - 1, std::strlen (n.toRawUTF8())));
                sh->paramValue[i] = ps[(size_t) i]->getValue();
                ++sh->paramSerial[i];
            }
        }
        for (auto* p : ps) p->addListener (this);

        {
            const juce::SpinLock::ScopedLockType sl (lock);
            innerIn = nIn; innerOut = nOut;
            scratchCapacity = blockSize;
            scratch.setSize (juce::jmax (nIn, nOut, 2), blockSize, false, true, false);
            params = std::move (ps);
            inner = std::move (instance);
        }
        sh->numParamsLoaded = (int) params.size();
        sh->latency = inner->getLatencySamples();
        ++sh->namesSerial;
        reply (0, name);
    }

    void doPrepare (double sr, int bs)
    {
        sampleRate = sr; blockSize = juce::jmax (1, bs);
        const juce::SpinLock::ScopedLockType sl (lock);
        if (inner == nullptr) return;
        innerOut = configureOutputs (*inner); // el llamador pudo activar/desactivar salidas
        innerIn = inputsOf (*inner);
        inner->setPlayConfigDetails (innerIn, innerOut, sr, blockSize);
        inner->prepareToPlay (sr, blockSize);
        scratchCapacity = blockSize;
        scratch.setSize (juce::jmax (innerIn, innerOut, 2), blockSize, false, true, false);
        sh->latency = inner->getLatencySamples();
    }

    // Estado = [cabecera 'S2P1' + índice de preset] + estado del plugin. Sin cabecera = proyectos de versiones anteriores.
    static constexpr uint32_t kProgMagic = 0x31503253;

    void doGetState()
    {
        if (inner == nullptr) return reply (1, "sin plugin");
        juce::MemoryBlock mb;
        inner->getStateInformation (mb);
        if (mb.getSize() + 8 > (size_t) kPayload - 1) return reply (2, "estado demasiado grande");
        const uint32_t magic = kProgMagic;
        const int32_t prog = inner->getNumPrograms() > 0 ? inner->getCurrentProgram() : 0;
        std::memcpy (sh->payload, &magic, 4);
        std::memcpy (sh->payload + 4, &prog, 4);
        std::memcpy (sh->payload + 8, mb.getData(), mb.getSize());
        sh->payloadSize = (uint32_t) (mb.getSize() + 8);
        sh->result = 0; sh->arg0 = sh->arg1 = 0;
        SetEvent (ch.ctlDone);
    }

    void doSetState()
    {
        if (inner == nullptr) return reply (1, "sin plugin");
        const char* blob = sh->payload; int size = (int) sh->payloadSize; int prog = -1;
        uint32_t magic = 0;
        if (size >= 8) std::memcpy (&magic, blob, 4);
        if (magic == kProgMagic) { std::memcpy (&prog, blob + 4, 4); blob += 8; size -= 8; }

        // Orden según el formato: VST2 con chunk = chunk y luego preset; el resto = preset y luego estado.
        const bool vst2 = dynamic_cast<s2t::vst2::Instance*> (inner.get()) != nullptr;
        const bool vst2Chunk = vst2 && size >= 5 && blob[4] == 1;
        auto applyProgram = [&]
        {
            if (prog >= 0 && prog < inner->getNumPrograms() && inner->getCurrentProgram() != prog) inner->setCurrentProgram (prog);
        };
        if (! vst2Chunk) applyProgram();
        if (size > 0) inner->setStateInformation (blob, size);
        if (vst2Chunk) applyProgram();
        sh->latency = inner->getLatencySamples();
        publishPrograms();
        reply (0);
    }

    void doGetPrograms()
    {
        if (inner == nullptr) return reply (1, "sin plugin");
        juce::String names;
        const int n = juce::jmin (inner->getNumPrograms(), kMaxPrograms);
        for (int i = 0; i < n; ++i) names << (i > 0 ? "\n" : "") << inner->getProgramName (i).replaceCharacters ("\n\r", "  ");
        reply (0, names, inner->getCurrentProgram());
    }

    void doSetProgram (int i)
    {
        if (inner == nullptr || ! juce::isPositiveAndBelow (i, inner->getNumPrograms())) return reply (1, "preset no válido");
        inner->setCurrentProgram (i);
        sh->latency = inner->getLatencySamples();
        publishPrograms();
        reply (0);
    }

public:
    void publishPrograms() // hilo de mensajes (~10 Hz)
    {
        if (sh == nullptr) return;
        sh->programCount = inner != nullptr ? inner->getNumPrograms() : 0;
        sh->programCurrent = inner != nullptr ? inner->getCurrentProgram() : 0;
    }
private:
    // Canales de entrada que el plugin usa: en instrumento 0 (no se alimenta); en efecto, los de su bus principal (VST2: numInputs).
    int inputsOf (juce::AudioPluginInstance& inst) const
    {
        if (sh->fxMode.load() == 0) return inst.getTotalNumInputChannels();
        if (auto* v2 = dynamic_cast<s2t::vst2::Instance*> (&inst)) return juce::jlimit (0, 2, v2->numVst2Inputs());
        return juce::jlimit (0, 2, inst.getMainBusNumInputChannels());
    }

    // Activa tantas salidas estéreo como se pidan (hasta lo que admita el plugin). Devuelve el nº de canales de salida.
    int configureOutputs (juce::AudioPluginInstance& inst)
    {
        const int pairs = juce::jlimit (1, kMaxChannels / 2, sh->outPairs.load());
        if (auto* v2 = dynamic_cast<s2t::vst2::Instance*> (&inst))
            return juce::jlimit (1, kMaxChannels, juce::jmin (v2->numVst2Outputs(), 2 * pairs));

        const auto stereo = juce::AudioChannelSet::stereo(), off = juce::AudioChannelSet::disabled();
        const auto original = inst.getBusesLayout();
        auto tryLayout = [&] (int wantPairs, bool oneBigBus)
        {
            auto l = original;
            for (int i = 0; i < inst.getBusCount (false); ++i)
                l.getChannelSet (false, i) = (i == 0 && oneBigBus) ? juce::AudioChannelSet::discreteChannels (2 * wantPairs)
                                           : (i < (oneBigBus ? 1 : wantPairs) ? stereo : off);
            for (int i = 1; i < inst.getBusCount (true); ++i) l.getChannelSet (true, i) = off;
            if (sh->fxMode.load() != 0 && inst.getBusCount (true) > 0) l.getChannelSet (true, 0) = stereo; // efecto: entrada principal estéreo
            return l == inst.getBusesLayout() || inst.setBusesLayout (l); // si ya está así no se toca: reaplicarlo desactiva buses en algunos plugins
        };
        if (! (tryLayout (pairs, false) || (pairs > 1 && inst.getBusCount (false) == 1 && tryLayout (pairs, true)) || tryLayout (1, false)))
            inst.setBusesLayout (original);
        return juce::jlimit (1, kMaxChannels, inst.getTotalNumOutputChannels());
    }

    void doShowEditor()
    {
        hideEditor();
        if (inner == nullptr || ! inner->hasEditor()) return reply (1, juce::String::fromUTF8 ("El plugin no tiene editor."));
        editor.reset (inner->createEditorAndMakeActive());
        if (editor == nullptr) return reply (1, juce::String::fromUTF8 ("No se pudo crear el editor."));
        editor->setTopLeftPosition (-32000, -32000); // fuera de pantalla hasta que el plugin lo reparente
        editor->addToDesktop (juce::ComponentPeer::windowIsTemporary);
        editor->setVisible (true);
        editor->addComponentListener (this);
        publishEditorSize();
        reply (0, {}, (int64_t) (intptr_t) editor->getWindowHandle());
    }

    void hideEditor()
    {
        if (editor == nullptr) return;
        editor->removeComponentListener (this);
        editor.reset();
    }

    void publishEditorSize()
    {
        if (editor == nullptr) return;
        sh->editorResizable = editor->isResizable() ? 1 : 0;
        sh->editorW = editor->getWidth();
        sh->editorH = editor->getHeight();
        ++sh->editorSerial;
    }

    void componentMovedOrResized (juce::Component& c, bool, bool wasResized) override
    {
        if (wasResized && &c == editor.get()) publishEditorSize();
    }

    void unloadInternal()
    {
        hideEditor();
        for (auto* p : params) p->removeListener (this);
        std::unique_ptr<juce::AudioPluginInstance> old;
        {
            const juce::SpinLock::ScopedLockType sl (lock);
            old = std::move (inner);
            params.clear();
        }
        if (sh != nullptr) { sh->numParamsLoaded = 0; sh->programCount = 0; sh->programCurrent = 0; }
        if (old != nullptr) old->releaseResources();
    }

    void parameterValueChanged (int index, float v) override
    {
        if (applying.load() || ! juce::isPositiveAndBelow (index, kMaxParams)) return;
        sh->paramValue[index] = v;
        ++sh->paramSerial[index];
    }
    void parameterGestureChanged (int, bool) override {}

    juce::AudioPluginFormatManager formats;
    juce::SpinLock lock;
    std::unique_ptr<juce::AudioPluginInstance> inner;
    std::vector<juce::AudioProcessorParameter*> params;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    juce::AudioBuffer<float> scratch;
    juce::MidiBuffer midi;
    SharedPlayHead playHead;
    int innerIn = 0, innerOut = 0, scratchCapacity = 0, blockSize = 512;
    double sampleRate = 44100.0;
    std::atomic<bool> applying { false };
};

// Atiende las peticiones de audio: un bloque por evento.
class AudioThread : public juce::Thread
{
public:
    explicit AudioThread (Core& c) : juce::Thread ("s2t-audio"), core (c) {}
    void run() override
    {
        DWORD task = 0;
        AvSetMmThreadCharacteristicsW (L"Pro Audio", &task);
        while (! threadShouldExit())
        {
            if (WaitForSingleObject (core.ch.req, 100) != WAIT_OBJECT_0) continue;
            core.processBlock();
            core.sh->doneSeq = core.sh->reqSeq;
            SetEvent (core.ch.done);
        }
    }
private:
    Core& core;
};

// Recibe comandos RPC y vigila al proceso padre (si el DAW muere, nos vamos).
class CtlThread : public juce::Thread
{
public:
    CtlThread (Core& c, HANDLE parent) : juce::Thread ("s2t-ctl"), core (c), parentProc (parent) {}
    void run() override
    {
        while (! threadShouldExit())
        {
            if (parentProc != nullptr && WaitForSingleObject (parentProc, 0) == WAIT_OBJECT_0)
                TerminateProcess (GetCurrentProcess(), 0);
            if (WaitForSingleObject (core.ch.ctlReq, 200) == WAIT_OBJECT_0)
                juce::MessageManager::callAsync ([this] { core.handleCommand(); });
        }
    }
private:
    Core& core;
    HANDLE parentProc;
};

class HostApp : public juce::JUCEApplication, private juce::Timer
{
public:
    const juce::String getApplicationName() override    { return "32to64Host"; }
    const juce::String getApplicationVersion() override { return "1.0.0"; }
    bool moreThanOneInstanceAllowed() override          { return true; }

    void initialise (const juce::String& commandLine) override
    {
        const auto args = juce::StringArray::fromTokens (commandLine, true);
        juce::String id; DWORD parentPid = 0;
        for (int i = 0; i + 1 < args.size(); ++i)
        {
            if (args[i] == "--id") id = args[i + 1].unquoted();
            if (args[i] == "--parent") parentPid = (DWORD) args[i + 1].getIntValue();
        }
        if (id.isEmpty() || ! core.start (id.toWideCharPointer())) { setApplicationReturnValue (2); quit(); return; }

        HANDLE parent = parentPid ? OpenProcess (SYNCHRONIZE, FALSE, parentPid) : nullptr;
        audio = std::make_unique<AudioThread> (core);
        ctl   = std::make_unique<CtlThread> (core, parent);
        audio->startThread (juce::Thread::Priority::highest);
        ctl->startThread();
        startTimer (100);
    }

    void shutdown() override
    {
        stopTimer();
        if (ctl)   ctl->stopThread (2000);
        if (audio) audio->stopThread (2000);
    }

private:
    void timerCallback() override { if (core.sh != nullptr) { ++core.sh->heartbeat; core.publishPrograms(); } } // "el hilo de mensajes está vivo"

    Core core;
    std::unique_ptr<AudioThread> audio;
    std::unique_ptr<CtlThread> ctl;
};

START_JUCE_APPLICATION (HostApp)
