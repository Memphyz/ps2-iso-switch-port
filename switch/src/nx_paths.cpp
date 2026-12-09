// Paths on a device ("romfs:/...", "sdmc:/...") are absolute on the Switch,
// but std::filesystem only takes a path that starts with '/' as one: its
// absolute() glues the working directory in front, and "romfs:/PUT_DISC_HERE/
// x.iso" becomes "/switch/ghclassic-gh2/romfs:/PUT_DISC_HERE/x.iso", which
// does not exist. The PS2Recomp runtime runs every I/O path through it
// (PS2Runtime::setIoPaths), so a complete edition's disc, in the romfs, could
// not be opened and the game quit at once (docs/guia/06-runtime.md). A path
// with a device before its first slash is given back as it is, the way the
// runtime already does on the Vita.
//
// Linked with -Wl,--wrap=_ZNSt10filesystem8absoluteERKNS_7__cxx114pathERSt10error_code.

#include <filesystem>
#include <string>
#include <system_error>

extern "C" std::filesystem::path
__real__ZNSt10filesystem8absoluteERKNS_7__cxx114pathERSt10error_code(const std::filesystem::path &path,
                                                                     std::error_code &ec);

extern "C" std::filesystem::path
__wrap__ZNSt10filesystem8absoluteERKNS_7__cxx114pathERSt10error_code(const std::filesystem::path &path,
                                                                     std::error_code &ec)
{
    const std::string &text = path.native();
    const std::size_t colon = text.find(':');
    if (colon != std::string::npos && colon != 0 && text.find('/') > colon)
    {
        ec.clear();
        return path;
    }
    return __real__ZNSt10filesystem8absoluteERKNS_7__cxx114pathERSt10error_code(path, ec);
}
