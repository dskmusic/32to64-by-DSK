// Test de integración con IPC real (procesos externos). Exit 0 = OK.
// Uso: host_test <plugin.vst3> <32to64.vst3> [segundo.vst3]
// Variable S2T_HOST_DIR = carpeta con 32to64Host64.exe (y 32to64Host32.exe si existe).
#include "InnerHost.h"
#include "Recorder.h"
#include "Mp3Encoder.h"
#include "Config.h"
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

struct DeathWatcher : InnerHost::Listener
{
    bool died = false;
    juce::String why;
    void innerDied (const juce::String& m) override { died = true; why = m; }
};

int main (int argc, char** argv)
{
    if (argc < 3) { std::cout << "uso: host_test plugin.vst3 32to64.vst3 [segundo.vst3]\n"; return 2; }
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
        h.setState (st.getData(), (int) st.getSize());
        pump (500);

        CHECK (loadAndWait (h, juce::File ("C:\\no\\existe.vst3"), err) && err.isNotEmpty());
        CHECK (h.isLoaded()); // el fallo no tumba el plugin ya cargado
        CHECK (loadAndWait (h, juce::File ("C:\\Windows\\System32\\kernel32.dll"), err) && err.isNotEmpty()); // .dll que no es VST2
        CHECK (loadAndWait (h, plugin, err) && err.isEmpty() && h.isLoaded()); // un fallo real en el host descarga lo anterior: se recarga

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
