// nxagent entry point: process setup, the TCP server and command dispatch.
#include "nxagent.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

// The heap holds the socket transfer memory (0x100000), a screenshot buffer
// (0x80000) and a transfer buffer (0x40000). Sysmodules share a small system pool:
// keep this tight.
#define INNER_HEAP_SIZE 0x300000

u32 __nx_applet_type = AppletType_None;
u32 __nx_fs_num_sessions = 1;

void __libnx_initheap(void) {
    static u8 inner_heap[INNER_HEAP_SIZE];
    extern void* fake_heap_start;
    extern void* fake_heap_end;
    fake_heap_start = inner_heap;
    fake_heap_end = inner_heap + sizeof(inner_heap);
}

void __appInit(void) {
    Result rc = smInitialize();
    if (R_FAILED(rc)) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_SM));

    if (R_SUCCEEDED(setsysInitialize())) {
        SetSysFirmwareVersion fw;
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&fw)))
            hosversionSet(MAKEHOSVERSION(fw.major, fw.minor, fw.micro));
        setsysExit();
    }

    rc = fsInitialize();
    if (R_FAILED(rc)) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_FS));
    fsdevMountSdmc();
    // sm stays open: the other services are opened on first use.
}

void __appExit(void) {
    fsdevUnmountAll();
    fsExit();
    smExit();
}

// ---- buffers, replies, log ----

void buf_printf(Buf* b, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int need = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (need < 0) return;
    if (b->size + need + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 1024;
        while (cap < b->size + need + 1) cap *= 2;
        char* p = realloc(b->data, cap);
        if (!p) return;
        b->data = p;
        b->cap = cap;
    }
    va_start(ap, fmt);
    vsnprintf(b->data + b->size, b->cap - b->size, fmt, ap);
    va_end(ap);
    b->size += need;
}

void buf_free(Buf* b) {
    free(b->data);
    b->data = NULL;
    b->size = b->cap = 0;
}

bool net_send_all(int fd, const void* p, size_t n) {
    const u8* c = p;
    while (n) {
        ssize_t w = send(fd, c, n, 0);
        if (w <= 0) {
            if (w < 0 && errno == EINTR) continue;
            return false;
        }
        c += w;
        n -= (size_t)w;
    }
    return true;
}

bool net_recv_all(int fd, void* p, size_t n) {
    u8* c = p;
    while (n) {
        ssize_t r = recv(fd, c, n, 0);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return false;
        }
        c += r;
        n -= (size_t)r;
    }
    return true;
}

bool reply_header(int fd, u64 n) {
    char head[32];
    int len = snprintf(head, sizeof(head), "OK %llu\n", (unsigned long long)n);
    return net_send_all(fd, head, (size_t)len);
}

void reply_ok(int fd, const void* data, size_t n) {
    if (reply_header(fd, n) && n) net_send_all(fd, data, n);
}

void reply_text(int fd, const char* fmt, ...) {
    char text[1024];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    if (len < 0) len = 0;
    if ((size_t)len >= sizeof(text)) len = sizeof(text) - 1;
    reply_ok(fd, text, (size_t)len);
}

void reply_buf(int fd, Buf* b) {
    reply_ok(fd, b->data, b->size);
    buf_free(b);
}

void reply_err(int fd, Result rc, const char* fmt, ...) {
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    for (char* c = msg; *c; c++)
        if (*c == '\n') *c = ' ';
    char line[600];
    int len = snprintf(line, sizeof(line), "ERR 0x%x %s\n", rc, msg);
    net_send_all(fd, line, (size_t)len);
}

void agent_log(const char* fmt, ...) {
    FILE* f = fopen(NXAGENT_LOG_PATH, "a");
    if (!f) return;
    u64 ms = armTicksToNs(armGetSystemTick()) / 1000000ULL;
    fprintf(f, "[%llu.%03llu] ", (unsigned long long)(ms / 1000), (unsigned long long)(ms % 1000));
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

bool svc_ensure(int fd, const char* name, Result (*init)(void), bool* ready) {
    if (*ready) return true;
    Result rc = init();
    if (R_FAILED(rc)) {
        reply_err(fd, rc, "could not open %s", name);
        return false;
    }
    *ready = true;
    return true;
}

// ---- dispatch ----

typedef struct {
    const char* name;
    Handler fn;
    int min_args;  // not counting the command
} Command;

static void cmd_ping(int fd, int argc, char** argv) {
    (void)argc;
    (void)argv;
    reply_text(fd, "nxagent %s", NXAGENT_VERSION);
}

static const Command kCommands[] = {
    {"PING", cmd_ping, 0},
    {"INFO", cmd_info, 0},
    {"LS", cmd_ls, 1},
    {"STAT", cmd_stat, 1},
    {"GET", cmd_get, 1},
    {"PUT", cmd_put, 2},
    {"RM", cmd_rm, 1},
    {"MKDIR", cmd_mkdir, 1},
    {"MV", cmd_mv, 2},
    {"DF", cmd_df, 1},
    {"MOUNT", cmd_mount, 1},
    {"UMOUNT", cmd_umount, 1},
    {"PS", cmd_ps, 0},
    {"APP", cmd_app, 0},
    {"KILLAPP", cmd_killapp, 0},
    {"KILL", cmd_kill, 1},
    {"APPS", cmd_apps, 0},
    {"UNINSTALL", cmd_uninstall, 1},
    {"SHOT", cmd_shot, 0},
    {"REBOOT", cmd_reboot, 0},
    {"SHUTDOWN", cmd_shutdown, 0},
    {"HOLD", cmd_hold, 0},
    {"PRESS", cmd_press, 1},
    {"STICK", cmd_stick, 3},
    {"DETACH", cmd_detach, 0},
};

#define MAX_LINE 2048
#define MAX_ARGS 16

// Reads one request line byte by byte, so a PUT payload behind it stays in
// the socket. Returns false when the peer goes away.
static bool read_line(int fd, char* line, size_t cap) {
    size_t n = 0;
    for (;;) {
        char c;
        ssize_t r = recv(fd, &c, 1, 0);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return false;
        }
        if (c == '\n') break;
        if (c == '\r') continue;
        if (n + 1 < cap) line[n++] = c;
    }
    line[n] = '\0';
    return true;
}

static void serve(int fd) {
    char line[MAX_LINE];
    while (read_line(fd, line, sizeof(line))) {
        if (!line[0]) continue;
        char* argv[MAX_ARGS];
        int argc = 0;
        char* p = line;
        argv[argc++] = p;
        while (*p && argc < MAX_ARGS) {
            if (*p == '\t') {
                *p = '\0';
                argv[argc++] = p + 1;
            }
            p++;
        }
        const Command* cmd = NULL;
        for (size_t i = 0; i < sizeof(kCommands) / sizeof(kCommands[0]); i++) {
            if (strcasecmp(argv[0], kCommands[i].name) == 0) {
                cmd = &kCommands[i];
                break;
            }
        }
        if (!cmd) {
            reply_err(fd, 0, "unknown command %s", argv[0]);
            continue;
        }
        if (argc - 1 < cmd->min_args) {
            reply_err(fd, 0, "%s needs %d argument(s)", cmd->name, cmd->min_args);
            continue;
        }
        cmd->fn(fd, argc, argv);
    }
}

static int make_listener(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(NXAGENT_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0 || listen(fd, 2) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    mkdir("sdmc:/config", 0777);
    mkdir("sdmc:/config/nxagent", 0777);
    remove(NXAGENT_LOG_PATH);
    agent_log("nxagent %s up, HOS %u.%u.%u", NXAGENT_VERSION, HOSVER_MAJOR(hosversionGet()),
              HOSVER_MINOR(hosversionGet()), HOSVER_MICRO(hosversionGet()));

    // Bounded buffers: the defaults reserve several MB of transfer memory.
    // 2.5 MB/s with 0x20000 at most each way; Wi-Fi windows want more.
    static const SocketInitConfig kSocketConfig = {
        .tcp_tx_buf_size = 0x20000,
        .tcp_rx_buf_size = 0x20000,
        .tcp_tx_buf_max_size = 0x40000,
        .tcp_rx_buf_max_size = 0x40000,
        .udp_tx_buf_size = 0,
        .udp_rx_buf_size = 0,
        .sb_efficiency = 2,
        .num_bsd_sessions = 2,
        .bsd_service_type = BsdServiceType_Auto,
    };

    for (;;) {
        Result rc = socketInitialize(&kSocketConfig);
        if (R_FAILED(rc)) {
            agent_log("socketInitialize 0x%x, retrying", rc);
            svcSleepThread(2000000000ULL);
            continue;
        }
        int failures = 0;
        // A listener can die across sleep or a network change: rebuild it,
        // and the whole socket driver after repeated failures.
        while (failures < 5) {
            int ls = make_listener();
            if (ls < 0) {
                failures++;
                agent_log("listen failed (errno %d)", errno);
                svcSleepThread(2000000000ULL);
                continue;
            }
            agent_log("listening on %d", NXAGENT_PORT);
            failures = 0;
            for (;;) {
                struct sockaddr_in peer;
                socklen_t plen = sizeof(peer);
                int c = accept(ls, (struct sockaddr*)&peer, &plen);
                if (c < 0) {
                    agent_log("accept failed (errno %d)", errno);
                    break;
                }
                int one = 1;
                setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
                int window = 0x40000;
                setsockopt(c, SOL_SOCKET, SO_RCVBUF, &window, sizeof(window));
                setsockopt(c, SOL_SOCKET, SO_SNDBUF, &window, sizeof(window));
                agent_log("client %s", inet_ntoa(peer.sin_addr));
                serve(c);
                close(c);
            }
            close(ls);
            svcSleepThread(1000000000ULL);
        }
        socketExit();
    }
    return 0;
}
