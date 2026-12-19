#include "Lang.h"
#include "InnerHost.h"
#include "PeInfo.h"
#include "Config.h"
#if S2T_EMBEDDED_HOSTS
 #include <BinaryData.h>
#endif

using namespace s2t::ipc;

namespace
{
constexpr int kAudioWaitMs = 300;  // espera máxima por bloque antes de contar un "timeout"
constexpr int kMaxTimeouts = 3;    // timeouts seguidos => proceso colgado

int64_t doubleBits (double d) { int64_t v; std::memcpy (&v, &d, sizeof v); return v; }
}

InnerHost::InnerHost()
{
    for (auto& d : dirty) d.store (false);
}

InnerHost::~InnerHost()
{
    *alive = false;
    pool.removeAllJobs (false, 0);
    if (state.load() == Running && ctlLock.tryEnter()) // intento de cierre ordenado del proceso externo
    {
        ctlLock.exit();
        rpc (CmdQuit, 0, 0, nullptr, 0, 800);
    }
    killHost();
}

// ---------------------------------------------------------------- rutas

juce::File InnerHost::normalisePluginPath (const juce::File& f)
{
    for (auto p = f; p != p.getParentDirectory(); p = p.getParentDirectory())
        if (p.isDirectory() && p.hasFileExtension ("vst3"))
            return p;
    return f;
}

// Mensajes que vienen del proceso externo (en español): se traducen por prefijo si el idioma es inglés.
static juce::String trHost (const juce::String& m)
{
    for (const char* es : { "Error al cargar el plugin: ", "Error al cargar el VST2: ", "No se pudo leer el plugin (no contiene ningún VST3 válido).",
                            "El plugin no tiene editor.", "No se pudo crear el editor.", "Tipo de archivo no admitido (usa .vst3 o .dll)." })
        if (m.startsWith (juce::String::fromUTF8 (es))) return s2t::tr (es) + m.substring (juce::String::fromUTF8 (es).length());
    return m;
}

juce::File InnerHost::findHostExe (bool is64)
{
    const juce::String exe = is64 ? "32to64Host64.exe" : "32to64Host32.exe";

    // 0) Solo para tests/desarrollo: carpeta indicada por variable de entorno.
    const auto envDir = juce::SystemStats::getEnvironmentVariable ("S2T_HOST_DIR", {});
    if (envDir.isNotEmpty() && juce::File (envDir).getChildFile (exe).existsAsFile())
        return juce::File (envDir).getChildFile (exe);

    // Si este binario lleva los hosts incrustados, solo vale un host del MISMO tamaño (misma versión): así un
    // 32to64HostNN.exe antiguo que quedó en la misma carpeta (p. ej. Descargas) o en el registro nunca se usa.
    auto usable = [&] (const juce::File& f)
    {
        if (! f.existsAsFile()) return false;
       #if S2T_EMBEDDED_HOSTS
        return f.getSize() == (is64 ? BinaryData::_32to64Host64_exeSize : BinaryData::_32to64Host32_exeSize);
       #else
        return true;
       #endif
    };

    // 1) Ruta relativa al módulo (DLL del plugin o exe del standalone): carpeta propia y hasta 5 padres.
    auto dir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
    for (int i = 0; i < 6; ++i, dir = dir.getParentDirectory())
    {
        if (usable (dir.getChildFile (exe))) return dir.getChildFile (exe);
        if (usable (dir.getChildFile ("32to64").getChildFile (exe))) return dir.getChildFile ("32to64").getChildFile (exe);
    }

    // 2) Respaldo: clave de registro escrita por el instalador.
    for (auto key : { "HKEY_LOCAL_MACHINE\\SOFTWARE\\DSK\\32to64\\InstallDir",
                      "HKEY_CURRENT_USER\\SOFTWARE\\DSK\\32to64\\InstallDir" })
    {
        const auto v = juce::WindowsRegistry::getValue (key);
        if (v.isNotEmpty() && usable (juce::File (v).getChildFile (exe)))
            return juce::File (v).getChildFile (exe);
    }

   #if S2T_EMBEDDED_HOSTS
    // 3) Portable: los hosts van dentro de este mismo archivo; si no se encuentran, se extraen a %LOCALAPPDATA%.
    {
        const char* data = is64 ? BinaryData::_32to64Host64_exe : BinaryData::_32to64Host32_exe;
        const int size   = is64 ? BinaryData::_32to64Host64_exeSize : BinaryData::_32to64Host32_exeSize;
        auto base = juce::SystemStats::getEnvironmentVariable ("LOCALAPPDATA", {});
        const auto out = (base.isNotEmpty() ? juce::File (base) : juce::File::getSpecialLocation (juce::File::tempDirectory))
                             .getChildFile ("DSK").getChildFile ("32to64").getChildFile ("hosts")
                             .getChildFile (s2t::kVersion).getChildFile (exe);
        if (out.getSize() != size)
        {
            out.getParentDirectory().createDirectory();
            out.replaceWithData (data, (size_t) size); // si falla (archivo en uso) se usa el que haya
        }
        if (out.existsAsFile()) return out;
    }
   #endif
    return {};
}

// ---------------------------------------------------------------- proceso externo

bool InnerHost::ensureHost (bool is64, juce::String& err)
{
    if (chan != nullptr && hostIs64 == is64 && hProc != nullptr && WaitForSingleObject (hProc, 0) == WAIT_TIMEOUT)
        return true;

    killHost();
    const auto exe = findHostExe (is64);
    if (! exe.existsAsFile())
    {
        err = s2t::tr ("No se encuentra ") + (is64 ? "32to64Host64.exe" : "32to64Host32.exe")
              + s2t::tr (" (ni junto al plugin ni en el registro). Reinstala 32to64.");
        return false;
    }

    const juce::String id = juce::Uuid().toString().removeCharacters ("-");
    auto c = std::make_unique<Channel>();
    if (! c->create (id.toWideCharPointer())) { err = "No se pudo crear la memoria compartida."; return false; }

    std::wstring cmd = L"\"" + std::wstring (exe.getFullPathName().toWideCharPointer()) + L"\" --id " + id.toWideCharPointer()
                       + L" --parent " + std::to_wstring (GetCurrentProcessId());
    STARTUPINFOW si {};
    si.cb = sizeof (si);
    PROCESS_INFORMATION pi {};
    if (! CreateProcessW (nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                          exe.getParentDirectory().getFullPathName().toWideCharPointer(), &si, &pi))
    {
        err = s2t::tr ("No se pudo iniciar el proceso externo.");
        return false;
    }
    CloseHandle (pi.hThread);

    const juce::SpinLock::ScopedLockType sl (chanLock);
    chan = std::move (c);
    hProc = pi.hProcess;
    hostIs64 = is64;
    return true;
}

void InnerHost::killHost()
{
    HANDLE p = nullptr;
    { const juce::SpinLock::ScopedLockType sl (chanLock); p = hProc; }
    if (p != nullptr) TerminateProcess (p, 0); // desbloquea cualquier RPC en curso

    const juce::ScopedLock cl (ctlLock);
    const juce::SpinLock::ScopedLockType sl (chanLock);
    if (hProc != nullptr) { CloseHandle (hProc); hProc = nullptr; }
    chan.reset();
}

InnerHost::RpcReply InnerHost::rpc (Cmd cmd, int64_t a0, int64_t a1, const void* data, size_t size, int timeoutMs)
{
    RpcReply r;
    const juce::ScopedLock cl (ctlLock);
    Shared* sh = nullptr;
    HANDLE ctlReq = nullptr, ctlDone = nullptr, proc = nullptr;
    {
        const juce::SpinLock::ScopedLockType sl (chanLock);
        if (chan == nullptr || hProc == nullptr) return r;
        sh = chan->sh; ctlReq = chan->ctlReq; ctlDone = chan->ctlDone; proc = hProc;
    }
    if (size > (size_t) kPayload - 1) return r;

    if (size > 0) std::memcpy (sh->payload, data, size);
    sh->payloadSize = (uint32_t) size;
    sh->cmd = cmd; sh->arg0 = a0; sh->arg1 = a1;
    sh->outPairs = outPairsWanted.load();
    sh->fxMode = fxMode.load() ? 1 : 0;
    SetEvent (ctlReq);

    HANDLE hs[2] = { ctlDone, proc };
    const DWORD w = WaitForMultipleObjects (2, hs, FALSE, (DWORD) timeoutMs);
    if (w == WAIT_OBJECT_0)
    {
        r.ok = true;
        r.result = sh->result;
        r.a0 = sh->arg0;
        r.data = juce::MemoryBlock (sh->payload, sh->payloadSize);
        if (cmd != CmdGetState) r.msg = juce::String::fromUTF8 (sh->payload, (int) sh->payloadSize);
    }
    else
        r.exited = (w == WAIT_OBJECT_0 + 1);
    return r;
}

// ---------------------------------------------------------------- carga / descarga

void InnerHost::load (const juce::File& fileIn, std::function<void (const juce::String&)> done)
{
    JUCE_ASSERT_MESSAGE_THREAD
    const auto file = normalisePluginPath (fileIn);
    auto fail = [&] (const juce::String& m) { if (done) done (m); };

    if (! file.exists())
        return fail (s2t::tr ("No se encuentra el plugin:\n") + file.getFullPathName());

    const auto arch = s2t::detectPluginArch (file.getFullPathName().toWideCharPointer());
    if (arch != s2t::Arch::X86 && arch != s2t::Arch::X64)
        return fail (s2t::tr ("No se reconoce la cabecera PE del plugin (¿no es un plugin de Windows?)."));

    if (! file.hasFileExtension ("vst3") && ! file.hasFileExtension ("dll"))
        return fail (s2t::tr ("Tipo de archivo no admitido (usa .vst3 o .dll)."));

    const int gen = ++loadGeneration;
    if (state.load() != Idle) listeners.call ([] (Listener& l) { l.innerAboutToUnload(); }); // el editor suelta la ventana ajena
    state = Loading;
    numParams = 0;
    { const juce::ScopedLock il (infoLock); name = {}; path = {}; loadingName = file.getFileNameWithoutExtension(); }

    const bool is64 = (arch == s2t::Arch::X64);
    const double sr = sampleRate;
    const int bs = blockSize;

    pool.addJob ([this, alive = alive, gen, file, is64, sr, bs, done]
    {
        if (! *alive) return;
        juce::String err;
        RpcReply r;
        if (ensureHost (is64, err))
        {
            const auto utf8 = file.getFullPathName().toStdString();
            r = rpc (CmdLoad, doubleBits (sr), bs, utf8.data(), utf8.size(), 120000);
            if (! r.ok)
            {
                DWORD ec = 0;
                { const juce::SpinLock::ScopedLockType sl (chanLock); if (hProc != nullptr) GetExitCodeProcess (hProc, &ec); }
                err = ec == 2 ? s2t::tr ("El proceso auxiliar es de otra versión de 32to64 (no se pudo conectar). Reinstala 32to64.") // el host sale con 2 si no abre el canal
                    : r.exited ? s2t::tr ("El proceso externo se cerró al cargar el plugin (el plugin falló).")
                               : s2t::tr ("El proceso externo no responde al cargar el plugin.");
                killHost();
            }
            else if (r.result != 0)
                err = trHost (r.msg);
        }
        else if (err.isEmpty())
            err = "No se pudo iniciar el proceso externo.";

        juce::MessageManager::callAsync ([this, alive, gen, file, r, err, done]
        {
            if (! *alive) return;
            if (gen != loadGeneration.load()) { if (done) done ({}); return; } // reemplazada por otra carga
            if (err.isEmpty()) { finishLoad (r.msg, file); if (done) done ({}); }
            else               { state = Idle; if (done) done (err); }
        });
    });
}

void InnerHost::finishLoad (const juce::String& pluginName, const juce::File& file)
{
    {
        const juce::SpinLock::ScopedLockType sl (chanLock);
        if (chan == nullptr) { state = Idle; return; }
        auto* sh = chan->sh;
        const int n = juce::jlimit (0, kMaxParams, sh->numParamsLoaded.load());
        const juce::ScopedLock il (infoLock);
        for (int i = 0; i < kMaxParams; ++i)
        {
            lastParamSerial[(size_t) i] = sh->paramSerial[i].load();
            values[(size_t) i] = sh->paramValue[i].load();
            paramNames[(size_t) i] = i < n ? juce::String::fromUTF8 (sh->paramName[i], kNameLen - 1) : juce::String();
            gestureOpen[(size_t) i] = false;
        }
        lastNamesSerial = sh->namesSerial.load();
        lastEditorSerial = sh->editorSerial.load();
        lastLatency = sh->latency.load();
        latency = lastLatency;
        pluginIsInstrument = sh->pluginIsInstrument.load();
        numParams = n;
        name = pluginName;
        path = file.getFullPathName();
    }
    timeouts = 0;
    deathCode = 0;
    state = Running;

    const double sr = sampleRate; const int bs = blockSize;
    pool.addJob ([this, alive = alive, sr, bs]
    {
        if (*alive) rpc (CmdPrepare, doubleBits (sr), bs, nullptr, 0, 10000); // por si cambió durante la carga
    });
    listeners.call ([] (Listener& l) { l.innerLoaded(); });
}

void InnerHost::unload()
{
    JUCE_ASSERT_MESSAGE_THREAD
    ++loadGeneration; // cancela una carga en curso
    if (state.load() == Idle) return;
    listeners.call ([] (Listener& l) { l.innerAboutToUnload(); });
    const bool wasDead = state.load() == Dead;
    state = Idle;
    numParams = 0;
    latency = 0;
    programCount = 0; programCurrent = 0; lastProgCount = 0; lastProgCurrent = 0;
    { const juce::ScopedLock il (infoLock); name = {}; path = {}; for (auto& n : paramNames) n = {}; }
    { const juce::ScopedLock cl (cacheLock); cachedState.reset(); }
    if (! wasDead)
        pool.addJob ([this, alive = alive] { if (*alive) rpc (CmdUnload, 0, 0, nullptr, 0, 10000); });
}

void InnerHost::handleDeath (int code)
{
    JUCE_ASSERT_MESSAGE_THREAD
    ++loadGeneration;
    listeners.call ([] (Listener& l) { l.innerAboutToUnload(); });
    state = Dead;
    DWORD exitCode = 0; bool haveExit = false;
    { HANDLE ph = nullptr; { const juce::SpinLock::ScopedLockType sl (chanLock); ph = hProc; } if (ph != nullptr) haveExit = GetExitCodeProcess (ph, &exitCode) && exitCode != STILL_ACTIVE; }
    killHost();
    numParams = 0;
    { const juce::ScopedLock il (infoLock); name = {}; for (auto& n : paramNames) n = {}; } // path se conserva
    const auto msg = code == 1 ? s2t::tr ("El proceso externo del plugin se cerró inesperadamente.")
                               : s2t::tr ("El proceso externo del plugin no responde y se ha detenido.");
    juce::String cause; // causa probable según el código de salida de Windows
    if (haveExit && code == 1)
    {
        if (exitCode == 0xC0000005u)      cause = s2t::tr (" Causa: acceso a memoria inválido dentro del plugin.");
        else if (exitCode == 0xC00000FDu) cause = s2t::tr (" Causa: desbordamiento de pila dentro del plugin.");
        else if (exitCode == 0xC0000409u) cause = s2t::tr (" Causa: el plugin abortó por un fallo interno.");
        else if (exitCode != 0)           cause = s2t::tr (" Código de salida: ") + "0x" + juce::String::toHexString ((int) exitCode).toUpperCase() + ".";
    }
    listeners.call ([&] (Listener& l) { l.innerDied (msg + cause); });
}

// ---------------------------------------------------------------- editor

void InnerHost::showEditor (std::function<void (void*, int, int, bool, const juce::String&)> cb)
{
    pool.addJob ([this, alive = alive, cb]
    {
        if (! *alive) return;
        auto r = rpc (CmdShowEditor, 0, 0, nullptr, 0, 30000);
        int w = 0, h = 0; bool resizable = false;
        if (r.ok && r.result == 0)
        {
            const juce::SpinLock::ScopedLockType sl (chanLock);
            if (chan != nullptr) { w = chan->sh->editorW; h = chan->sh->editorH; resizable = chan->sh->editorResizable != 0; }
        }
        const juce::String err = r.ok ? (r.result == 0 ? juce::String() : trHost (r.msg)) : s2t::tr ("El proceso externo no responde.");
        juce::MessageManager::callAsync ([alive, cb, r, w, h, resizable, err]
        {
            if (*alive) cb (err.isEmpty() ? (void*) (intptr_t) r.a0 : nullptr, w, h, resizable, err);
        });
    });
}

void InnerHost::hideEditor()
{
    pool.addJob ([this, alive = alive] { if (*alive) rpc (CmdHideEditor, 0, 0, nullptr, 0, 5000); });
}

// ---------------------------------------------------------------- polling

void InnerHost::poll()
{
    JUCE_ASSERT_MESSAGE_THREAD
    if (const int code = deathCode.exchange (0))
        if (state.load() != Idle) { handleDeath (code); return; }
    if (state.load() != Running) return;

    struct Change { int slot; float v; bool gestureBegin; };
    std::vector<Change> changes;
    int newLatency = -1, ew = -1, eh = -1, newProg = -1, newProgCount = 0;
    bool namesChanged = false, exited = false;
    int n = 0;
    {
        // chanLock lo usa también el hilo de audio (try-lock): aquí solo se COPIA lo imprescindible y se suelta enseguida.
        // Antes se recorrían 512 parámetros y textos con el cerrojo cogido, y un bloque de audio coincidente salía en silencio (chasquido).
        const juce::SpinLock::ScopedTryLockType sl (chanLock);
        if (! sl.isLocked() || chan == nullptr) return;
        auto* sh = chan->sh;
        if (hProc != nullptr && WaitForSingleObject (hProc, 0) == WAIT_OBJECT_0) exited = true;
        else
        {
            n = numParams.load();
            for (int i = 0; i < n; ++i) { snapSerial[(size_t) i] = sh->paramSerial[i].load(); snapValue[(size_t) i] = sh->paramValue[i].load(); }
            { const int pc = sh->programCount.load(), pcur = sh->programCurrent.load();
              if (pc != lastProgCount || pcur != lastProgCurrent) { lastProgCount = pc; lastProgCurrent = pcur; newProg = pcur; newProgCount = pc; } }
            if (const auto l = sh->latency.load(); l != lastLatency) { lastLatency = l; newLatency = l; }
            if (const auto e = sh->editorSerial.load(); e != lastEditorSerial) { lastEditorSerial = e; ew = sh->editorW; eh = sh->editorH; }
            if (const auto ns = sh->namesSerial.load(); ns != lastNamesSerial)
            {
                lastNamesSerial = ns;
                namesChanged = true;
                namesSnap.assign (&sh->paramName[0][0], &sh->paramName[0][0] + (size_t) kMaxParams * kNameLen);
            }
        }
    }
    if (! exited)
    {
        const auto now0 = juce::Time::getMillisecondCounter();
        for (int i = 0; i < n; ++i)
        {
            const auto s = snapSerial[(size_t) i];
            if (s != lastParamSerial[(size_t) i])
            {
                lastParamSerial[(size_t) i] = s;
                const float v = snapValue[(size_t) i];
                values[(size_t) i] = v;
                changes.push_back ({ i, v, ! gestureOpen[(size_t) i] });
                gestureOpen[(size_t) i] = true;
                lastChangeMs[(size_t) i] = now0;
            }
        }
        if (namesChanged)
        {
            const juce::ScopedLock il (infoLock);
            for (int i = 0; i < n; ++i) paramNames[(size_t) i] = juce::String::fromUTF8 (&namesSnap[(size_t) i * kNameLen], kNameLen - 1);
        }
    }
    if (exited) { handleDeath (1); return; }

    for (auto& c : changes)
    {
        if (c.gestureBegin) listeners.call ([&] (Listener& l) { l.innerGesture (c.slot, true); });
        listeners.call ([&] (Listener& l) { l.innerParamChanged (c.slot, c.v); });
    }
    const auto now = juce::Time::getMillisecondCounter();
    for (int i = 0; i < kMaxParams; ++i)
        if (gestureOpen[(size_t) i] && now - lastChangeMs[(size_t) i] > 150)
        {
            gestureOpen[(size_t) i] = false;
            listeners.call ([&] (Listener& l) { l.innerGesture (i, false); });
        }

    if (newLatency >= 0) { latency = newLatency; listeners.call ([&] (Listener& l) { l.innerLatencyChanged (newLatency); }); }
    if (namesChanged)    listeners.call ([] (Listener& l) { l.innerNamesChanged(); });
    if (newProg >= 0)    { programCount = newProgCount; programCurrent = newProg; listeners.call ([&] (Listener& l) { l.innerProgramChanged (newProg, newProgCount); }); }
    if (ew > 0)          listeners.call ([&] (Listener& l) { l.innerEditorResized (ew, eh); });
}

// ---------------------------------------------------------------- presets

void InnerHost::fetchPrograms (std::function<void (const juce::StringArray&, int)> cb)
{
    pool.addJob ([this, alive = alive, cb]
    {
        if (! *alive) return;
        auto r = rpc (CmdGetPrograms, 0, 0, nullptr, 0, 10000);
        juce::StringArray names;
        if (r.ok && r.result == 0) names.addLines (r.msg);
        const int cur = (int) r.a0;
        juce::MessageManager::callAsync ([alive, cb, names, cur] { if (*alive) cb (names, cur); });
    });
}

void InnerHost::setProgram (int index)
{
    if (state.load() == Running)
        pool.addJob ([this, alive = alive, index]
        {
            if (! *alive) return;
            rpc (CmdSetProgram, index, 0, nullptr, 0, 30000);
            // Algunos plugins ignoran el cambio de preset desde el host: se vuelve a leer el valor REAL para que la interfaz no mienta.
            juce::MessageManager::callAsync ([this, alive = alive] { if (*alive) lastProgCurrent = -1; });
        });
}

// ---------------------------------------------------------------- parámetros / estado

juce::String InnerHost::getParamName (int slot) const
{
    const juce::ScopedLock il (infoLock);
    return juce::isPositiveAndBelow (slot, kMaxParams) ? paramNames[(size_t) slot] : juce::String();
}

float InnerHost::getParamValue (int slot) const
{
    return juce::isPositiveAndBelow (slot, kMaxParams) ? values[(size_t) slot].load() : 0.0f;
}

void InnerHost::pushParam (int slot, float value) noexcept
{
    if (! juce::isPositiveAndBelow (slot, kMaxParams)) return;
    pending[(size_t) slot].store (value);
    dirty[(size_t) slot].store (true);
}

void InnerHost::getState (juce::MemoryBlock& dest)
{
    if (state.load() == Running)
    {
        auto r = rpc (CmdGetState, 0, 0, nullptr, 0, 8000);
        if (r.ok && r.result == 0)
        {
            const juce::ScopedLock cl (cacheLock);
            cachedState = r.data;
        }
        else if (! r.ok)
            deathCode = r.exited ? 1 : 2; // lo gestiona poll() en el hilo de mensajes
    }
    const juce::ScopedLock cl (cacheLock);
    dest.append (cachedState.getData(), cachedState.getSize()); // sin proceso: último estado conocido
}

void InnerHost::setState (const void* data, int size)
{
    if (size <= 0) return;
    juce::MemoryBlock mb (data, (size_t) size);
    { const juce::ScopedLock cl (cacheLock); cachedState = mb; }
    if (state.load() == Running)
        pool.addJob ([this, alive = alive, mb] { if (*alive) rpc (CmdSetState, 0, 0, mb.getData(), mb.getSize(), 30000); });
}

// ---------------------------------------------------------------- audio

void InnerHost::prepare (double sr, int maxBlock)
{
    sampleRate = sr;
    blockSize = juce::jlimit (1, kMaxBlock, maxBlock);
    if (state.load() == Running)
        pool.addJob ([this, alive = alive, sr, bs = blockSize]
        {
            if (*alive) rpc (CmdPrepare, doubleBits (sr), bs, nullptr, 0, 10000);
        });
}

void InnerHost::process (juce::AudioBuffer<float>& io, juce::MidiBuffer& midi, juce::AudioPlayHead* ph)
{
    const int n = io.getNumSamples();
    const juce::SpinLock::ScopedTryLockType sl (chanLock);
    for (int k = 0; k < 200 && ! sl.isLocked(); ++k) { YieldProcessor(); sl.retryLock(); } // el hilo de mensajes retiene el cerrojo microsegundos: reintento breve antes de callar el bloque

    const bool fx = fxMode.load();
    if (! sl.isLocked() || state.load() != Running || chan == nullptr || n > kMaxBlock) // ponytail: bloques >8192 => silencio
    {
        if (! fx) io.clear(); // efecto sin cargar / caído: la pista pasa sin procesar (seca), no se silencia
        return;
    }

    auto* sh = chan->sh;
    sh->numSamples = n;
    sh->outChannels = juce::jlimit (1, kMaxChannels, io.getNumChannels());
    const int inCh = fx ? juce::jlimit (1, 2, io.getNumChannels()) : 0; // instrumento: 0 (si no, audio[] aún tiene la salida anterior)
    for (int c = 0; c < inCh; ++c) std::memcpy (sh->audio[c], io.getReadPointer (c), sizeof (float) * (size_t) n);
    sh->inChannels = inCh;

    int nm = 0;
    for (const auto m : midi)
        if (m.numBytes <= 3 && nm < kMaxMidi)
        {
            auto& e = sh->midi[nm++];
            e.pos = m.samplePosition; e.len = (uint8_t) m.numBytes;
            std::memcpy (e.d, m.data, (size_t) m.numBytes);
        }
    sh->numMidi = nm;

    int np = 0;
    for (int i = 0; i < kMaxParams; ++i)
        if (dirty[(size_t) i].exchange (false)) sh->params[np++] = { i, pending[(size_t) i].load() };
    sh->numParams = np;

    sh->hasPlayhead = 0;
    if (ph != nullptr)
        if (auto pos = ph->getPosition())
        {
            sh->hasPlayhead = 1;
            sh->bpm = pos->getBpm().orFallback (120.0);
            sh->ppq = pos->getPpqPosition().orFallback (0.0);
            sh->samplePos = pos->getTimeInSamples().orFallback (0);
            sh->playing = pos->getIsPlaying() ? 1 : 0;
            const auto ts = pos->getTimeSignature().orFallback (juce::AudioPlayHead::TimeSignature());
            sh->tsNum = ts.numerator; sh->tsDen = ts.denominator;
        }

    const uint32_t seq = ++localSeq;
    sh->reqSeq = seq;
    SetEvent (chan->req);

    HANDLE hs[2] = { chan->done, hProc };
    DWORD w = WaitForMultipleObjects (2, hs, FALSE, kAudioWaitMs);
    for (int guard = 0; w == WAIT_OBJECT_0 && sh->doneSeq != seq && guard < 4; ++guard) // "done" tardío de un bloque anterior
        w = WaitForMultipleObjects (2, hs, FALSE, kAudioWaitMs);

    if (w == WAIT_OBJECT_0 && sh->doneSeq == seq)
    {
        timeouts = 0;
        for (int c = 0; c < io.getNumChannels(); ++c)
        {
            if (c < kMaxChannels) io.copyFrom (c, 0, sh->audio[c], n);
            else                  io.clear (c, 0, n);
        }
        return;
    }

    if (! fx) io.clear(); // silencio; el DAW sigue vivo (un efecto deja pasar la señal seca)
    if (w == WAIT_OBJECT_0 + 1)          { deathCode = 1; state = Dead; }
    else if (++timeouts >= kMaxTimeouts) { deathCode = 2; state = Dead; }
}
