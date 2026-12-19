#pragma once
// Protocolo IPC plugin <-> proceso externo (host). Memoria compartida + eventos de Windows.
// Compartido por el VST3/standalone (64 bits) y por 32to64Host64/32 (sin JUCE aquí).
// ponytail: Windows-only. Para Mac/Linux, implementar Channel con shm_open + semáforos.
#include <atomic>
#include <cstdint>
#include <string>

#ifdef _WIN32
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace s2t::ipc
{
constexpr uint32_t kMagic = 0x34365434;   // sube al cambiar el diseño de Shared: un host.exe antiguo falla limpio
constexpr int kMaxParams = 512;      // slots de parámetros expuestos al DAW
constexpr int kMaxBlock  = 8192;     // muestras máximas por bloque
constexpr int kMaxChannels = 16;     // canales de salida (8 pares estéreo)
constexpr int kMaxPrograms = 4096;   // presets listados como máximo
constexpr int kMaxMidi   = 1024;
constexpr int kNameLen   = 64;
constexpr int kPayload   = 16 * 1024 * 1024; // chunk de estado máx. 16 MB

enum Cmd : int32_t { CmdNone = 0, CmdLoad, CmdUnload, CmdPrepare, CmdGetState, CmdSetState,
                     CmdShowEditor, CmdHideEditor, CmdQuit, CmdGetPrograms, CmdSetProgram };

#pragma pack(push, 8)
struct MidiEv      { int32_t pos; uint8_t len; uint8_t d[3]; };
struct ParamChange { int32_t idx; float v; };

struct Shared
{
    uint32_t magic;

    // ---- canal de audio (plugin -> host -> plugin), un bloque por petición ----
    uint32_t reqSeq, doneSeq;
    int32_t numSamples, numMidi, numParams;
    int32_t outChannels;      // canales de salida que pide el llamador en este bloque (1..kMaxChannels)
    int32_t inChannels;       // canales de entrada válidos al principio de audio[] (0 = instrumento: sin entrada; 1..2 = efecto)
    int32_t hasPlayhead, playing, tsNum, tsDen;
    double bpm, ppq;
    int64_t samplePos;
    MidiEv midi[kMaxMidi];
    ParamChange params[kMaxParams];
    float audio[kMaxChannels][kMaxBlock];

    // ---- estado host -> plugin (el plugin lo lee por polling) ----
    std::atomic<uint32_t> heartbeat;
    std::atomic<int32_t> latency, numParamsLoaded, editorW, editorH, editorResizable;
    std::atomic<uint32_t> editorSerial, namesSerial;
    std::atomic<int32_t> programCount, programCurrent;   // presets del instrumento (los publica el host, ~10 Hz)
    std::atomic<int32_t> fxMode, pluginIsInstrument;     // fxMode: lo fija el llamador antes de Load (1 = efecto); pluginIsInstrument: lo publica el host tras cargar (1/0)
    std::atomic<int32_t> outPairs;                       // pares estéreo de salida que se desean (lo fija el llamador antes de Load/Prepare)
    std::atomic<uint32_t> paramSerial[kMaxParams];
    std::atomic<float> paramValue[kMaxParams];
    char paramName[kMaxParams][kNameLen];

    // ---- RPC de control (no tiempo real) ----
    int32_t cmd, result;
    int64_t arg0, arg1;
    uint32_t payloadSize;
    char payload[kPayload];
};
#pragma pack(pop)

#ifdef _WIN32
inline std::wstring objName (const std::wstring& id, const wchar_t* suffix)
{
    return L"Local\\S2T_" + id + L"_" + suffix;
}

struct Channel
{
    HANDLE map = nullptr, req = nullptr, done = nullptr, ctlReq = nullptr, ctlDone = nullptr;
    Shared* sh = nullptr;

    bool create (const std::wstring& id) { return setup (id, true); }
    bool open (const std::wstring& id)   { return setup (id, false); }

    void close()
    {
        if (sh) UnmapViewOfFile (sh);
        for (HANDLE* h : { &map, &req, &done, &ctlReq, &ctlDone })
            if (*h) { CloseHandle (*h); *h = nullptr; }
        sh = nullptr;
    }
    ~Channel() { close(); }

private:
    bool setup (const std::wstring& id, bool create)
    {
        const auto n = objName (id, L"map");
        map = create ? CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, (DWORD) sizeof (Shared), n.c_str())
                     : OpenFileMappingW (FILE_MAP_ALL_ACCESS, FALSE, n.c_str());
        if (! map) return false;
        sh = (Shared*) MapViewOfFile (map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof (Shared));
        auto ev = [&] (const wchar_t* s) { return create ? CreateEventW (nullptr, FALSE, FALSE, objName (id, s).c_str())
                                                          : OpenEventW (EVENT_ALL_ACCESS, FALSE, objName (id, s).c_str()); };
        req = ev (L"req"); done = ev (L"done"); ctlReq = ev (L"creq"); ctlDone = ev (L"cdone");
        if (! (sh && req && done && ctlReq && ctlDone)) { close(); return false; }
        if (create) sh->magic = kMagic;
        return sh->magic == kMagic;
    }
};
#endif
} // namespace s2t::ipc
