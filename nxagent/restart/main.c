// nxagent-restart: stops the running agent and starts the one on the SD card,
// so a new build runs without rebooting the console. Sent by
// "nxagent.py update" over the homebrew menu's netloader; prints to nxlink.
#include <stdio.h>
#include <switch.h>

#define AGENT_PROGRAM_ID 0x4200000000004E58ULL

static u64 ms_now(void) { return armTicksToNs(armGetSystemTick()) / 1000000ULL; }
#define say(...)                                         \
    do {                                                 \
        printf("[%llu] ", (unsigned long long)ms_now()); \
        printf(__VA_ARGS__);                             \
        fflush(stdout);                                  \
    } while (0)

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    socketInitializeDefault();
    nxlinkStdio();

    Result rc = pmshellInitialize();
    if (R_FAILED(rc)) {
        say("restart: pm:shell 0x%x\n", rc);
        return 1;
    }
    pmdmntInitialize();

    u64 pid = 0;
    if (R_SUCCEEDED(pmdmntGetProcessId(&pid, AGENT_PROGRAM_ID))) {
        rc = pmshellTerminateProgram(AGENT_PROGRAM_ID);
        say("restart: stop pid %llu: 0x%x\n", (unsigned long long)pid, rc);
        // Wait until pm has reaped it, or the launch below says it is running.
        int i = 0;
        for (; i < 50 && R_SUCCEEDED(pmdmntGetProcessId(&pid, AGENT_PROGRAM_ID)); i++)
            svcSleepThread(100000000ULL);
        say("restart: %s after %d ms\n", i < 50 ? "gone" : "STILL RUNNING", i * 100);
    }

    say("restart: launching\n");
    // Storage None: Atmosphère takes the ExeFS from atmosphere/contents.
    const NcmProgramLocation loc = {.program_id = AGENT_PROGRAM_ID, .storageID = NcmStorageId_None};
    rc = pmshellLaunchProgram(0, &loc, &pid);
    say("restart: start: 0x%x pid %llu\n", rc, (unsigned long long)pid);

    pmdmntExit();
    pmshellExit();
    fflush(stdout);
    svcSleepThread(300000000ULL);
    socketExit();
    return R_SUCCEEDED(rc) ? 0 : 1;
}
