// Check ejecutable de PeInfo.h: x64 con System32, x86 con SysWOW64. Exit 0 = OK.
#include "PeInfo.h"
#include <cstdlib>
#include <iostream>

int main()
{
    const char* sys = std::getenv ("SystemRoot");
    const std::string root = sys ? sys : "C:\\Windows";
    const auto a = s2t::detectPeArch (root + "\\System32\\kernel32.dll");
    const auto b = s2t::detectPeArch (root + "\\SysWOW64\\kernel32.dll");
    const auto c = s2t::detectPeArch (root + "\\System32\\drivers\\etc\\hosts"); // no es PE
    std::cout << "System32 kernel32: " << s2t::archName (a) << "\nSysWOW64 kernel32: "
              << s2t::archName (b) << "\nhosts: " << s2t::archName (c) << "\n";
    const bool ok = a == s2t::Arch::X64 && b == s2t::Arch::X86 && c == s2t::Arch::Unknown;
    std::cout << (ok ? "PE CHECK OK\n" : "PE CHECK FAILED\n");
    return ok ? 0 : 1;
}
