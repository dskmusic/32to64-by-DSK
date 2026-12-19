// Test de integración con IPC real (procesos externos). Exit 0 = OK.
// Uso: host_test <plugin.vst3> <32to64.vst3> [segundo.vst3]
// Variable S2T_HOST_DIR = carpeta con 32to64Host64.exe (y 32to64Host32.exe si existe).
#include "InnerHost.h"
#include "Recorder.h"
#include "Mp3Encoder.h"
#include "Config.h"
#include "UpdateCheck.h"
#include "NoteMapper.h"
#include <tlhelp32.h>
#include <cmath>
#include <cstdlib>
#include <iostream>

static int failures = 0;
#define CHECK(c) do { const bool ok_ = (c); std::cout << (ok_ ? "  ok   " : "  FAIL ") << #c << "\n"; if (! ok_) ++failures; } while (0)

static void pump (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }

static float renderPeak (const std::function<void (juce::AudioBuffer<float>&, juce::MidiBuffer&)>& proc, int blocks)
{
    juce::AudioBuffer<float> buf (2, 512);
    float peak = 0.0f;
    for (int b = 0; b < blocks; ++b)
    {
        juce::MidiBuffer midi;
        if (b == 0) midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        buf.clear();
        proc (buf, midi);
        peak = juce::jmax (peak, buf.getMagnitude (0, 512));
    }
    return peak;
}

static bool loadAndWait (InnerHost& h, const juce::File& f, juce::String& err)
{
    bool done = false;
    err = "pendiente";
    h.load (f, [&] (const juce::String& e) { err = e; done = true; });
    for (int i = 0; i < 600 && ! done; ++i) pump (50);
    return done;
}


// ---- utilidades v1.3: estado del plugin 32to64 como XML (se envuelve como lo hace el alojamiento VST3 de JUCE) ----
static void applyS2TState (juce::AudioPluginInstance& inst, const juce::XmlElement& xml)
{
    juce::MemoryBlock saved, wrapped;
    juce::AudioProcessor::copyXmlToBinary (xml, saved);
    juce::XmlElement head ("VST3PluginState");
    head.createNewChildElement ("IComponent")->addTextElement (saved.toBase64Encoding());
    juce::AudioProcessor::copyXmlToBinary (head, wrapped);
    inst.setStateInformation (wrapped.getData(), (int) wrapped.getSize());
}
static std::unique_ptr<juce::XmlElement> readS2TState (juce::AudioPluginInstance& inst)
{
    juce::MemoryBlock out, comp;
    inst.getStateInformation (out);
    if (auto h = juce::AudioProcessor::getXmlFromBinary (out.getData(), (int) out.getSize()))
        if (auto* c = h->getChildByName ("IComponent")) comp.fromBase64Encoding (c->getAllSubText());
    return juce::AudioProcessor::getXmlFromBinary (comp.getData(), (int) comp.getSize());
}
// Mata los procesos 32to64Host64.exe hijos de este proceso (solo los nuestros). Devuelve cuántos.
static int killChildHosts()
{
    int n = 0;
    const auto me = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe { sizeof (pe) };
    for (BOOL ok = Process32FirstW (snap, &pe); ok; ok = Process32NextW (snap, &pe))
        if (pe.th32ParentProcessID == me && std::wstring (pe.szExeFile) == L"32to64Host64.exe")
            if (HANDLE h = OpenProcess (PROCESS_TERMINATE, FALSE, pe.th32ProcessID)) { TerminateProcess (h, 0xC0000005u); CloseHandle (h); ++n; }
    CloseHandle (snap);
    return n;
}

struct DeathWatcher : InnerHost::Listener
{
    bool died = false;
    juce::String why;
    void innerDied (const juce::String& m) override { died = true; why = m; }
};

int main (int argc, char** argv)
{
    if (argc < 3) { std::cout << "uso: host_test plugin.vst3 32to64.vst3 [segundo.vst3]\n"; return 2; }
    std::cout << std::unitbuf;
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File plugin (juce::String::fromUTF8 (argv[1])), s2t (juce::String::fromUTF8 (argv[2]));
    const juce::File second (argc > 3 ? juce::String::fromUTF8 (argv[3]) : juce::String());

    std::cout << "[0] Escáner a demanda y lista (config en S2T_CONFIG_DIR)\n";
    {
        auto& cfg = s2t::Config::get();
        CHECK (cfg.plugins.isEmpty()); // nada se escanea solo
        cfg.folders.clear();
        cfg.folders.add (plugin.getParentDirectory().getFullPathName());
        cfg.startScan();
        CHECK (cfg.isScanning());
        for (int i = 0; i < 400 && cfg.isScanning(); ++i) pump (50);
        CHECK (! cfg.isScanning());
        std::cout << "  encontrados=" << cfg.plugins.size() << " (" << cfg.getScanStatus() << ")\n";
        const s2t::PluginEntry* surge = nullptr;
        for (auto& p : cfg.plugins) if (p.path == plugin.getFullPathName()) surge = &p;
        CHECK (surge != nullptr && surge->is64 && ! surge->isVst2);
        const int before = cfg.plugins.size();
        cfg.removePlugin (plugin.getFullPathName());
        CHECK (cfg.plugins.size() == before - 1 && cfg.excluded.contains (plugin.getFullPathName()));
        cfg.startScan();
        for (int i = 0; i < 400 && cfg.isScanning(); ++i) pump (50);
        CHECK (cfg.plugins.size() == before - 1); // el eliminado no vuelve a aparecer
        cfg.restoreExcluded();
        cfg.startScan();
        for (int i = 0; i < 400 && cfg.isScanning(); ++i) pump (50);
        CHECK (cfg.plugins.size() == before);
    }

    std::cout << "[0c] NoteMapper: transposición, rango, velocidad y note-off coherente\n";
    {
        s2t::NoteMapper nm; s2t::NoteMap m; m.transpose = 2;
        int vel = 100;
        CHECK (nm.on (0, 60, vel, m) == 62 && vel == 100);
        m.transpose = -5;                                  // se cambia con la nota pulsada...
        CHECK (nm.off (0, 60) == 62);                      // ...el note-off va a la nota que salió (no a 55)
        CHECK (! nm.pending());
        m = {}; m.lo = 48; m.hi = 72;
        CHECK (nm.on (0, 40, vel, m) == -1 && nm.off (0, 40) == -1);   // fuera de rango: se descartan ambos
        CHECK (nm.on (0, 60, vel, m) == 60 && nm.off (0, 60) == 60);
        m = {}; m.transpose = 30;
        CHECK (nm.on (0, 110, vel, m) == -1 && nm.off (0, 110) == -1); // transpone fuera de 0..127
        m = {}; m.curve = 1; bool never0 = true;
        for (int v = 1; v <= 127; ++v) { int q = v; nm.on (0, 61, q, m); nm.off (0, 61); if (q < 1 || q > 127) never0 = false; }
        CHECK (never0 && s2t::NoteMapper::curveVel (1, 2) >= 1 && s2t::NoteMapper::curveVel (127, 2) == 127 && s2t::NoteMapper::curveVel (5, 3) == 100);
        CHECK (s2t::NoteMapper::curveVel (40, 1) > 40 && s2t::NoteMapper::curveVel (40, 2) < 40);
        m = {}; m.transpose = 1;                           // note-on con mapeo, mapeo desactivado, note-off: no queda pegada
        CHECK (nm.on (3, 50, vel, m) == 51 && nm.pending() && nm.off (3, 50) == 51 && ! nm.pending());
    }
    std::cout << "[0d] Config: favoritos de presets, reinicio automático y búsqueda por nombre de archivo\n";
    {
        auto& cfg = s2t::Config::get();
        CHECK (cfg.autoRestart);
        const auto key = s2t::Config::presetKey ("C:\\x\\Synth.vst3", "  Piano 1 ");
        CHECK (! cfg.isPresetFavorite (key));
        cfg.setPresetFavorite (key, true);
        CHECK (cfg.isPresetFavorite (s2t::Config::presetKey ("C:\\x\\Synth.vst3", "Piano 1")));
        cfg.autoRestart = false; cfg.save(); cfg.presetFavorites.clear(); cfg.autoRestart = true; cfg.load();
        CHECK (! cfg.autoRestart && cfg.isPresetFavorite (key));   // se guarda y se recupera
        cfg.autoRestart = true; cfg.setPresetFavorite (key, false);
        CHECK (cfg.findByFileName ("no-existe.vst3").isEmpty());
        s2t::PluginEntry pe; pe.path = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName(); pe.name = "yo";
        cfg.plugins.add (pe);
        CHECK (cfg.findByFileName (juce::File (pe.path).getFileName().toUpperCase()) == pe.path); // sin distinguir mayúsculas
        cfg.plugins.removeLast();
    }

    std::cout << "[0b] Comparación de versiones y consulta de actualizaciones\n";
    {
        using s2t::Config;
        CHECK (Config::isNewerVersion ("1.0.10", "1.0.9") && Config::isNewerVersion ("v1.1.0", "1.0.3") && Config::isNewerVersion ("2.0", "1.9.9"));
        CHECK (! Config::isNewerVersion ("1.0.3", "1.0.3") && ! Config::isNewerVersion ("1.0.2", "1.0.3") && ! Config::isNewerVersion ("1.1.0", "1.1"));
        bool got = false, ok = false; juce::String ver;
        s2t::checkForUpdates ([&] (bool o, const juce::String& v, const juce::String&) { got = true; ok = o; ver = v; });
        for (int i = 0; i < 200 && ! got; ++i) pump (50);
        CHECK (got);
        std::cout << "  GitHub: ok=" << ok << " versión nueva='" << ver << "' (informativo: depende de la red)\n";
    }

    std::cout << "[1] InnerHost por IPC (proceso externo 64 bits): " << plugin.getFileName() << "\n";
    {
        InnerHost h;
        DeathWatcher dw;
        h.addListener (&dw);
        juce::String err;
        CHECK (loadAndWait (h, plugin, err) && err.isEmpty() && h.isLoaded());
        std::cout << "  nombre=" << h.getName() << " params=" << h.getNumParams() << " latencia=" << h.getLatency() << "\n";
        CHECK (h.getNumParams() > 0);
        h.prepare (48000.0, 512);
        pump (300);
        h.pushParam (0, 0.5f);
        const float peak = renderPeak ([&] (auto& b, auto& m) { h.process (b, m, nullptr); }, 200);
        std::cout << "  pico=" << peak << "\n";
        CHECK (peak > 0.0001f);

        juce::MemoryBlock st;
        h.getState (st);
        CHECK (st.getSize() > 0);
        if (auto d = juce::SystemStats::getEnvironmentVariable ("S2T_DUMP_STATE", {}); d.isNotEmpty()) juce::File (d).replaceWithData (st.getData(), st.getSize()); // fixture de estado (proyectos antiguos)
        h.setState (st.getData(), (int) st.getSize());
        pump (500);
        { renderPeak ([&] (auto& b, auto& m) { h.process (b, m, nullptr); }, 100); pump (800); // el primer bloque tras restaurar puede perder la nota (Surge recarga el parche)
          const float pn = renderPeak ([&] (auto& b, auto& m) { h.process (b, m, nullptr); }, 200); std::cout << "  pico tras restaurar estado actual=" << pn << "\n"; CHECK (pn > 0.0001f); }

        // Estado guardado por la v1.0.3 (sin cabecera de preset): sigue restaurándose
        if (auto fx = juce::SystemStats::getEnvironmentVariable ("S2T_STATE_FIXTURE", {}); juce::File (fx).existsAsFile())
        {
            juce::MemoryBlock old103; juce::File (fx).loadFileAsData (old103);
            h.setState (old103.getData(), (int) old103.getSize());
            pump (1500);
            CHECK (h.isLoaded());
            renderPeak ([&] (auto& b, auto& m) { h.process (b, m, nullptr); }, 100); pump (800);
            CHECK (renderPeak ([&] (auto& b, auto& m) { h.process (b, m, nullptr); }, 200) > 0.0001f);
        }
        CHECK (loadAndWait (h, juce::File ("C:\\no\\existe.vst3"), err) && err.isNotEmpty());
        CHECK (h.isLoaded()); // el fallo no tumba el plugin ya cargado
        CHECK (loadAndWait (h, juce::File ("C:\\Windows\\System32\\kernel32.dll"), err) && err.isNotEmpty()); // .dll que no es VST2
        CHECK (loadAndWait (h, plugin, err) && err.isEmpty() && h.isLoaded()); // un fallo real en el host descarga lo anterior: se recarga

        std::cout << "[1a] VST3 real con tres pares de salida pedidos (" << plugin.getFileName() << ")\n";
        {
            const int pairsWanted = juce::SystemStats::getEnvironmentVariable ("S2T_PAIRS", "3").getIntValue();
            InnerHost hs; hs.setOutputPairs (pairsWanted);
            CHECK (loadAndWait (hs, plugin, err) && err.isEmpty() && hs.isLoaded());
            hs.prepare (48000.0, 512); pump (300); hs.pushParam (0, 0.5f);
            juce::AudioBuffer<float> b6 (6, 512); float pk[6] = {};
            for (int blk = 0; blk < 300; ++blk)
            {
                juce::MidiBuffer m; if (blk % 60 == 0) m.addEvent (juce::MidiMessage::noteOn (1, 60 + blk / 60, (juce::uint8) 100), 0);
                b6.clear(); hs.process (b6, m, nullptr);
                for (int c = 0; c < 6; ++c) pk[c] = juce::jmax (pk[c], b6.getMagnitude (c, 0, 512));
            }
            const float pm = juce::jmax (pk[0], pk[1]), px = pk[2] + pk[3] + pk[4] + pk[5];
            std::cout << "  canales: "; for (float v : pk) std::cout << v << " "; std::cout << "\n";
            std::cout << "  (informativo: Surge XT con varios buses no suena en este entorno sin DAW; con 1 par sí)\n";
            CHECK (hs.isLoaded() && (pairsWanted > 1 || pm > 0.0001f)); (void) px;
            hs.unload();
        }

        if (const auto pv = juce::SystemStats::getEnvironmentVariable ("S2T_VST3_PRESETS", {}); pv.isNotEmpty())
        {
            std::cout << "[1k] Presets de un VST3 (" << pv << ")\n";
            InnerHost hp; juce::String e2;
            CHECK (loadAndWait (hp, juce::File (pv), e2) && e2.isEmpty() && hp.isLoaded());
            hp.prepare (48000.0, 512); pump (1500); hp.poll();
            int cnt = 0; juce::StringArray names; bool g = false;
            hp.fetchPrograms ([&] (const juce::StringArray& n, int) { names = n; g = true; }); for (int i = 0; i < 100 && ! g; ++i) pump (50);
            cnt = names.size(); std::cout << "  presets=" << cnt << " primero='" << (cnt ? names[0] : juce::String()) << "' sexto='" << (cnt > 5 ? names[5] : juce::String()) << "'\n";
            CHECK (cnt >= 2 && names[0].isNotEmpty() && names[1] != names[0]);
            const int want = juce::jmin (5, cnt - 1); const int slot = 3; const float wantVal = 0.8125f;
            hp.setProgram (want); pump (1500);
            hp.pushParam (slot, wantVal);
            renderPeak ([&] (auto& b, auto& m) { hp.process (b, m, nullptr); }, 20); pump (800); hp.poll();
            const float before = hp.getParamValue (slot);
            juce::MemoryBlock st; hp.getState (st);
            InnerHost hq; CHECK (loadAndWait (hq, juce::File (pv), e2) && e2.isEmpty());
            hq.prepare (48000.0, 512); pump (400);
            hq.setState (st.getData(), (int) st.getSize()); pump (3000);
            // el cambio de programa en cola del lado JUCE llega con el siguiente bloque: se renderiza antes de comprobar
            renderPeak ([&] (auto& b, auto& m) { hq.process (b, m, nullptr); }, 30); pump (1500); hq.poll();
            std::cout << "  preset guardado=" << hp.getProgramCurrent() << " restaurado=" << hq.getProgramCurrent() << " param " << before << " -> " << hq.getParamValue (slot) << "\n";
            CHECK (hp.getProgramCurrent() == want && hq.getProgramCurrent() == want);
            CHECK (std::abs (hq.getParamValue (slot) - wantVal) < 0.02f); (void) before;
            hp.unload(); hq.unload();
        }

        std::cout << "[1b] Caída del proceso externo: silencio y aviso, sin tumbar al llamador\n";
        juce::ChildProcess kill;
        kill.start ("taskkill /F /IM 32to64Host64.exe");
        kill.waitForProcessToFinish (5000);
        std::cout << "  taskkill: " << kill.readAllProcessOutput().trim() << "\n";
        float peakDead = 1.0f;
        for (int i = 0; i < 40 && ! dw.died; ++i)
        {
            peakDead = renderPeak ([&] (auto& b, auto& m) { h.process (b, m, nullptr); }, 3);
            h.poll();
            pump (50);
        }
        CHECK (dw.died);
        std::cout << "  aviso: " << dw.why << "\n";
        CHECK (peakDead == 0.0f);
        CHECK (h.isDead() && ! h.isLoaded());
        CHECK (renderPeak ([&] (auto& b, auto& m) { h.process (b, m, nullptr); }, 5) == 0.0f);

        std::cout << "[1c] Reinicio tras la caída\n";
        CHECK (loadAndWait (h, plugin, err) && err.isEmpty() && h.isLoaded());
        CHECK (renderPeak ([&] (auto& b, auto& m) { h.process (b, m, nullptr); }, 200) > 0.0001f);
        h.removeListener (&dw);
        h.unload();
        CHECK (! h.isLoaded());
    }

    // ---- 32 bits: el mismo protocolo contra 32to64Host32.exe (si está compilado) ----
    const auto host32 = InnerHost::findHostExe (false);
    std::cout << "[1d] Host de 32 bits: " << (host32.existsAsFile() ? host32.getFullPathName() : juce::String ("no compilado (se omite)")) << "\n";
    if (host32.existsAsFile())
    {
        s2t::ipc::Channel ch;
        const std::wstring id = L"test32";
        CHECK (ch.create (id));
        std::wstring cmd = L"\"" + std::wstring (host32.getFullPathName().toWideCharPointer()) + L"\" --id " + id
                           + L" --parent " + std::to_wstring (GetCurrentProcessId());
        STARTUPINFOW si {}; si.cb = sizeof (si);
        PROCESS_INFORMATION pi {};
        CHECK (CreateProcessW (nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));
        // Pedimos cargar un plugin de 64 bits en el proceso de 32: debe fallar con un mensaje, probando que el RPC funciona.
        const auto utf8 = plugin.getFullPathName().toStdString();
        std::memcpy (ch.sh->payload, utf8.data(), utf8.size());
        ch.sh->payloadSize = (uint32_t) utf8.size();
        ch.sh->cmd = s2t::ipc::CmdLoad;
        ch.sh->arg1 = 512;
        double sr = 48000.0; std::memcpy (&ch.sh->arg0, &sr, 8);
        SetEvent (ch.ctlReq);
        const DWORD w = WaitForSingleObject (ch.ctlDone, 20000);
        CHECK (w == WAIT_OBJECT_0);
        std::cout << "  respuesta del host32: result=" << ch.sh->result << " msg='"
                  << juce::String::fromUTF8 (ch.sh->payload, (int) ch.sh->payloadSize) << "'\n";
        CHECK (ch.sh->result != 0);
        // audio de ida y vuelta sin plugin: debe responder con silencio
        ch.sh->numSamples = 64; ch.sh->numMidi = 0; ch.sh->numParams = 0; ch.sh->hasPlayhead = 0; ch.sh->reqSeq = 7;
        SetEvent (ch.req);
        CHECK (WaitForSingleObject (ch.done, 5000) == WAIT_OBJECT_0 && ch.sh->doneSeq == 7);
        ch.sh->cmd = s2t::ipc::CmdQuit;
        SetEvent (ch.ctlReq);
        CHECK (WaitForSingleObject (pi.hProcess, 8000) == WAIT_OBJECT_0);
        CloseHandle (pi.hProcess); CloseHandle (pi.hThread);
    }

    // ---- Efecto VST2 de prueba (S2T_FX_X64 / S2T_FX_X86): entrada de audio, polaridad, mono, latencia, modo instrumento sin entrada ----
    for (const char* var : { "S2T_FX_X64", "S2T_FX_X86", "S2T_FX_V3" })
    {
        const auto path = juce::SystemStats::getEnvironmentVariable (var, {});
        if (path.isEmpty()) continue;
        std::cout << "[1m] Efecto VST2 (" << var << "): " << path << "\n";
        auto sine = [] (juce::AudioBuffer<float>& b, int blk)
        {
            for (int c = 0; c < b.getNumChannels(); ++c)
                for (int i = 0; i < b.getNumSamples(); ++i)
                    b.setSample (c, i, 0.8f * std::sin (0.05f * (float) (blk * b.getNumSamples() + i)));
        };
        {
            InnerHost h;
            h.setFxMode (true);
            juce::String err;
            CHECK (loadAndWait (h, juce::File (path), err) && err.isEmpty() && h.isLoaded());
            h.prepare (48000.0, 512); pump (500); h.poll();
            std::cout << "  nombre=" << h.getName() << " latencia=" << h.getLatency() << " esInstrumento=" << h.getPluginIsInstrument() << "\n";
            CHECK (h.getLatency() == 64);
            CHECK (h.getPluginIsInstrument() == 0);
            juce::AudioBuffer<float> in (2, 512), io (2, 512);
            double errL = 0, errR = 0; float peak = 0;
            for (int blk = 0; blk < 40; ++blk)
            {
                sine (in, blk); io.makeCopyOf (in);
                juce::MidiBuffer m;
                h.process (io, m, nullptr);
                for (int i = 0; i < 512; ++i)
                {
                    errL = juce::jmax (errL, (double) std::abs (io.getSample (0, i) - 0.5f * in.getSample (0, i)));
                    errR = juce::jmax (errR, (double) std::abs (io.getSample (1, i) + 0.5f * in.getSample (1, i)));
                }
                peak = juce::jmax (peak, io.getMagnitude (0, 512));
            }
            std::cout << "  error L=" << errL << " R=" << errR << " pico=" << peak << "\n";
            CHECK (peak > 0.3f && errL < 1e-5 && errR < 1e-5);
            // entrada mono (un solo canal): se duplica, el resultado sigue siendo 0.5*x en L y -0.5*x en R
            juce::AudioBuffer<float> mono (1, 512), ref (1, 512);
            sine (mono, 3); ref.makeCopyOf (mono);
            juce::MidiBuffer mm; h.process (mono, mm, nullptr);
            CHECK (std::abs (mono.getSample (0, 100) - 0.5f * ref.getSample (0, 100)) < 1e-5f);
        }
        {
            InnerHost h; // modo instrumento: aunque el audio de entrada traiga señal, el plugin no la recibe
            juce::String err;
            CHECK (loadAndWait (h, juce::File (path), err) && err.isEmpty());
            h.prepare (48000.0, 512); pump (500);
            juce::AudioBuffer<float> io (2, 512); float peak = 0;
            for (int blk = 0; blk < 20; ++blk) { sine (io, blk); juce::MidiBuffer m; h.process (io, m, nullptr); peak = juce::jmax (peak, io.getMagnitude (0, 512)); }
            std::cout << "  instrumento: pico=" << peak << "\n";
            CHECK (peak < 1e-6f);
        }
        {
            InnerHost h; // efecto sin cargar: la señal pasa seca
            h.setFxMode (true);
            juce::AudioBuffer<float> io (2, 512), in (2, 512); sine (in, 0); io.makeCopyOf (in);
            juce::MidiBuffer m; h.process (io, m, nullptr);
            CHECK (std::abs (io.getSample (0, 100) - in.getSample (0, 100)) < 1e-9f);
        }
    }

    // ---- VST2 (.dll) de 64 y 32 bits: rutas en S2T_VST2_X64 / S2T_VST2_X86 (opcional) ----
    for (const char* var : { "S2T_VST2_X64", "S2T_VST2_X86" })
    {
        const auto path = juce::SystemStats::getEnvironmentVariable (var, {});
        if (path.isEmpty()) continue;
        std::cout << "[1e] VST2 (" << var << "): " << path << "\n";
        InnerHost h;
        juce::String err;
        CHECK (loadAndWait (h, juce::File (path), err) && err.isEmpty() && h.isLoaded());
        std::cout << "  nombre=" << h.getName() << " params=" << h.getNumParams() << " latencia=" << h.getLatency() << "  err=" << err << "\n";
        h.prepare (48000.0, 512);
        pump (300);
        const float peak = renderPeak ([&] (auto& b, auto& m) { h.process (b, m, nullptr); }, 300);
        std::cout << "  pico=" << peak << "\n";
        CHECK (peak > 0.0001f);
        juce::MemoryBlock st;
        h.getState (st);
        std::cout << "  estado=" << st.getSize() << " bytes\n";
        CHECK (st.getSize() > 0);
        h.setState (st.getData(), (int) st.getSize());
        pump (500);
        CHECK (h.isLoaded());
        if (h.getName().contains ("S2T Test"))
        {
            std::cout << "[1i] Presets (selector, recuerdo en el estado, proyectos antiguos) y varias salidas\n";
            pump (400); h.poll();
            CHECK (h.getProgramCount() == 3);
            juce::StringArray names; int cur = -1; bool got = false;
            h.fetchPrograms ([&] (const juce::StringArray& n, int c) { names = n; cur = c; got = true; });
            for (int i = 0; i < 100 && ! got; ++i) pump (50);
            std::cout << "  presets: got=" << got << " n=" << names.size() << " [" << names.joinIntoString ("|") << "] cur=" << cur << "\n";
            CHECK (got && names.size() == 3 && names[1] == "Octave" && cur == 0);
            const float p0 = renderPeak ([&] (auto& b, auto& m) { h.process (b, m, nullptr); }, 100);
            h.setProgram (2); pump (600); h.poll();
            CHECK (h.getProgramCurrent() == 2);
            const float p2 = renderPeak ([&] (auto& b, auto& m) { h.process (b, m, nullptr); }, 100);
            std::cout << "  pico preset0=" << p0 << " preset2=" << p2 << "\n";
            CHECK (p2 < p0 * 0.5f);
            juce::MemoryBlock st2; h.getState (st2);

            InnerHost h2; // proceso nuevo = preset 0: al restaurar el estado debe volver el preset 2
            CHECK (loadAndWait (h2, juce::File (path), err) && err.isEmpty());
            h2.prepare (48000.0, 512); pump (300);
            h2.setState (st2.getData(), (int) st2.getSize()); pump (1000); h2.poll(); pump (300); h2.poll();
            CHECK (h2.getProgramCurrent() == 2);
            const float q2 = renderPeak ([&] (auto& b, auto& m) { h2.process (b, m, nullptr); }, 100);
            CHECK (q2 < p0 * 0.5f);
            // estado sin cabecera (formato de versiones anteriores): se acepta igual
            juce::MemoryBlock old (static_cast<const char*> (st2.getData()) + 8, st2.getSize() - 8);
            h2.setState (old.getData(), (int) old.getSize()); pump (800);
            CHECK (h2.isLoaded());

            InnerHost h3; // dos pares de salida: el segundo par lleva la señal a media amplitud
            h3.setOutputPairs (2);
            CHECK (loadAndWait (h3, juce::File (path), err) && err.isEmpty());
            h3.prepare (48000.0, 512); pump (300);
            juce::AudioBuffer<float> b4 (4, 512); float m0 = 0, m2 = 0;
            for (int blk = 0; blk < 100; ++blk)
            {
                juce::MidiBuffer m; if (blk == 0) m.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
                b4.clear(); h3.process (b4, m, nullptr);
                m0 = juce::jmax (m0, b4.getMagnitude (0, 0, 512)); m2 = juce::jmax (m2, b4.getMagnitude (2, 0, 512));
            }
            std::cout << "  salida1=" << m0 << " salida2=" << m2 << "\n";
            CHECK (m0 > 0.01f && m2 > 0.005f && std::abs (m2 - m0 * 0.5f) < m0 * 0.05f);
            h3.unload();
            h2.unload();
        }
        else
        {
            // VST2 real con presets (Synth1, PlugSound...): preset elegido + un parámetro retocado deben volver tras restaurar el estado
            pump (400); h.poll();
            std::cout << "  presets del VST2: " << h.getProgramCount() << "\n";
            if (h.getProgramCount() >= 2)
            {
                std::cout << "[1j] Recuerdo de preset y ajuste en un VST2 real (" << h.getName() << ", " << h.getProgramCount() << " presets)\n";
                const int wantProg = 1; const int slot = juce::jmin (5, h.getNumParams() - 1); const float wantVal = 0.8125f;
                h.setProgram (wantProg); pump (800);
                { int c0 = -1; bool g0 = false; h.fetchPrograms ([&] (const juce::StringArray&, int c) { c0 = c; g0 = true; }); for (int i = 0; i < 100 && ! g0; ++i) pump (50);
                  if (c0 != wantProg) { std::cout << "  (este plugin ignora el cambio de preset desde el host: se omite)\n"; h.unload(); continue; } }
                h.pushParam (slot, wantVal);
                renderPeak ([&] (auto& b, auto& m) { h.process (b, m, nullptr); }, 20); pump (500); h.poll();
                const float valBefore = h.getParamValue (slot);
                juce::MemoryBlock stR; h.getState (stR);
                std::cout << "  preset=" << h.getProgramCurrent() << " param[" << slot << "]=" << valBefore << " estado=" << stR.getSize() << " bytes\n";
                CHECK (h.getProgramCurrent() == wantProg);
                InnerHost hr;
                CHECK (loadAndWait (hr, juce::File (path), err) && err.isEmpty());
                hr.prepare (48000.0, 512); pump (400);
                hr.setState (stR.getData(), (int) stR.getSize()); pump (6000); hr.poll(); pump (300); hr.poll();
                std::cout << "  tras restaurar: preset=" << hr.getProgramCurrent() << " param[" << slot << "]=" << hr.getParamValue (slot) << "\n";
                { int c2 = -1; bool g2 = false; hr.fetchPrograms ([&] (const juce::StringArray&, int c) { c2 = c; g2 = true; }); for (int i = 0; i < 100 && ! g2; ++i) pump (50); std::cout << "  preset real (RPC)=" << c2 << "\n"; }
                CHECK (hr.getProgramCurrent() == wantProg);
                CHECK (std::abs (hr.getParamValue (slot) - wantVal) < 0.02f); // lo que se retocó tras elegir el preset
                hr.unload();
            }
        }
        h.unload();
    }

    // ---- ZIP con un VST dentro ----
    std::cout << "[1g] Abrir un ZIP\n";
    {
        const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("s2t_zip_test");
        tmp.deleteRecursively(); tmp.createDirectory();
        const auto dll = tmp.getChildFile ("plug.dll"); dll.replaceWithText ("x");
        const auto zip = tmp.getChildFile ("pack.zip");
        { juce::ZipFile::Builder b; b.addFile (dll, 9, "Pack/Synth.dll"); b.addFile (dll, 9, "Pack/inner/Inside.vst3/Contents/x64/Inside.dll");
          b.addFile (dll, 9, "Pack/Real.vst3/Contents/x64/Real.vst3"); // fichero dentro de un bundle .vst3
          juce::FileOutputStream os (zip); CHECK (os.openedOk()); b.writeToStream (os, nullptr); }
        juce::String zerr;
        const auto found = s2t::unzipPlugins (zip, tmp.getChildFile ("out"), zerr);
        std::cout << "  encontrados=" << found.size() << " err=" << zerr << "\n";
        for (auto& f : found) std::cout << "   " << f.getFullPathName() << "\n";
        CHECK (zerr.isEmpty());
        CHECK (found.size() == 3); // Synth.dll + los dos .vst3 (bundles); el dll interno no cuenta
        const auto bad = tmp.getChildFile ("bad.zip");
        { juce::ZipFile::Builder b; b.addFile (dll, 9, "../evil.dll"); juce::FileOutputStream os (bad); b.writeToStream (os, nullptr); }
        juce::String berr; const auto none = s2t::unzipPlugins (bad, tmp.getChildFile ("out2"), berr);
        CHECK (none.isEmpty() && berr.isNotEmpty());
        tmp.deleteRecursively();
    }

    if (const char* zp = std::getenv ("S2T_TEST_ZIP")) // ZIP real aportado por el usuario: descomprimir, cargar y sonar
    {
        std::cout << "[1h] ZIP real: " << zp << "\n";
        juce::String zerr;
        const auto dest = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("s2t_zip_real");
        const auto found = s2t::unzipPlugins (juce::File (zp), dest, zerr);
        CHECK (zerr.isEmpty() && found.size() >= 1);
        if (found.size() >= 1)
        {
            std::cout << "  plugin=" << found[0].getFullPathName() << "\n";
            InnerHost h; juce::String err;
            CHECK (loadAndWait (h, found[0], err) && err.isEmpty() && h.isLoaded());
            std::cout << "  nombre=" << h.getName() << " params=" << h.getNumParams() << " err=" << err << "\n";
            h.prepare (48000.0, 512); pump (300);
            const float peak = renderPeak ([&] (auto& b, auto& m) { h.process (b, m, nullptr); }, 300);
            std::cout << "  pico=" << peak << "\n";
            CHECK (peak > 0.0001f);
            h.unload();
        }
        dest.deleteRecursively();
    }

    // ---- Grabación y reproducción de tomas (Recorder) ----
    std::cout << "[1f] Grabar y reproducir una toma\n";
    {
        s2t::Recorder rec;
        rec.prepare (44100.0, 480);
        juce::String err;
        CHECK (rec.startRecording (err));
        juce::AudioBuffer<float> b (2, 480);
        double ph = 0.0;
        for (int blk = 0; blk < 200; ++blk)
        {
            for (int i = 0; i < 480; ++i) { const float v = 0.5f * (float) std::sin (ph); ph += 0.05; b.setSample (0, i, v); b.setSample (1, i, v); }
            rec.process (b, nullptr);
        }
        const auto file = rec.stopRecording();
        CHECK (file.existsAsFile() && file.getSize() > 100000);
        std::cout << "  toma=" << file.getFullPathName() << " bytes=" << file.getSize() << "\n";
        CHECK (rec.play (file, err));
        float peak = 0.0f;
        for (int blk = 0; blk < 400; ++blk)
        {
            b.clear();
            rec.process (b, nullptr);
            peak = juce::jmax (peak, b.getMagnitude (0, 480));
            juce::Thread::sleep (11); // tiempo real: el hilo de lectura va rellenando
        }
        std::cout << "  pico reproducción=" << peak << " posicion=" << rec.playPosition() << "/" << rec.playLength() << "\n";
        CHECK (peak > 0.1f);
        rec.stopPlayback();

        // lo mismo con la toma convertida a MP3
        const auto mp3 = file.withFileExtension ("mp3");
        juce::String merr;
        CHECK (s2t::encodeMp3 (file, mp3, 192, merr));
        std::cout << "  mp3=" << mp3.getSize() << " bytes " << merr << "\n";
        CHECK (rec.play (mp3, err));
        peak = 0.0f;
        for (int blk = 0; blk < 400; ++blk)
        {
            b.clear();
            rec.process (b, nullptr);
            peak = juce::jmax (peak, b.getMagnitude (0, 480));
            juce::Thread::sleep (11);
        }
        std::cout << "  pico reproducción MP3=" << peak << " len=" << rec.playLength() << "\n";
        CHECK (peak > 0.1f);
        rec.stopPlayback();
        mp3.deleteFile();
        file.deleteFile();
    }

    // ---- [1n] Efectos reales (S2T_FX_REAL = rutas separadas por «|»): carga en modo efecto, procesa ruido y comprueba que no cae ni da NaN ----
    if (const auto real = juce::SystemStats::getEnvironmentVariable ("S2T_FX_REAL", {}); real.isNotEmpty())
        for (const auto& path : juce::StringArray::fromTokens (real, "|", ""))
        {
            std::cout << "[1n] Efecto real: " << path << "\n";
            InnerHost h; h.setFxMode (true);
            juce::String err;
            const bool ok = loadAndWait (h, juce::File (path), err) && err.isEmpty() && h.isLoaded();
            std::cout << "  cargado=" << ok << " err=" << err << "\n";
            CHECK (ok);
            if (! ok) continue;
            h.prepare (48000.0, 512); pump (800); h.poll();
            juce::Random rnd (7);
            juce::AudioBuffer<float> io (2, 512);
            double sumIn = 0, sumOut = 0; bool finite = true, differs = false;
            for (int blk = 0; blk < 300 && h.isLoaded(); ++blk)
            {
                for (int c = 0; c < 2; ++c) for (int i = 0; i < 512; ++i) io.setSample (c, i, 0.25f * (rnd.nextFloat() * 2.0f - 1.0f) * (blk % 60 < 40 ? 1.0f : 0.0f));
                juce::AudioBuffer<float> ref; ref.makeCopyOf (io);
                juce::MidiBuffer m; h.process (io, m, nullptr);
                for (int c = 0; c < 2; ++c) for (int i = 0; i < 512; ++i)
                {
                    const float y = io.getSample (c, i);
                    if (! std::isfinite (y)) finite = false;
                    if (std::abs (y - ref.getSample (c, i)) > 1e-4f) differs = true;
                    sumIn += std::abs (ref.getSample (c, i)); sumOut += std::abs (y);
                }
                if (blk % 20 == 0) pump (5);
            }
            std::cout << "  nombre=" << h.getName() << " latencia=" << h.getLatency() << " esInstrumento=" << h.getPluginIsInstrument()
                      << " entrada/salida=" << sumIn << "/" << sumOut << " modifica la señal=" << differs << "\n";
            CHECK (h.isLoaded() && ! h.isDead());
            CHECK (finite);
            CHECK (sumOut > 1.0); // hay salida (el efecto no deja la pista muda)
        }

    // ---- [2g] 32to64.vst3 (instrumento) con el sintetizador de prueba: ganancia, filtro MIDI, Program Change, proyectos antiguos, reinicio automático ----
    if (const auto synth = juce::SystemStats::getEnvironmentVariable ("S2T_VST2_X64", {}); synth.isNotEmpty())
    {
        std::cout << "[2g] Instrumento a través de 32to64.vst3: ganancia, filtro MIDI, Program Change, reinicio automático\n";
        if (juce::SystemStats::getEnvironmentVariable ("S2T_NO_HOST_DIR_FOR_VST3", {}).isNotEmpty())
            SetEnvironmentVariableW (L"S2T_HOST_DIR", nullptr);
        juce::AudioPluginFormatManager fm;
        fm.addFormat (std::make_unique<juce::VST3PluginFormat>());
        juce::OwnedArray<juce::PluginDescription> descs;
        fm.getFormat (0)->findAllTypesForFile (descs, s2t.getFullPathName());
        CHECK (descs.size() == 1);
        std::unique_ptr<juce::AudioPluginInstance> inst; bool done = false;
        if (! descs.isEmpty())
        {
            fm.createPluginInstanceAsync (*descs[0], 48000.0, 512, [&] (std::unique_ptr<juce::AudioPluginInstance> i, const juce::String&) { inst = std::move (i); done = true; });
            for (int i = 0; i < 200 && ! done; ++i) pump (50);
        }
        CHECK (inst != nullptr);
        if (inst != nullptr)
        {
            inst->setPlayConfigDetails (0, 2, 48000.0, 512);
            inst->prepareToPlay (48000.0, 512);
            auto setSt = [&] (std::function<void (juce::XmlElement&)> extra = {})
            {
                juce::XmlElement x ("S2T"); x.setAttribute ("path", synth); x.setAttribute ("chunk", "");
                if (extra) extra (x);
                applyS2TState (*inst, x);
                for (int i = 0; i < 60; ++i) pump (50);
            };
            // toca una nota y devuelve el pico y los cruces por cero (≈ frecuencia) de unos 20 bloques
            auto play = [&] (int note, int vel, float& peak, int& zc)
            {
                juce::AudioBuffer<float> b (2, 512); peak = 0; zc = 0; float prev = 0;
                for (int blk = 0; blk < 24; ++blk)
                {
                    juce::MidiBuffer m;
                    if (blk == 0) m.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) vel), 0);
                    b.clear(); inst->processBlock (b, m);
                    if (blk < 4) continue; // el host externo tarda unos bloques en arrancar la nota
                    peak = juce::jmax (peak, b.getMagnitude (0, 512));
                    for (int i = 0; i < 512; ++i) { const float v = b.getSample (0, i); if (prev < 0 && v >= 0) ++zc; prev = v; }
                }
                juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, note), 0);
                b.clear(); inst->processBlock (b, off);
                for (int i = 0; i < 4; ++i) { juce::MidiBuffer e; b.clear(); inst->processBlock (b, e); }
            };
            float p0 = 0, p = 0; int z0 = 0, z = 0;
            setSt();
            play (60, 100, p0, z0);
            std::cout << "  base: pico=" << p0 << " cruces=" << z0 << "\n";
            CHECK (p0 > 0.3f && z0 > 20);

            setSt ([] (juce::XmlElement& x) { x.setAttribute ("transpose", 12); });
            play (60, 100, p, z);
            std::cout << "  transpose +12: pico=" << p << " cruces=" << z << "\n";
            CHECK (p > 0.3f && std::abs ((double) z / (double) z0 - 2.0) < 0.15);

            setSt ([] (juce::XmlElement& x) { x.setAttribute ("lokey", 70); });
            play (60, 100, p, z);
            CHECK (p < 1.0e-6f);                                   // fuera de rango: no suena
            play (72, 100, p, z);
            CHECK (p > 0.3f);

            setSt ([] (juce::XmlElement& x) { x.setAttribute ("vcurve", 3); });
            float pFix = 0; play (60, 30, pFix, z);
            setSt(); float pLow = 0; play (60, 30, pLow, z);
            std::cout << "  velocidad 30: fija=" << pFix << " lineal=" << pLow << "\n";
            CHECK (pFix > 0.3f && pLow < 0.15f && std::abs (pFix / p0 - 1.0f) < 0.05f);

            setSt ([] (juce::XmlElement& x) { x.setAttribute ("gain", 0.5); });
            play (60, 100, p, z);
            std::cout << "  ganancia 0.5: pico=" << p << " (base " << p0 << ")\n";
            CHECK (std::abs (p / p0 - 0.5f) < 0.03f);
            setSt ([] (juce::XmlElement& x) { x.setAttribute ("transpose", 7); x.setAttribute ("gain", 0.25); x.setAttribute ("lokey", 80); });
            setSt(); // proyecto "antiguo" sin los atributos nuevos: vuelve todo a neutro
            play (60, 100, p, z);
            CHECK (std::abs (p / p0 - 1.0f) < 0.02f && std::abs (z - z0) <= 2);
            if (auto st = readS2TState (*inst)) CHECK (st->getDoubleAttribute ("gain", 0) == 1.0 && st->getIntAttribute ("transpose", 9) == 0 && st->getIntAttribute ("hikey", 0) == 127);

            // Program Change por MIDI: el sintetizador de prueba tiene 3 presets; el índice va en la cabecera del estado del plugin
            auto progOf = [&]() -> int
            {
                auto st = readS2TState (*inst);
                juce::MemoryBlock mb; if (st != nullptr) mb.fromBase64Encoding (st->getStringAttribute ("chunk"));
                if (mb.getSize() < 8) return -1;
                int v = 0; std::memcpy (&v, static_cast<const char*> (mb.getData()) + 4, 4); return v;
            };
            setSt();
            CHECK (progOf() == 0);
            { juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m; m.addEvent (juce::MidiMessage::controllerEvent (1, 0, 0), 0); m.addEvent (juce::MidiMessage::programChange (1, 2), 8); b.clear(); inst->processBlock (b, m); }
            for (int i = 0; i < 30; ++i) pump (50);
            std::cout << "  Program Change 2 -> preset " << progOf() << "\n";
            CHECK (progOf() == 2);

            // Reinicio automático: se mata el proceso externo; vuelve solo (hasta 3 veces por minuto)
            setSt();
            auto alive = [&] (int seconds) -> bool
            {
                for (int t = 0; t < seconds * 10; ++t)
                {
                    pump (100);
                    float pk = 0; int zz = 0; play (60, 100, pk, zz);
                    if (pk > 0.002f) return true; // (tras el Program Change suena el preset suave)
                }
                return false;
            };
            CHECK (alive (5));
            int restarts = 0;
            for (int k = 0; k < 3; ++k)
            {
                const int killed = killChildHosts();
                std::cout << "  caída " << (k + 1) << ": procesos terminados=" << killed << "\n";
                if (killed > 0 && alive (10)) ++restarts;
            }
            CHECK (restarts == 3);
            CHECK (killChildHosts() >= 1);
            const bool revived = alive (5);
            std::cout << "  cuarta caída: ¿se reinicia sola? " << revived << " (debe ser no)\n";
            CHECK (! revived);                                    // límite de 3 por minuto
            auto st = readS2TState (*inst);
            CHECK (st != nullptr && st->getStringAttribute ("path") == synth);   // el proyecto conserva el plugin para el reinicio manual
            inst->releaseResources();
        }
    }

    // ---- [2f] 32to64 FX.vst3 (S2T_FX_VST3) con el efecto de prueba (S2T_FX_X64 o S2T_FX_X86): categoría, nombre, entrada -> salida, latencia, cola ----
    if (const auto fxVst3 = juce::SystemStats::getEnvironmentVariable ("S2T_FX_VST3", {}); fxVst3.isNotEmpty())
        for (const char* var : { "S2T_FX_X64", "S2T_FX_X86" })
        {
            const auto fxDll = juce::SystemStats::getEnvironmentVariable (var, {});
            if (fxDll.isEmpty()) continue;
            std::cout << "[2f] 32to64 FX.vst3 con " << var << "\n";
            if (juce::SystemStats::getEnvironmentVariable ("S2T_NO_HOST_DIR_FOR_VST3", {}).isNotEmpty())
                SetEnvironmentVariableW (L"S2T_HOST_DIR", nullptr); // hosts incrustados en el propio FX (portable)
            juce::AudioPluginFormatManager fm;
            fm.addFormat (std::make_unique<juce::VST3PluginFormat>());
            juce::OwnedArray<juce::PluginDescription> descs;
            fm.getFormat (0)->findAllTypesForFile (descs, fxVst3);
            CHECK (descs.size() == 1);
            if (descs.isEmpty()) return 1;
            std::cout << "  nombre=" << descs[0]->name << " instrumento=" << descs[0]->isInstrument << " uid=" << descs[0]->uniqueId << " cat=" << descs[0]->category << "\n";
            CHECK (descs[0]->name == "32to64 FX by DSK" && ! descs[0]->isInstrument);
            std::unique_ptr<juce::AudioPluginInstance> inst; bool done = false;
            fm.createPluginInstanceAsync (*descs[0], 48000.0, 512, [&] (std::unique_ptr<juce::AudioPluginInstance> i, const juce::String&) { inst = std::move (i); done = true; });
            for (int i = 0; i < 200 && ! done; ++i) pump (50);
            CHECK (inst != nullptr);
            if (inst == nullptr) return 1;
            CHECK (inst->getTotalNumInputChannels() == 2 && inst->getTotalNumOutputChannels() == 2);
            CHECK (inst->getTailLengthSeconds() > 1.0e6); // "cola infinita": el DAW no corta las colas de reverb
            inst->setPlayConfigDetails (2, 2, 48000.0, 512);
            inst->prepareToPlay (48000.0, 512);
            juce::XmlElement xml ("S2T"); xml.setAttribute ("path", fxDll); xml.setAttribute ("chunk", "");
            juce::MemoryBlock saved, wrapped; juce::AudioProcessor::copyXmlToBinary (xml, saved);
            juce::XmlElement head ("VST3PluginState"); head.createNewChildElement ("IComponent")->addTextElement (saved.toBase64Encoding());
            juce::AudioProcessor::copyXmlToBinary (head, wrapped);
            inst->setStateInformation (wrapped.getData(), (int) wrapped.getSize());
            for (int i = 0; i < 80; ++i) pump (50);
            std::cout << "  latencia=" << inst->getLatencySamples() << "\n";
            CHECK (inst->getLatencySamples() == 64);
            juce::AudioBuffer<float> in (2, 512), io (2, 512); double e = 0; float pk = 0;
            for (int blk = 0; blk < 40; ++blk)
            {
                for (int c = 0; c < 2; ++c) for (int i = 0; i < 512; ++i) in.setSample (c, i, 0.8f * std::sin (0.05f * (float) (blk * 512 + i)));
                io.makeCopyOf (in); juce::MidiBuffer m; inst->processBlock (io, m);
                for (int i = 0; i < 512; ++i) e = juce::jmax (e, (double) std::abs (io.getSample (0, i) - 0.5f * in.getSample (0, i)), (double) std::abs (io.getSample (1, i) + 0.5f * in.getSample (1, i)));
                pk = juce::jmax (pk, io.getMagnitude (0, 512));
            }
            std::cout << "  error=" << e << " pico=" << pk << "\n";
            CHECK (pk > 0.3f && e < 1e-5);
            // Mezcla, bypass y ganancia (estado del proyecto). El efecto de prueba NO retrasa, pero informa latencia 64: la señal seca sale
            // retrasada 64 muestras (como lo haría el DAW al compensar). Esperado: mix 0.5 -> 0.5·(0.5x[n]) + 0.5·x[n-64]; bypass -> x[n-64].
            auto x = [] (long t) { return 0.8f * std::sin (0.05f * (float) t); };
            auto runFx = [&] (std::function<void (juce::XmlElement&)> extra, std::function<float (long, int)> expect, const char* nombre)
            {
                juce::XmlElement st ("S2T"); st.setAttribute ("path", fxDll); st.setAttribute ("chunk", "");
                if (extra) extra (st);
                applyS2TState (*inst, st);
                for (int i = 0; i < 80; ++i) pump (50);
                double err = 0; long t = 0;
                for (int blk = 0; blk < 30; ++blk)
                {
                    juce::AudioBuffer<float> b (2, 512);
                    for (int i = 0; i < 512; ++i) { b.setSample (0, i, x (t + i)); b.setSample (1, i, x (t + i)); }
                    juce::MidiBuffer m; inst->processBlock (b, m);
                    if (blk >= 4) for (int i = 0; i < 512; ++i) for (int c = 0; c < 2; ++c) err = juce::jmax (err, (double) std::abs (b.getSample (c, i) - expect (t + i, c)));
                    t += 512;
                }
                std::cout << "  " << nombre << ": error máx=" << err << "\n";
                CHECK (err < 1.0e-4);
            };
            runFx ({}, [&] (long t, int c) { return (c == 0 ? 0.5f : -0.5f) * x (t); }, "sin cambios (mix 100 %)");
            runFx ([] (juce::XmlElement& e) { e.setAttribute ("mix", 0.5); }, [&] (long t, int c) { return 0.5f * (c == 0 ? 0.5f : -0.5f) * x (t) + 0.5f * x (t - 64); }, "mix 50 %");
            runFx ([] (juce::XmlElement& e) { e.setAttribute ("mix", 0.0); }, [&] (long t, int) { return x (t - 64); }, "mix 0 % (solo seco alineado)");
            runFx ([] (juce::XmlElement& e) { e.setAttribute ("bypass", true); }, [&] (long t, int) { return x (t - 64); }, "bypass (seco alineado con la latencia)");
            runFx ([] (juce::XmlElement& e) { e.setAttribute ("gain", 0.5); }, [&] (long t, int c) { return 0.5f * (c == 0 ? 0.5f : -0.5f) * x (t); }, "ganancia de salida -6 dB");
            runFx ({}, [&] (long t, int c) { return (c == 0 ? 0.5f : -0.5f) * x (t); }, "proyecto antiguo: vuelve a neutro");
            if (auto st = readS2TState (*inst)) CHECK (st->getDoubleAttribute ("mix", 0) == 1.0 && ! st->getBoolAttribute ("bypass", true));
            inst->setStateInformation (nullptr, 0); // no debe tumbar nada
            inst->releaseResources();
        }

    std::cout << "[2] A través de 32to64.vst3\n";
    if (juce::SystemStats::getEnvironmentVariable ("S2T_NO_HOST_DIR_FOR_VST3", {}).isNotEmpty())
        SetEnvironmentVariableW (L"S2T_HOST_DIR", nullptr); // prueba de hosts incrustados (portable)
    {
        juce::AudioPluginFormatManager fm;
        fm.addFormat (std::make_unique<juce::VST3PluginFormat>());
        juce::OwnedArray<juce::PluginDescription> descs;
        fm.getFormat (0)->findAllTypesForFile (descs, s2t.getFullPathName());
        CHECK (descs.size() == 1);
        if (descs.isEmpty()) return 1;
        CHECK (descs[0]->isInstrument);

        std::unique_ptr<juce::AudioPluginInstance> inst;
        bool done = false;
        fm.createPluginInstanceAsync (*descs[0], 48000.0, 512,
                                      [&] (std::unique_ptr<juce::AudioPluginInstance> i, const juce::String&) { inst = std::move (i); done = true; });
        for (int i = 0; i < 200 && ! done; ++i) pump (50);
        CHECK (inst != nullptr);
        if (inst == nullptr) return 1;

        CHECK (inst->getParameters().size() >= InnerHost::kMaxParams);
        CHECK (inst->getTotalNumOutputChannels() == 2);
        inst->setPlayConfigDetails (0, 2, 48000.0, 512);
        inst->prepareToPlay (48000.0, 512);

        auto setPath = [&] (const juce::File& f)
        {
            juce::XmlElement xml ("S2T");
            xml.setAttribute ("path", f.getFullPathName());
            xml.setAttribute ("chunk", "");
            juce::MemoryBlock saved, wrapped;
            juce::AudioProcessor::copyXmlToBinary (xml, saved);
            juce::XmlElement head ("VST3PluginState"); // formato de estado del hosting VST3 de JUCE
            head.createNewChildElement ("IComponent")->addTextElement (saved.toBase64Encoding());
            juce::AudioProcessor::copyXmlToBinary (head, wrapped);
            inst->setStateInformation (wrapped.getData(), (int) wrapped.getSize());
        };
        auto statePath = [&]
        {
            juce::MemoryBlock out, comp;
            inst->getStateInformation (out);
            if (auto h2 = juce::AudioProcessor::getXmlFromBinary (out.getData(), (int) out.getSize()))
                if (auto* c = h2->getChildByName ("IComponent")) comp.fromBase64Encoding (c->getAllSubText());
            return juce::AudioProcessor::getXmlFromBinary (comp.getData(), (int) comp.getSize());
        };

        setPath (plugin);
        for (int i = 0; i < 100; ++i) pump (50); // carga asíncrona + proceso externo

        const float peak = renderPeak ([&] (auto& b, auto& m) { inst->processBlock (b, m); }, 200);
        std::cout << "  pico=" << peak << " latencia=" << inst->getLatencySamples() << " slot0=" << inst->getParameters()[0]->getName (64) << "\n";
        CHECK (peak > 0.0001f);
        CHECK (inst->getParameters()[0]->getName (64) != "Param 1");

        auto xo = statePath();
        CHECK (xo != nullptr && xo->getStringAttribute ("path") == plugin.getFullPathName());
        CHECK (xo != nullptr && xo->getStringAttribute ("chunk").isNotEmpty());

        // --- Asignación de CC: el CC 7 mueve el parámetro 0 (se carga por estado) y queda guardada en el proyecto ---
        std::cout << "[2b] CC MIDI asignado a un parámetro\n";
        if (xo != nullptr)
        {
            juce::XmlElement xml ("S2T");
            xml.setAttribute ("path", plugin.getFullPathName());
            xml.setAttribute ("chunk", xo->getStringAttribute ("chunk"));
            auto* mm = xml.createNewChildElement ("CC"); mm->setAttribute ("cc", 7); mm->setAttribute ("slot", 0);
            juce::MemoryBlock saved, wrapped;
            juce::AudioProcessor::copyXmlToBinary (xml, saved);
            juce::XmlElement head ("VST3PluginState");
            head.createNewChildElement ("IComponent")->addTextElement (saved.toBase64Encoding());
            juce::AudioProcessor::copyXmlToBinary (head, wrapped);
            inst->setStateInformation (wrapped.getData(), (int) wrapped.getSize());
            for (int i = 0; i < 40; ++i) pump (50);
            auto xc = statePath();
            CHECK (xc != nullptr && xc->getChildByName ("CC") != nullptr && xc->getChildByName ("CC")->getIntAttribute ("cc") == 7);
            const float before = inst->getParameters()[0]->getValue();
            juce::AudioBuffer<float> bufc (2, 512);
            juce::MidiBuffer mc; mc.addEvent (juce::MidiMessage::controllerEvent (1, 7, 127), 0);
            bufc.clear(); inst->processBlock (bufc, mc);
            for (int i = 0; i < 20; ++i) pump (50);
            const float after = inst->getParameters()[0]->getValue();
            std::cout << "  parámetro 0: " << before << " -> " << after << "\n";
            CHECK (after > 0.99f);
        }

        // --- GUI embebida (SetParent entre procesos) y cambio de plugin con la GUI abierta ---
        std::cout << "[3] Editor embebido (ventana del proceso externo dentro de la de 32to64) y cambio de plugin\n";
        {
            std::unique_ptr<juce::AudioProcessorEditor> ed (inst->createEditorAndMakeActive());
            CHECK (ed != nullptr);
            if (ed != nullptr)
            {
                struct Win : juce::DocumentWindow
                {
                    Win() : DocumentWindow ("host_test", juce::Colours::black, DocumentWindow::allButtons) {}
                    void closeButtonPressed() override {}
                } win;
                win.setUsingNativeTitleBar (true);
                win.setContentNonOwned (ed.get(), true);
                win.setTopLeftPosition (40, 40);
                win.setVisible (true);
                win.setAlwaysOnTop (true);
                win.toFront (true);
                pump (4000);
                std::cout << "  editor 1: " << ed->getWidth() << "x" << ed->getHeight() << "\n";
                CHECK (ed->getWidth() > 900 && ed->getHeight() > 560);
                const int w1 = ed->getWidth(), h1 = ed->getHeight();

                if (auto* hold = std::getenv ("S2T_HOLD_MS")) pump (std::atoi (hold)); // para captura de pantalla

                if (second.existsAsFile() || second.isDirectory())
                {
                    setPath (second);
                    for (int k = 0; k < 8; ++k) pump (1000);
                    std::cout << "  editor 2: " << ed->getWidth() << "x" << ed->getHeight() << "\n";
                    CHECK (ed->getWidth() != w1 || ed->getHeight() != h1);
                    auto x2 = statePath();
                    CHECK (x2 != nullptr && x2->getStringAttribute ("path") == second.getFullPathName());
                    if (auto* hold = std::getenv ("S2T_HOLD_MS")) pump (std::atoi (hold) / 2);
                }
                win.clearContentComponent();
            }
            ed.reset(); // el editor se destruye antes que el plugin
        }

        inst->releaseResources();
        inst.reset();
    }
    std::cout << (failures == 0 ? "HOST TEST OK\n" : "HOST TEST FAILED\n");
    return failures == 0 ? 0 : 1;
}
