// What the Switch sets up before upstream's main() runs: libnx calls
// userAppInit() first and userAppExit() last.
//
// - Everything the game keeps (settings.ini, save.bin, PUT_DISC_HERE/, the
//   log) goes in sdmc:/switch/ghclassic, named without the device
//   (switch/src/nx_posix.c, getcwd): SDL's pref path on the Switch is the
//   working directory, which is fixed here, whether launched as an NRO or
//   an NSP.
// - A complete edition (docs/guia/08-nsp.md) is an NSP with its discs in its romfs
//   (romfs:/PUT_DISC_HERE/, where upstream's portable install looks:
//   SDL_GetBasePath is romfs:/) and romfs:/edition.txt naming its game. It
//   keeps its things in sdmc:/switch/ghclassic-<game> instead, so each
//   edition has its own save and settings (switch/src/nx_edition.cpp).
// - std::filesystem::temp_directory_path(), where upstream's main.cpp writes
//   the disc's executable for the loader, reads TMPDIR.
// - stdout goes to nxlink when the NRO was sent with it.
// - Every clock at the top the system takes: CPU, GPU and memory. The rate
//   asked for is the highest a Mariko is known to reach; pcv clamps it to
//   what this console's tables allow (stock: CPU 1785, GPU 921, memory 1600
//   MHz; more with overclock kips). What it got is logged by the frontend.
//   Not appletSetCpuBoostMode: its FastLoad mode drops the GPU to 77 MHz.
//   Set back on exit.

#include <switch.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace
{
    constexpr const char *kDataDir = "/switch/ghclassic";
    constexpr const char *kTempDir = "/switch/ghclassic/tmp";
    int s_nxlink = -1;
    char s_edition[16];
    char s_dataDir[64] = "/switch/ghclassic";

    // romfs:/edition.txt's game, a word of letters and digits, else none.
    void readEdition()
    {
        if (R_FAILED(romfsInit()))
            return;
        FILE *in = std::fopen("romfs:/edition.txt", "r");
        if (!in)
            return;
        char word[16] = {};
        if (std::fscanf(in, "%15s", word) == 1)
        {
            bool ok = word[0] != 0;
            for (const char *c = word; *c; ++c)
                ok = ok && ((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9'));
            if (ok)
            {
                std::strcpy(s_edition, word);
                std::snprintf(s_dataDir, sizeof s_dataDir, "/switch/ghclassic-%s", word);
#ifdef GHC_BENCH
                std::snprintf(s_dataDir, sizeof s_dataDir, "/switch/ghc-bench");
#endif
            }
        }
        std::fclose(in);
    }
    // Each clock's rates, highest first: overclocked Mariko, then stock.
    // Each is asked for in turn until the clock reads back at least that.
    struct Clock
    {
        PcvModuleId module;
        u32 ratesHz[6];
        u32 wasHz;
        u32 gotHz;
    };
    Clock s_clocks[] = {
        {PcvModuleId_CpuBus, {2397000000u, 2295000000u, 2091000000u, 1963500000u, 1785000000u, 0}, 0, 0},
        {PcvModuleId_GPU, {1267200000u, 1152000000u, 998400000u, 921600000u, 768000000u, 0}, 0, 0},
        {PcvModuleId_EMC, {2133000000u, 1862400000u, 1600000000u, 0, 0, 0}, 0, 0},
    };

    void setClocks(bool max)
    {
        if (R_FAILED(clkrstInitialize()))
            return;
        for (Clock &clock : s_clocks)
        {
            ClkrstSession session;
            if (R_FAILED(clkrstOpenSession(&session, clock.module, 3)))
                continue;
            if (max)
            {
                clkrstGetClockRate(&session, &clock.wasHz);
                for (u32 rate : clock.ratesHz)
                {
                    if (rate == 0 || rate <= clock.wasHz)
                        break;
                    u32 got = 0;
                    if (R_SUCCEEDED(clkrstSetClockRate(&session, rate)) &&
                        R_SUCCEEDED(clkrstGetClockRate(&session, &got)) && got >= rate - rate / 50)
                        break;
                }
                clkrstGetClockRate(&session, &clock.gotHz);
            }
            else if (clock.wasHz)
                clkrstSetClockRate(&session, clock.wasHz);
            clkrstCloseSession(&session);
        }
        clkrstExit();
    }
}

namespace
{
    // What the Switch starts from where upstream would take the desktop's
    // defaults: 30 game frames a second, not 60. At 60 the game's thread
    // and the GPU each do twice the work, and the heavy venues drop frames
    // (gh80s.log, 2026-12-09: 28 presents a second, 33 game frames skipped).
    // Upstream fills in every other line from its template.
    constexpr const char *kSwitchDefaults = "[display]\nframe_rate_cap     = 30\n";

    // A first run: the folder has no settings.ini, and upstream would write
    // the desktop's defaults. An edition takes the player's settings.ini
    // from the shared folder, when there is one; otherwise, and for the
    // shared folder itself, the Switch's defaults. After that each keeps
    // its own.
    void seedSettings()
    {
        char to[96];
        std::snprintf(to, sizeof to, "%s/settings.ini", s_dataDir);
        if (access(to, F_OK) == 0)
            return;
        std::string text = kSwitchDefaults;
        if (std::strcmp(s_dataDir, kDataDir) != 0)
            if (FILE *in = std::fopen("/switch/ghclassic/settings.ini", "rb"))
            {
                text.clear();
                char chunk[4096];
                for (size_t n; (n = std::fread(chunk, 1, sizeof chunk, in)) > 0;)
                    text.append(chunk, n);
                std::fclose(in);
            }
        if (FILE *out = std::fopen(to, "wb"))
        {
            std::fwrite(text.data(), 1, text.size(), out);
            std::fclose(out);
        }
    }
}

extern "C" int nx_keep_clocks(void);

namespace
{
    AppletHookCookie s_appletHook;

    void onApplet(AppletHookType hook, void *)
    {
        if (hook == AppletHookType_OnFocusState || hook == AppletHookType_OnOperationMode ||
            hook == AppletHookType_OnPerformanceMode || hook == AppletHookType_OnResume)
            nx_keep_clocks();
    }
}

extern "C" void userAppInit(void)
{
    if (R_SUCCEEDED(socketInitializeDefault()))
        s_nxlink = nxlinkStdio();
    mkdir("/switch", 0777);
    mkdir(kDataDir, 0777);
    mkdir(kTempDir, 0777);
    readEdition();
    mkdir(s_dataDir, 0777);
    seedSettings();
    chdir(s_dataDir);
    setenv("TMPDIR", kTempDir, 1);
    setClocks(true);
    appletHook(&s_appletHook, onApplet, nullptr);
}

// The clocks set at start, set again where the system has brought one down
// since. Going to the HOME menu, sleep, docking or undocking set the clocks
// to the mode's own (1020 MHz CPU, 768 MHz GPU docked) and they stay there:
// gh80s.log, 2026-12-09, ran the rest of the session at 1020 MHz after a
// trip to the HOME menu, songs dropping to a few frames a second. Called
// when the game is back in focus or the mode changes (an applet hook, set
// up in userAppInit) and every 5 s besides (switch/src/nx_diag.cpp); only
// while the game has the focus, the system's own clocks being the HOME
// menu's. Returns how many it had to raise.
extern "C" int nx_keep_clocks(void)
{
    if (appletGetFocusState() != AppletFocusState_InFocus)
        return 0;
    int raised = 0;
    if (R_FAILED(clkrstInitialize()))
        return 0;
    for (Clock &clock : s_clocks)
    {
        if (clock.gotHz == 0)
            continue;
        ClkrstSession session;
        if (R_FAILED(clkrstOpenSession(&session, clock.module, 3)))
            continue;
        u32 now = 0;
        if (R_SUCCEEDED(clkrstGetClockRate(&session, &now)) && now < clock.gotHz - clock.gotHz / 50)
        {
            clkrstSetClockRate(&session, clock.gotHz);
            ++raised;
        }
        clkrstCloseSession(&session);
    }
    clkrstExit();
    return raised;
}

extern "C" void userAppExit(void)
{
    appletUnhook(&s_appletHook);
    setClocks(false);
    if (s_nxlink >= 0)
        close(s_nxlink);
    socketExit();
}

// The complete edition's game ("gh2", "gh1", "gh80s"), or nullptr for the
// plain NRO and NSP, which read their discs from the SD.
extern "C" const char *nx_edition(void)
{
    return s_edition[0] ? s_edition : nullptr;
}

extern "C" const char *nx_data_dir(void)
{
    return s_dataDir;
}
