// What God of War needs before upstream's main runs on the Switch, and on the
// way out.
//
// - Clocks: CPU, GPU and memory at the highest stock rate the console takes
//   (the same table as the GH build's switch/src/nx_startup.cpp).
// - The disc: inside the NSP's romfs (romfs:/usa/, the PC pipeline's
//   extracted disc). The SD card is FAT32 and PART1.PAK is 4.15 GB, so it
//   cannot sit on the card (docs/guia/04-console.md). Upstream's main takes
//   the guest ELF as argv[1]; an application has no argv, so it is set here.
//   A run with arguments (an NRO through nxlink) keeps its own.
// - Settings: upstream's launcher hands them over as environment variables
//   (the pipeline's gow-native.boot); the Switch's defaults are set here,
//   without overwriting one already set.
// - Data: the working directory is sdmc:/switch/gow (gow2 for God of War II;
//   GOW_DATA_DIR and the other GOW_GAME_* come from CMakeLists.txt), where the runtime
//   writes its log, memory cards and caches; the romfs is read-only.
// - Log: stdout and stderr to the PC when launched through nxlink, else to
//   sdmc:/switch/gow/gow.log, or to a PC named in env.txt (GOW_LOG_HOST).

#include <switch.h>

#include "side_thread.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <arpa/inet.h>

extern "C" int __system_argc;
extern "C" char **__system_argv;

namespace
{
    constexpr const char *kDataDir = GOW_DATA_DIR;
    constexpr const char *kElf = "romfs:/usa/" GOW_GAME_ELF;

    char s_arg0[] = "romfs:/gow";
    char s_arg1[64];
    char *s_argv[3] = {s_arg0, s_arg1, nullptr};

    struct Clock
    {
        PcvModuleId module;
        u32 rates[6];
    };

    // Highest first; the first the console accepts is kept. 1963.5 MHz is the
    // top of the console's own CPU table (stock voltage; the same chip runs
    // ~2 GHz in the Shield TV 2019) but needs an overclocking loader kip to
    // be granted to an application: without one it reads back 1785 and the
    // next rate is used. Nothing above it: 2091+ needs more voltage (heat,
    // wear), and memory/GPU stay at the stock maximum (user, 2026-12-13).
    const Clock kClocks[] = {
        {PcvModuleId_CpuBus, {1963500000u, 1785000000u, 1581000000u, 1428000000u, 1224000000u, 0}},
        {PcvModuleId_GPU, {921600000u, 844800000u, 768000000u, 0}},
        {PcvModuleId_EMC, {1600000000u, 1331200000u, 0}},
    };

    u32 s_granted[3] = {}; // what the console gave for each of kClocks

    void raiseClocks()
    {
        if (R_FAILED(clkrstInitialize()))
            return;
        for (const Clock &clock : kClocks)
        {
            ClkrstSession session;
            if (R_FAILED(clkrstOpenSession(&session, clock.module, 3)))
                continue;
            u32 got = 0;
            for (u32 rate : clock.rates)
            {
                if (!rate)
                    break;
                if (R_SUCCEEDED(clkrstSetClockRate(&session, rate)) &&
                    R_SUCCEEDED(clkrstGetClockRate(&session, &got)) && got >= rate - rate / 50)
                    break;
            }
            std::printf("[gow-nx] clock %d: %u MHz\n", static_cast<int>(clock.module), got / 1000000u);
            s_granted[&clock - kClocks] = got;
            clkrstCloseSession(&session);
        }
        clkrstExit();
    }

    // One request at the start is not enough: the system ends its loading boost
    // about then, and when that comes after the request the CPU goes back to
    // 1020 MHz for the whole session (seen on 2026-12-13: the first fight at 18
    // fps instead of 28, sys-clk's log.txt has the change). So the rates granted
    // at the start are looked at every second, and asked for again if lower.
    // The GH build does the same (nx_keep_clocks, switch/src/nx_startup.cpp).
    void keepClocks(void *)
    {
        if (R_FAILED(clkrstInitialize()))
            return;
        unsigned lines = 0;
        for (;;)
        {
            svcSleepThread(1000000000ll);
            if (appletGetFocusState() != AppletFocusState_InFocus)
                continue; // the clocks are the HOME menu's
            for (size_t i = 0; i < sizeof(kClocks) / sizeof(kClocks[0]); ++i)
            {
                ClkrstSession session;
                if (!s_granted[i] || R_FAILED(clkrstOpenSession(&session, kClocks[i].module, 3)))
                    continue;
                u32 now = 0, after = 0;
                if (R_SUCCEEDED(clkrstGetClockRate(&session, &now)) && now && now < s_granted[i] - s_granted[i] / 50)
                {
                    clkrstSetClockRate(&session, s_granted[i]);
                    clkrstGetClockRate(&session, &after);
                    if (++lines <= 50u)
                        std::fprintf(stderr, "[gow-nx] clock %d had dropped to %u MHz, now %u\n",
                                     static_cast<int>(kClocks[i].module), now / 1000000u, after / 1000000u);
                }
                clkrstCloseSession(&session);
            }
        }
    }

    Thread s_clockThread;
    struct ClockKeeper
    {
        ClockKeeper() { startSideThread(s_clockThread, keepClocks); }
    } s_clockKeeper; // after userAppInit, which raises them

    // The Switch's defaults for upstream's settings (gow-native-pc's
    // tools/pipeline/modules/game.ps1 writes the PC's into gow-native.boot).
    // sdmc:/switch/gow/env.txt: one KEY=VALUE per line, read before the
    // defaults and over them, to change a setting (a diagnostic, a pad
    // script) without a new build. Lines starting with # are skipped.
    void fileSettings()
    {
        FILE *file = std::fopen(GOW_DATA_DIR "/env.txt", "r");
        if (!file)
            return;
        char line[1024];
        while (std::fgets(line, sizeof(line), file))
        {
            line[std::strcspn(line, "\r\n")] = 0;
            char *split = std::strchr(line, '=');
            if (line[0] == '#' || !split)
                continue;
            *split = 0;
            setenv(line, split + 1, 1);
            std::printf("[gow-nx] env %s=%s\n", line, split + 1);
        }
        std::fclose(file);
    }

    void defaultSettings()
    {
        static const char *const kSettings[][2] = {
            // The memory card's image. The game's card driver (memory_card.cpp) opens this,
            // not IoPaths::mcRoot (gow_nx_paths.cpp): without it the image goes next to the
            // ELF, in the romfs, and nothing is ever saved. The folder is made there.
            {"GOW_MC0", GOW_DATA_DIR "/mc0/Mcd001.ps2"},
            {"PS2X_GS_WORKER", "1"},          // the GS on its own thread
            {"GOW_GS_FINISH_ASINCRONO", "1"}, // GS FINISH answered without waiting for the GPU
            {"GOW_GS_EARLY_FINISH", "1"},
            {"GOW_VU1N_X64", "0"},            // no x86-64 JIT: the precompiled VU1 code and the interpreter
            {"TOBIICHI_PANORAMICO", "16:9"},  // the Switch's screen
            {"TOBIICHI_ANCHO", "1280"},
            {"TOBIICHI_ALTO", "720"},
            {"GOW_GS_PIPELINED", "255"}, // patches/zz-gr-pipelined.patch: the game does not wait for the GS's queue
            {"GOW_FRAME_CAP", "30"},   // ghostrider_overrides.cpp, as GOW_CLOCK_CATCHUP
            {"GOW_CLOCK_CATCHUP", "1"},
            {"GOW_PERF_FRAME_PC", GOW_FRAME_PC}, // once per game frame, for GOW_PERF_DIAG
            // The GS's contexts do not really share with the host's in switch-mesa
            // (fences from one are invalid in the other), so frames go through RAM;
            // the fragment shader costs too much above the native resolution
            // (docs/jogos/god-of-war/renderer.md).
            {"PS2X_GS_DIRECT_PRESENT", "0"},
            {"PS2X_GS_HW_SCALE", "1"},
            {"GOW_DYN_SCALE", "0"}, // fixed: a change of scale lost a picture drawn once (the loading screens)
            // smoother edges at the native scale: FXAA, then FSR 1's EASU up to 720p
            // (fsr1_scaler.cpp). Above 1x the GPU does not hold 30 frames on the screen
            {"TOBIICHI_FXAA", "1"},
            {"GOW_FSR", "1"},
            {"GOW_GL_FS_PATCH", "65"},
            // texture uploads by compute shader for the GS too, not only the host
            {"GOW_GL_GPU_UPLOAD", "2"},
            // presentations queued behind the GS commands, not waited for
            // (switch/gow/patches/async-ram-present.patch, present_on_flip.cpp)
            {"GOW_ASYNC_PRESENT", "1"},
            // a deeper GS command queue (8 upstream): the stages overlap more, and
            // with asynchronous presentation the screen no longer waits for it
            {"PS2X_GS_QUEUE_CHUNKS", "32"},
            // one presentation per game flip, read back whole (not the one before):
            // half the readbacks of a late copy plus a follow-up, same frame rate
            {"GOW_PRESENT_FOLLOWUP", "0"},
            {"GOW_GL_READBACK_SYNC", "1"},
            // the frame's wait and copy out of the GPU buffer on the host, not
            // the GS worker (gs_readback.cpp): title 31.0 -> 32.5 frames a second
            {"GOW_GL_HOST_COPY", "1"},
            // the GL lock's slice (gl_lock.cpp): the GS worker keeps it up to 16 ms
            // while the host waits; title 32.5 -> 33.2 (the host presents ~55 a second)
            {"GOW_GL_SLICE_US", "16000"},
            // the game's own PlayStation button prompts: the Switch's buttons go by
            // position (B = cross), and the replaced prompts named the Xbox's
            {"GOW_ICONOS", "0"},
            // the disc in the NSP is the original one: no translators' logo to take off
            // the movies (mpeg_delogo.cpp; the filter leaves marks of its own)
            {"GOW_DELOGO", "0"},
            // the PlayStation's own layout, by position: B = cross, A = circle, Y = square,
            // X = triangle, L/R = L1/R1, ZL/ZR = L2/R2. Upstream defaults to one after
            // Devil May Cry 5, which moves the attacks and swaps L2 and R2 (ps2_pad.cpp)
            {"TOBIICHI_DMC5_CONTROLS", "0"},
            // VU1 blocks in their fast build, chained (GCC has no musttail, so the
            // upstream leaves chaining off): 20 to 23 frames a second on the title
            {"GOW_VU1_FAST", "1"},
            {"GOW_VU1N_CHAIN", "1"},
            // Threads by creation order (nx_threads logs what each runs): 1 VIF1 and
            // VU1, 2 the GS's GL worker, 3 the GS stage (GIF and draw batches),
            // 4 audio, 5 the game (EE and IOP). The stage may also run on core 0,
            // where the host mostly sleeps.
            // Threads: 1 VIF1/VU1, 2 GL worker, 3 GS stage, 4 audio, 5 EE/IOP.
            // Measured CPU on the ship (GOW_NX_BUSY, 2026-12-13): VU1 88%, GL 57%,
            // EE 45%, GS stage 35%, main 17%; the VU1 and the EE shared core 1
            // (cores 1-2 at ~190%) while core 0 ran at ~50%. The VU1, the wall,
            // gets core 1 alone; the EE and the audio core 0; the GL worker and
            // the GS stage core 2; each but the VU1 free to move between 0 and 2
            // (mask 5). The audio on core 2, beside the GL worker and the GS
            // stage at 65% + 55%, starved: gaps.
            // Ghost Rider: the GS stage alone on core 3 (main.npdm highest_cpu_id 3), as in God of War I; core 2 keeps
            // the GL worker, free for a second VU1 half. Measured with the 84-zone profile tour of 2026-12-17.
            {"NX_THREAD_CORES", "1:1:2,2:2:5,3:3:8,4:0:5,5:0:5"},
            // No NX_THREAD_PRIO by default: the VU1 at 0x2B (one above the rest)
            // held core 1, which it shares with the EE, and on the ship the
            // audio went silent for seconds (drainAudio not called in 3-9 of
            // 35 five-second windows); measured 2026-12-13.
            // raylib's frame limiter has no sleep on the Switch (WaitTime sleeps
            // only on Windows, Linux and Apple): it spun on core 0, a third of the
            // core. The swap interval paces the host instead, asleep.
            {"TOBIICHI_VSYNC", "1"},
            {"TOBIICHI_VENTANA_FPS", "0"},
        };
        for (const auto &setting : kSettings)
            setenv(setting[0], setting[1], 0);
    }
}

// The PGO build's counter dump (gow_pgo.cpp, only with GOW_PGO=generate).
extern "C" void gow_pgo_start(void) __attribute__((weak));

extern "C" void userAppInit(void)
{
    mkdir(kDataDir, 0777);
    fileSettings();
    // The log goes to a PC over TCP when env.txt names one (GOW_LOG_HOST=<ip>,
    // something listening on port 28771 as nxlink -s or nxagent run -s do):
    // the SD file stays locked while the game holds it open, so it can only
    // be read after the game ends. Launched through nxlink, the same socket.
    bool nxlink = false;
    if (R_SUCCEEDED(socketInitializeDefault()))
    {
        const char *host = std::getenv("GOW_LOG_HOST");
        if (host && *host && !__nxlink_host.s_addr)
            inet_aton(host, &__nxlink_host);
        const int log = __nxlink_host.s_addr ? nxlinkStdio() : -1;
        nxlink = log >= 0;
        // A thread that logs holds stderr's lock while it sends: with the
        // Wi-Fi gone, any other that logs (the audio's) would wait behind it.
        const timeval limit{0, 100000};
        if (nxlink)
            setsockopt(log, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit);
    }
    if (!nxlink)
    {
        std::freopen(GOW_DATA_DIR "/gow.log", "w", stdout);
        std::freopen(GOW_DATA_DIR "/gow.log", "a", stderr);
    }
    setvbuf(stdout, nullptr, _IOLBF, 0);
    if (nxlink)
        dup2(STDOUT_FILENO, STDERR_FILENO);
    setvbuf(stderr, nullptr, _IONBF, 0);

    const Result romfs = romfsInit();
    std::printf("[gow-nx] romfs %s (0x%x)\n", R_SUCCEEDED(romfs) ? "mounted" : "missing", romfs);

    // nxlink repeats the NRO's own name as argv[1]; upstream reads the ELF there.
    if (__system_argc > 1 && std::strstr(__system_argv[1], ".nro"))
    {
        for (int i = 1; i + 1 < __system_argc; ++i)
            __system_argv[i] = __system_argv[i + 1];
        --__system_argc;
    }
    if (__system_argc < 2)
    {
        std::snprintf(s_arg1, sizeof(s_arg1), "%s", kElf);
        __system_argc = 2;
        __system_argv = s_argv;
    }
    std::printf("[gow-nx] guest ELF %s\n", __system_argv[1]);

    defaultSettings();
    chdir(kDataDir);
    raiseClocks();
    if (gow_pgo_start)
        gow_pgo_start();
}

// The runtime leaves worker threads running when main returns; ending the
// whole process here avoids hbloader's abort (2347-0018) after an NRO run.
extern "C" void userAppExit(void)
{
    std::fflush(stdout);
    std::fflush(stderr);
    romfsExit();
    socketExit();
    svcExitProcess();
}
