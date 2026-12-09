// A complete edition: an NSP with its discs inside (docs/guia/08-nsp.md,
// switch/src/nx_startup.cpp reads romfs:/edition.txt).
//
// Its discs are in romfs:/PUT_DISC_HERE/, which upstream takes for a
// portable install (disc::portable: SDL_GetBasePath, romfs:/ on the Switch,
// has PUT_DISC_HERE), and a portable install keeps settings.ini, the save
// and the rest beside the executable: in the romfs, which cannot be
// written. So main gets upstream's own `--data <dir>`, the edition's folder
// on the SD, before anything reads the data directory; the discs are still
// found through disc::folder, which asks SDL_GetBasePath itself.
//
// And it opens as its own game: save::lastGame, whose menus the boot
// switches to (content/campaigns.cpp), answers with the edition's game. A
// change of theme while playing holds until the next boot.
//
// Linked with -Wl,--wrap=main -Wl,--wrap=<lastGame's mangled name>. Neither
// changes anything for the plain NRO and NSP.

#include <cstdio>
#include <string>
#include <vector>

extern "C" const char *nx_edition(void);
extern "C" const char *nx_data_dir(void);

extern "C"
{
    int __real_main(int argc, char *argv[]);
    std::string __real__ZN3gh24save8lastGameB5cxx11Ev();

    int __wrap_main(int argc, char *argv[])
    {
        if (!nx_edition())
            return __real_main(argc, argv);
        static std::string flag = "--data";
        // Without the device, as the plain build's working directory is named.
        static std::string dir = nx_data_dir();
        std::vector<char *> args(argv, argv + argc);
        if (args.empty())
            args.push_back(const_cast<char *>("ghclassic"));
        args.insert(args.begin() + 1, {flag.data(), dir.data()});
        args.push_back(nullptr);
        std::fprintf(stderr, "[edition] %s: discs in romfs:/PUT_DISC_HERE, the rest in %s\n", nx_edition(),
                     dir.c_str());
        return __real_main(static_cast<int>(args.size()) - 1, args.data());
    }

    std::string __wrap__ZN3gh24save8lastGameB5cxx11Ev()
    {
        if (const char *game = nx_edition())
            return game;
        return __real__ZN3gh24save8lastGameB5cxx11Ev();
    }
}
