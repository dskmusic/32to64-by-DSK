#pragma once
// Detección de arquitectura leyendo la cabecera PE. Solo STL (sin JUCE) para poder compartirse
// con el host externo y con el test. std::filesystem::path => rutas Unicode correctas.
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace s2t
{
enum class Arch { Unknown, X86, X64, Arm64 };

inline const char* archName (Arch a)
{
    switch (a) { case Arch::X86: return "x86 (32 bits)"; case Arch::X64: return "x64 (64 bits)";
                 case Arch::Arm64: return "ARM64"; default: return "desconocida"; }
}

// Lee e_lfanew (0x3C), comprueba "PE\0\0" y devuelve el campo Machine.
inline Arch detectPeArch (const std::filesystem::path& file)
{
    std::ifstream f (file, std::ios::binary);
    if (! f) return Arch::Unknown;

    char mz[2] {};
    f.read (mz, 2);
    if (! f || mz[0] != 'M' || mz[1] != 'Z') return Arch::Unknown;

    uint32_t peOffset = 0;
    f.seekg (0x3C);
    f.read (reinterpret_cast<char*> (&peOffset), 4);
    if (! f || peOffset > 0x10000000u) return Arch::Unknown;

    char sig[4] {};
    unsigned char m[2] {};
    f.seekg (peOffset);
    f.read (sig, 4);
    f.read (reinterpret_cast<char*> (m), 2);
    if (! f || sig[0] != 'P' || sig[1] != 'E' || sig[2] != 0 || sig[3] != 0) return Arch::Unknown;

    switch (m[0] | (m[1] << 8))
    {
        case 0x014c: return Arch::X86;
        case 0x8664: return Arch::X64;
        case 0xAA64: return Arch::Arm64;
        default:     return Arch::Unknown;
    }
}

// ¿Exporta la DLL un punto de entrada VST2 ("VSTPluginMain" o el antiguo "main")?
// Lee la tabla de exportaciones del PE (PE32 y PE32+). Falso si no es PE o no hay exports.
inline bool exportsVst2Entry (const std::filesystem::path& file)
{
    std::ifstream f (file, std::ios::binary);
    if (! f) return false;
    auto rd = [&] (uint64_t off, void* dst, size_t n) { f.clear(); f.seekg ((std::streamoff) off); f.read ((char*) dst, (std::streamsize) n); return (bool) f; };

    uint16_t mz = 0; uint32_t pe = 0;
    if (! rd (0, &mz, 2) || mz != 0x5A4D || ! rd (0x3C, &pe, 4) || pe > 0x10000000u) return false;
    uint32_t sig = 0; uint16_t nSec = 0, optSize = 0, magic = 0;
    if (! rd (pe, &sig, 4) || sig != 0x00004550 || ! rd (pe + 6, &nSec, 2) || ! rd (pe + 20, &optSize, 2)
        || ! rd (pe + 24, &magic, 2) || nSec > 96) return false;

    const uint64_t opt = pe + 24;
    uint32_t expRva = 0;
    if (! rd (opt + (magic == 0x20b ? 0x70 : 0x60), &expRva, 4) || expRva == 0) return false;

    struct Sec { uint32_t vsize, va, rawSize, raw; };
    Sec secs[96] {};
    for (int i = 0; i < nSec; ++i)
    {
        uint32_t t[4];
        if (! rd (opt + optSize + 40u * (unsigned) i + 8, t, 16)) return false;
        secs[i] = { t[0], t[1], t[2], t[3] };
    }
    auto toOff = [&] (uint32_t rva, uint64_t& off)
    {
        for (int i = 0; i < nSec; ++i)
            if (rva >= secs[i].va && rva < secs[i].va + (secs[i].vsize > secs[i].rawSize ? secs[i].vsize : secs[i].rawSize))
            { off = secs[i].raw + (rva - secs[i].va); return true; }
        return false;
    };

    uint64_t expOff = 0;
    if (! toOff (expRva, expOff)) return false;
    uint32_t nNames = 0, namesRva = 0;
    if (! rd (expOff + 24, &nNames, 4) || ! rd (expOff + 32, &namesRva, 4) || nNames > 100000) return false;
    uint64_t namesOff = 0;
    if (! toOff (namesRva, namesOff)) return false;

    for (uint32_t i = 0; i < nNames; ++i)
    {
        uint32_t nameRva = 0; uint64_t nameOff = 0; char buf[32] {};
        if (! rd (namesOff + 4ull * i, &nameRva, 4) || ! toOff (nameRva, nameOff)) continue;
        f.clear(); f.seekg ((std::streamoff) nameOff); f.read (buf, sizeof (buf) - 1);
        const std::string s (buf);
        if (s == "VSTPluginMain" || s == "main" || s == "main_plugin") return true;
    }
    return false;
}

// Archivo .dll/.vst3 suelto, o carpeta bundle .vst3 (Contents/x86_64-win, Contents/x86-win).
inline Arch detectPluginArch (const std::filesystem::path& p)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    if (! fs::is_directory (p, ec)) return detectPeArch (p);

    for (const char* sub : { "x86_64-win", "x86-win", "arm64-win" })
    {
        const auto dir = p / "Contents" / sub;
        if (! fs::is_directory (dir, ec)) continue;
        for (const auto& e : fs::directory_iterator (dir, ec))
        {
            const auto a = detectPeArch (e.path());
            if (a != Arch::Unknown) return a;
        }
    }
    return Arch::Unknown;
}
} // namespace s2t
