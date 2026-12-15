// Where the runtime writes, on the Switch. After loading the ELF the runtime
// puts the memory cards next to it (IoPaths::mcRoot = <ELF folder>/mc0), and
// the ELF is in the NSP's romfs, which is read-only. Linked with
// -Wl,--wrap=<loadELF's mangled name> (switch/gow/CMakeLists.txt): upstream's
// main calls PS2Runtime::loadELF from its own object file, so the call comes
// here; the real one runs, then the cards move to sdmc:/switch/gow/mc0. The
// disc (hostRoot, cdRoot) stays where the ELF is.

#include "ps2_runtime.h"

#include <cstdio>
#include <filesystem>
#include <string>

extern "C" bool _ZN10PS2Runtime7loadELFERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE(PS2Runtime *, const std::string &)
    __asm__("__real__ZN10PS2Runtime7loadELFERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE");

extern "C" bool __wrap__ZN10PS2Runtime7loadELFERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE(
    PS2Runtime *runtime, const std::string &elfPath)
{
    const bool loaded = _ZN10PS2Runtime7loadELFERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE(runtime, elfPath);
    PS2Runtime::IoPaths paths = PS2Runtime::getIoPaths();
    const std::filesystem::path cards = "sdmc:/switch/gow/mc0";
    std::error_code error;
    std::filesystem::create_directories(cards, error);
    paths.mcRoot = cards;
    PS2Runtime::setIoPaths(paths);
    std::printf("[gow-nx] memory cards in %s\n", cards.string().c_str());
    return loaded;
}
