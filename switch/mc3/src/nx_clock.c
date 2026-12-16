/* CPU, GPU and memory at the highest rate the console grants, kept there.
 *
 * Upstream runs at the console's defaults (handheld: CPU 1020, GPU 307 MHz).
 * One request at the start is not enough: the end of the system's loading
 * boost, the HOME menu, sleep and the dock all put the defaults back, so the
 * rates are checked every second while the game has the focus
 * (docs/guia/09-desempenho.md). Same table as switch/gow2.
 *
 * MC3_CPU_MHZ=1020 holds the CPU at a lower rate, to compare two builds in a
 * scene that is under the frame cap at full speed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <switch.h>

typedef struct {
    const char *name;
    PcvModuleId module;
    u32 rates[6]; /* highest first, 0 ends */
    u32 granted;
} Clock;

static Clock s_clocks[] = {
    /* 1963.5 needs the loader kip; without it 1785 is the next one */
    {"cpu", PcvModuleId_CpuBus, {1963500000u, 1785000000u, 1581000000u, 1428000000u, 1224000000u, 0}, 0},
    {"gpu", PcvModuleId_GPU, {921600000u, 844800000u, 768000000u, 0}, 0},
    {"mem", PcvModuleId_EMC, {1600000000u, 1331200000u, 0}, 0},
};

static Thread s_thread;

static void raise_clock(Clock *clock)
{
    ClkrstSession session;
    if (R_FAILED(clkrstOpenSession(&session, clock->module, 3)))
        return;
    u32 got = 0;
    for (const u32 *rate = clock->rates; *rate; ++rate)
        if (R_SUCCEEDED(clkrstSetClockRate(&session, *rate)) &&
            R_SUCCEEDED(clkrstGetClockRate(&session, &got)) && got >= *rate - *rate / 50)
            break;
    clkrstCloseSession(&session);
    clock->granted = got;
}

static void keep_clock(Clock *clock)
{
    static unsigned lines;
    ClkrstSession session;
    if (!clock->granted || R_FAILED(clkrstOpenSession(&session, clock->module, 3)))
        return;
    u32 now = 0, after = 0;
    if (R_SUCCEEDED(clkrstGetClockRate(&session, &now)) && now && now < clock->granted - clock->granted / 50) {
        clkrstSetClockRate(&session, clock->granted);
        clkrstGetClockRate(&session, &after);
        if (++lines <= 50)
            fprintf(stderr, "[clock] %s had dropped to %u MHz, now %u\n", clock->name, now / 1000000u, after / 1000000u);
    }
    clkrstCloseSession(&session);
}

static void clock_thread(void *arg)
{
    (void)arg;
    svcSleepThread(2000000000ll); /* the log is open by then */
    const char *lower = getenv("MC3_CPU_MHZ"); /* the settings file is read by then */
    if (lower && atoi(lower) > 0) {
        ClkrstSession session;
        if (R_SUCCEEDED(clkrstOpenSession(&session, s_clocks[0].module, 3))) {
            clkrstSetClockRate(&session, (u32)atoi(lower) * 1000000u);
            clkrstGetClockRate(&session, &s_clocks[0].granted);
            clkrstCloseSession(&session);
        }
    }
    for (unsigned i = 0; i < sizeof s_clocks / sizeof *s_clocks; ++i)
        fprintf(stderr, "[clock] %s: %u MHz granted\n", s_clocks[i].name, s_clocks[i].granted / 1000000u);
    for (;;) {
        if (appletGetFocusState() == AppletFocusState_InFocus) /* else they are the HOME menu's */
            for (unsigned i = 0; i < sizeof s_clocks / sizeof *s_clocks; ++i)
                keep_clock(&s_clocks[i]);
        svcSleepThread(1000000000ll);
    }
}

__attribute__((constructor)) static void start_clock_keeper(void)
{
    if (R_FAILED(clkrstInitialize()))
        return;
    for (unsigned i = 0; i < sizeof s_clocks / sizeof *s_clocks; ++i)
        raise_clock(&s_clocks[i]);
    if (R_SUCCEEDED(threadCreate(&s_thread, clock_thread, NULL, NULL, 0x4000, 0x2C, -2)))
        threadStart(&s_thread);
}
