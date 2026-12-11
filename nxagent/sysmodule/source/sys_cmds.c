// System commands: versions, processes, installed titles, screenshots, power.
#include "nxagent.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool g_pmdmnt, g_pmshell, g_ns;

static Result open_pmdmnt(void) { return pmdmntInitialize(); }
static Result open_pmshell(void) { return pmshellInitialize(); }
static Result open_ns(void) { return nsInitialize(); }

void cmd_info(Conn* c, int argc, char** argv) {
    (void)argc;
    (void)argv;
    Buf b = {0};
    u32 hos = hosversionGet();
    buf_printf(&b, "agent\t%s\n", NXAGENT_VERSION);
    buf_printf(&b, "hos\t%u.%u.%u\n", HOSVER_MAJOR(hos), HOSVER_MINOR(hos), HOSVER_MICRO(hos));

    // Exosphère answers config item 65000 with the Atmosphère version.
    if (R_SUCCEEDED(splInitialize())) {
        u64 v = 0;
        if (R_SUCCEEDED(splGetConfig((SplConfigItem)65000, &v)))
            buf_printf(&b, "ams\t%u.%u.%u\n", (unsigned)((v >> 56) & 0xFF),
                       (unsigned)((v >> 48) & 0xFF), (unsigned)((v >> 40) & 0xFF));
        u64 emummc = 0;
        // 65007: is this boot on emuMMC.
        if (R_SUCCEEDED(splGetConfig((SplConfigItem)65007, &emummc)))
            buf_printf(&b, "emummc\t%llu\n", (unsigned long long)emummc);
        splExit();
    }

    if (svc_ensure(c, "pm:dmnt", open_pmdmnt, &g_pmdmnt)) {
        u64 pid = 0, tid = 0;
        if (R_SUCCEEDED(pmdmntGetApplicationProcessId(&pid)) &&
            R_SUCCEEDED(pmdmntGetProgramId(&tid, pid)))
            buf_printf(&b, "app\t%llu\t%016llX\n", (unsigned long long)pid,
                       (unsigned long long)tid);
        else
            buf_printf(&b, "app\tnone\n");
    } else {
        buf_free(&b);
        return;
    }

    u64 used = 0, total = 0;
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    buf_printf(&b, "agent_mem\t%llu\t%llu\n", (unsigned long long)used,
               (unsigned long long)total);
    reply_buf(c, &b);
}

void cmd_ps(Conn* c, int argc, char** argv) {
    (void)argc;
    (void)argv;
    if (!svc_ensure(c, "pm:dmnt", open_pmdmnt, &g_pmdmnt)) return;
    static u64 pids[256];
    s32 count = 0;
    Result rc = svcGetProcessList(&count, pids, 256);
    if (R_FAILED(rc)) {
        reply_err(c, rc, "svcGetProcessList");
        return;
    }
    u64 app = 0;
    pmdmntGetApplicationProcessId(&app);
    Buf b = {0};
    for (s32 i = 0; i < count; i++) {
        u64 tid = 0;
        pmdmntGetProgramId(&tid, pids[i]);
        buf_printf(&b, "%llu\t%016llX\t%s\n", (unsigned long long)pids[i],
                   (unsigned long long)tid, pids[i] == app ? "app" : "");
    }
    reply_buf(c, &b);
}

void cmd_app(Conn* c, int argc, char** argv) {
    (void)argc;
    (void)argv;
    if (!svc_ensure(c, "pm:dmnt", open_pmdmnt, &g_pmdmnt)) return;
    u64 pid = 0, tid = 0;
    Result rc = pmdmntGetApplicationProcessId(&pid);
    if (R_FAILED(rc)) {
        reply_err(c, rc, "no application running");
        return;
    }
    pmdmntGetProgramId(&tid, pid);
    reply_text(c, "%llu\t%016llX", (unsigned long long)pid, (unsigned long long)tid);
}

void cmd_killapp(Conn* c, int argc, char** argv) {
    (void)argc;
    (void)argv;
    if (!svc_ensure(c, "pm:dmnt", open_pmdmnt, &g_pmdmnt)) return;
    if (!svc_ensure(c, "pm:shell", open_pmshell, &g_pmshell)) return;
    u64 pid = 0;
    Result rc = pmdmntGetApplicationProcessId(&pid);
    if (R_FAILED(rc)) {
        reply_err(c, rc, "no application running");
        return;
    }
    rc = pmshellTerminateProcess(pid);
    if (R_FAILED(rc))
        reply_err(c, rc, "terminate %llu", (unsigned long long)pid);
    else
        reply_text(c, "%llu", (unsigned long long)pid);
}

void cmd_kill(Conn* c, int argc, char** argv) {
    (void)argc;
    if (!svc_ensure(c, "pm:shell", open_pmshell, &g_pmshell)) return;
    u64 pid = strtoull(argv[1], NULL, 0);
    Result rc = pmshellTerminateProcess(pid);
    if (R_FAILED(rc))
        reply_err(c, rc, "terminate %llu", (unsigned long long)pid);
    else
        reply_ok(c, NULL, 0);
}

// APPS: installed titles, "id<TAB>version<TAB>name<TAB>publisher".
void cmd_apps(Conn* c, int argc, char** argv) {
    (void)argc;
    (void)argv;
    if (!svc_ensure(c, "ns", open_ns, &g_ns)) return;
    NsApplicationControlData* control = malloc(sizeof(NsApplicationControlData));
    NsApplicationRecord* records = malloc(sizeof(NsApplicationRecord) * 32);
    if (!control || !records) {
        free(control);
        free(records);
        reply_err(c, 0, "out of memory");
        return;
    }
    Buf b = {0};
    s32 offset = 0;
    for (;;) {
        s32 got = 0;
        Result rc = nsListApplicationRecord(records, 32, offset, &got);
        if (R_FAILED(rc) || got <= 0) break;
        for (s32 i = 0; i < got; i++) {
            u64 id = records[i].application_id;
            u64 size = 0;
            const char* name = "";
            const char* author = "";
            const char* version = "";
            if (R_SUCCEEDED(nsGetApplicationControlData(NsApplicationControlSource_Storage, id,
                                                         control, sizeof(*control), &size))) {
                for (int l = 0; l < 16; l++) {
                    if (control->nacp.lang[l].name[0]) {
                        name = control->nacp.lang[l].name;
                        author = control->nacp.lang[l].author;
                        break;
                    }
                }
                version = control->nacp.display_version;
            }
            buf_printf(&b, "%016llX\t%.16s\t%s\t%s\n", (unsigned long long)id, version, name, author);
        }
        offset += got;
    }
    free(control);
    free(records);
    reply_buf(c, &b);
}

void cmd_uninstall(Conn* c, int argc, char** argv) {
    (void)argc;
    if (!svc_ensure(c, "ns", open_ns, &g_ns)) return;
    u64 id = strtoull(argv[1], NULL, 16);
    Result rc = nsDeleteApplicationCompletely(id);
    if (R_FAILED(rc))
        reply_err(c, rc, "delete %016llX", (unsigned long long)id);
    else
        reply_ok(c, NULL, 0);
}

// SHOT: the screen as JPEG (1280x720), what the capture button would save.
void cmd_shot(Conn* c, int argc, char** argv) {
    (void)argc;
    (void)argv;
    // caps:sc has few sessions (sys-botbase holds one): open it per shot.
    Result rc = capsscInitialize();
    if (R_FAILED(rc)) {
        reply_err(c, rc, "could not open caps:sc");
        return;
    }
    const size_t cap = 0x80000;
    void* jpeg = malloc(cap);
    if (!jpeg) {
        capsscExit();
        reply_err(c, 0, "out of memory");
        return;
    }
    u64 size = 0;
    rc = capsscCaptureJpegScreenShot(&size, jpeg, cap, ViLayerStack_Default,
                                            2000000000LL);
    if (R_FAILED(rc))
        reply_err(c, rc, "capture");
    else
        reply_ok(c, jpeg, (size_t)size);
    free(jpeg);
    capsscExit();
}

static void power(Conn* c, bool reboot) {
    Result rc = bpcInitialize();
    if (R_FAILED(rc)) {
        reply_err(c, rc, "could not open bpc");
        return;
    }
    reply_ok(c, NULL, 0);
    agent_log(reboot ? "reboot" : "shutdown");
    svcSleepThread(300000000ULL);  // let the reply leave
    rc = reboot ? bpcRebootSystem() : bpcShutdownSystem();
    agent_log("bpc returned 0x%x", rc);
    bpcExit();
}

void cmd_reboot(Conn* c, int argc, char** argv) {
    (void)argc;
    (void)argv;
    power(c, true);
}

void cmd_shutdown(Conn* c, int argc, char** argv) {
    (void)argc;
    (void)argv;
    power(c, false);
}
