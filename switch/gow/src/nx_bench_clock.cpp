// The VU1 benchmark at the CPU clock the game will run at: 1785 MHz, the
// stock maximum an application may set (docs/guia/09-desempenho.md). Reports
// what it got on stdout (nxlink), then the replay runs (upstream's tools/test/vu1_tasks.cpp).

#include <switch.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

extern "C" int __system_argc;
extern "C" char **__system_argv;

extern "C" void userAppInit(void)
{
    // stdout to the PC when launched through nxlink (nxagent run -s).
    if (R_SUCCEEDED(socketInitializeDefault()))
        nxlinkStdio();
    // Line by line: the replay prints one line per task, and a full buffer
    // would hold them all until exit.
    setvbuf(stdout, nullptr, _IOLBF, 0);
    // The replay reports errors on stderr: same socket.
    dup2(STDOUT_FILENO, STDERR_FILENO);
    setvbuf(stderr, nullptr, _IONBF, 0);
    // nxlink passes the NRO's own name again as argv[1]; upstream's main
    // expects its options there, so it goes.
    if (__system_argc > 1 && std::strstr(__system_argv[1], ".nro"))
    {
        for (int i = 1; i + 1 < __system_argc; ++i)
            __system_argv[i] = __system_argv[i + 1];
        --__system_argc;
    }
    // NAME=value arguments go to the environment (GOW_VU1_FAST=1 ...): this runs
    // before the static constructors that read it.
    int kept = 0;
    for (int i = 0; i < __system_argc; ++i)
    {
        char *const arg = __system_argv[i];
        char *const equals = i > 0 ? std::strchr(arg, '=') : nullptr;
        if (equals && arg[0] != '-')
        {
            *equals = 0;
            setenv(arg, equals + 1, 1);
            *equals = '=';
        }
        else
            __system_argv[kept++] = arg;
    }
    __system_argc = kept;
    for (int i = 0; i < __system_argc; ++i)
        std::printf("[gow-bench] argv[%d] = %s\n", i, __system_argv[i]);
    if (R_FAILED(clkrstInitialize()))
        return;
    ClkrstSession session;
    if (R_SUCCEEDED(clkrstOpenSession(&session, PcvModuleId_CpuBus, 3)))
    {
        u32 hz = 0;
        clkrstSetClockRate(&session, 1785000000u);
        clkrstGetClockRate(&session, &hz);
        std::printf("[gow-bench] CPU %u MHz\n", hz / 1000000u);
        clkrstCloseSession(&session);
    }
    clkrstExit();
}

// The runtime leaves worker threads running when main returns, and hbloader,
// unmapping the finished NRO under them, aborts with 2347-0018 (a crash
// report per run). Ending the whole process here returns to HOME instead.
extern "C" void userAppExit(void)
{
    std::fflush(stdout);
    socketExit();
    svcExitProcess();
}

// The runtime's window code (glfw_egl.cpp) asks the game's GL hooks for its
// entry points. The replay never opens a window: pass-throughs.
extern "C" void *gow_gl_wrap(const char *, void *real) { return real; }
extern "C" void *gow_gs_readback_hook(void *real) { return real; }
extern "C" void *gow_gs_upload_hook(void *real, int) { return real; }
extern "C" void *gow_gl_state_cache(const char *, void *real) { return real; }
extern "C" void gow_gl_state_cache_reset(void) {}
