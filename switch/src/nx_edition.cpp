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
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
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
        {
            // An NRO given upstream's --data <dir> (a test run kept apart
            // from the player's save, docs/guia/receitas.md) works there:
            // what the port reads and writes by relative name (profile.on,
            // shots/, profile/) follows the data directory. (Mounting an
            // installed title's romfs from an NRO to read its disc is
            // refused: docs/guia/09-desempenho.md#banco-de-testes-com-cenário.)
            for (int i = 0; i + 1 < argc; ++i)
                if (std::strcmp(argv[i], "--data") == 0)
                {
                    mkdir(argv[i + 1], 0777);
                    chdir(argv[i + 1]);
                    std::fprintf(stderr, "[nx] data directory %s\n", argv[i + 1]);
                }
            return __real_main(argc, argv);
        }
        static std::string flag = "--data";
        // Without the device, as the plain build's working directory is named.
        static std::string dir = nx_data_dir();
        std::vector<char *> args(argv, argv + argc);
        if (args.empty())
            args.push_back(const_cast<char *>("ghclassic"));
        args.insert(args.begin() + 1, {flag.data(), dir.data()});
#ifdef GHC_BENCH
        static std::string scenarioFlag = "--scenario", scenario = "/switch/ghc-bench/bench/song.dta";
        args.insert(args.begin() + 3, {scenarioFlag.data(), scenario.data()});
#endif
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

#ifdef GHC_BENCH
// Linked with -Wl,--wrap=_ZN3gh212moviePlayingEv in a bench build only: its
// one caller is the scenario's stall watchdog, which quits after 8 s without
// a UI poll, and the Switch's boot holds the UI longer than that.
extern "C" bool __wrap__ZN3gh212moviePlayingEv()
{
    return true;
}
#endif
