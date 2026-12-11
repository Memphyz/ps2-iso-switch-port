// What this build is, for upstream's made_cache (disc/made_cache.cpp): the
// cache of what the game makes once from the disc and keeps (fonts traced
// and baked, venue posters, blurred pictures) is keyed by the executable's
// size and time, which it finds through /proc/self/exe. The Switch has no
// /proc: the key came out empty, nothing was ever kept, and every boot made
// it all again, some 25 s of the boot (docs/guia/09-desempenho.md).
//
// Here /proc/self/exe reads as cache/build-id in the data directory (the
// working directory, as for made_cache's own files): a file holding an id of
// the build, written only when it differs, so its time changes
// with the build and only then. The id is a hash of the code and read-only
// data (scanning those for the GNU build-id note found other bytes first).
//
// Linked with -Wl,--wrap=_ZNSt10filesystem12read_symlinkERKNS_7__cxx114pathERSt10error_code.

#include <switch.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <sys/stat.h>
#include <system_error>

extern "C" std::filesystem::path
__real__ZNSt10filesystem12read_symlinkERKNS_7__cxx114pathERSt10error_code(const std::filesystem::path &path,
                                                                         std::error_code &ec);

namespace
{
    // This build, as a hash of its code and read-only data: both segments'
    // sizes and one word of each 4 KB of them (FNV-1a). Any change to the
    // code moves most of it. Empty if the segments cannot be found.
    std::string buildId()
    {
        MemoryInfo info{};
        u32 page = 0;
        uint64_t hash = 0xcbf29ce484222325ull;
        auto mix = [&hash](uint64_t v)
        {
            for (int i = 0; i < 8; ++i, v >>= 8)
                hash = (hash ^ (v & 0xffu)) * 0x100000001b3ull;
        };
        // .text holds this function; the read-only data comes right after.
        uintptr_t at = reinterpret_cast<uintptr_t>(&buildId);
        for (int segment = 0; segment < 2; ++segment)
        {
            if (R_FAILED(svcQueryMemory(&info, &page, at)) || info.perm == Perm_None)
                return {};
            mix(info.size);
            for (uintptr_t word = info.addr; word + 8 <= info.addr + info.size; word += 0x1000)
                mix(*reinterpret_cast<const uint64_t *>(word));
            at = info.addr + info.size;
        }
        char hex[17];
        std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(hash));
        return hex;
    }

    // cache/build-id with the build id in it, rewritten only when it differs.
    std::filesystem::path idFile()
    {
        static const std::filesystem::path file = []
        {
            const std::string id = buildId();
            if (id.empty())
                return std::filesystem::path();
            const std::filesystem::path path = "cache/build-id";
            char kept[64] = {};
            if (FILE *in = std::fopen(path.c_str(), "rb"))
            {
                std::fread(kept, 1, sizeof kept - 1, in);
                std::fclose(in);
            }
            if (id != kept)
            {
                mkdir("cache", 0777);
                if (FILE *out = std::fopen(path.c_str(), "wb"))
                {
                    std::fwrite(id.data(), 1, id.size(), out);
                    std::fclose(out);
                }
                std::fprintf(stderr, "[nx] build %s: made_cache starts over\n", id.c_str());
            }
            return path;
        }();
        return file;
    }
}

extern "C" std::filesystem::path
__wrap__ZNSt10filesystem12read_symlinkERKNS_7__cxx114pathERSt10error_code(const std::filesystem::path &path,
                                                                         std::error_code &ec)
{
    if (path == "/proc/self/exe")
    {
        std::filesystem::path file = idFile();
        if (!file.empty())
        {
            ec.clear();
            return file;
        }
    }
    return __real__ZNSt10filesystem12read_symlinkERKNS_7__cxx114pathERSt10error_code(path, ec);
}
