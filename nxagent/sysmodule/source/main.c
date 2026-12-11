// nxagent entry point: process setup, the links (TCP, USB), login and dispatch.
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
#include <strings.h>
#include <sys/time.h>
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

bool conn_send_all(Conn* c, const void* p, size_t n) {
    return n == 0 || c->write(c, p, n);
}

bool conn_recv_all(Conn* c, void* p, size_t n) {
    u8* dst = p;
    while (n) {
        if (c->rpos < c->rlen) {
            size_t take = c->rlen - c->rpos;
            if (take > n) take = n;
            memcpy(dst, c->rbuf + c->rpos, take);
            c->rpos += take;
            dst += take;
            n -= take;
            continue;
        }
        // Big reads skip the buffer.
        if (n >= sizeof(c->rbuf)) {
            int r = c->read(c, dst, n);
            if (r <= 0) return false;
            dst += r;
            n -= (size_t)r;
            continue;
        }
        int r = c->read(c, c->rbuf, sizeof(c->rbuf));
        if (r <= 0) return false;
        c->rpos = 0;
        c->rlen = (size_t)r;
    }
    return true;
}

bool conn_skip(Conn* c, u64 n) {
    u8 scratch[0x1000];
    while (n) {
        size_t take = n < sizeof(scratch) ? (size_t)n : sizeof(scratch);
        if (!conn_recv_all(c, scratch, take)) return false;
        n -= take;
    }
    return true;
}

bool reply_header(Conn* c, u64 n) {
    char head[32];
    int len = snprintf(head, sizeof(head), "OK %llu\n", (unsigned long long)n);
    return conn_send_all(c, head, (size_t)len);
}

void reply_ok(Conn* c, const void* data, size_t n) {
    if (reply_header(c, n) && n) conn_send_all(c, data, n);
}

void reply_text(Conn* c, const char* fmt, ...) {
    char text[1024];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    if (len < 0) len = 0;
    if ((size_t)len >= sizeof(text)) len = sizeof(text) - 1;
    reply_ok(c, text, (size_t)len);
}

void reply_buf(Conn* c, Buf* b) {
    reply_ok(c, b->data, b->size);
    buf_free(b);
}

void reply_err(Conn* c, Result rc, const char* fmt, ...) {
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    for (char* c = msg; *c; c++)
        if (*c == '\n') *c = ' ';
    char line[600];
    int len = snprintf(line, sizeof(line), "ERR 0x%x %s\n", rc, msg);
    conn_send_all(c, line, (size_t)len);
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

bool svc_ensure(Conn* c, const char* name, Result (*init)(void), bool* ready) {
    if (*ready) return true;
    Result rc = init();
    if (R_FAILED(rc)) {
        reply_err(c, rc, "could not open %s", name);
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

static void cmd_ping(Conn* c, int argc, char** argv) {
    (void)argc;
    (void)argv;
    reply_text(c, "nxagent %s", NXAGENT_VERSION);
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
    {"INSTALL", cmd_install, 1},
    {"INSTALLFILE", cmd_installfile, 1},
    {"SHOT", cmd_shot, 0},
    {"REBOOT", cmd_reboot, 0},
    {"SHUTDOWN", cmd_shutdown, 0},
    {"HOLD", cmd_hold, 0},
    {"PRESS", cmd_press, 1},
    {"STICK", cmd_stick, 3},
    {"DETACH", cmd_detach, 0},
    {"USB", cmd_usb, 1},
};

#define MAX_LINE 2048
#define MAX_ARGS 16

// TCP and USB clients take turns: one command runs at a time.
static Mutex g_cmd_lock;

static bool read_line(Conn* c, char* line, size_t cap) {
    size_t n = 0;
    for (;;) {
        char ch;
        if (!conn_recv_all(c, &ch, 1)) return false;
        if (ch == '\n') break;
        if (ch == '\r') continue;
        if (n + 1 < cap) line[n++] = ch;
    }
    line[n] = '\0';
    return true;
}

// TCP logs in as soon as it connects. USB has no connect event: the PC sends
// HELLO, which (re)starts the login on either link.
static void serve(Conn* c, bool login_first) {
    bool authed = false;
    if (login_first) {
        if (!auth_login(c)) return;
        authed = true;
    }
    char line[MAX_LINE];
    while (read_line(c, line, sizeof(line))) {
        if (!line[0]) continue;
        if (strcmp(line, "HELLO") == 0) {
            authed = auth_login(c);
            if (!authed && login_first) return;
            continue;
        }
        if (!authed) {
            reply_err(c, 0, "login first");
            if (login_first) return;
            continue;
        }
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
            reply_err(c, 0, "unknown command %s", argv[0]);
            continue;
        }
        if (argc - 1 < cmd->min_args) {
            reply_err(c, 0, "%s needs %d argument(s)", cmd->name, cmd->min_args);
            continue;
        }
        mutexLock(&g_cmd_lock);
        cmd->fn(c, argc, argv);
        mutexUnlock(&g_cmd_lock);
    }
}

// ---- TCP ----

static int tcp_read(Conn* c, void* buf, size_t max) {
    for (;;) {
        ssize_t r = recv(c->fd, buf, max, 0);
        if (r < 0 && errno == EINTR) continue;
        return (int)r;
    }
}

static bool tcp_write(Conn* c, const void* buf, size_t n) {
    const u8* p = buf;
    while (n) {
        ssize_t w = send(c->fd, p, n, 0);
        if (w <= 0) {
            if (w < 0 && errno == EINTR) continue;
            return false;
        }
        p += w;
        n -= (size_t)w;
    }
    return true;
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

static Conn g_tcp_conn;

static void tcp_server(void) {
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
                int fd = accept(ls, (struct sockaddr*)&peer, &plen);
                if (fd < 0) {
                    agent_log("accept failed (errno %d)", errno);
                    break;
                }
                if (!auth_peer_allowed(peer.sin_addr.s_addr)) {
                    agent_log("%s: not in the allow list", inet_ntoa(peer.sin_addr));
                    close(fd);
                    continue;
                }
                int one = 1;
                setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
                int window = 0x40000;
                setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &window, sizeof(window));
                setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &window, sizeof(window));
                // A client that stops talking must not hold the agent.
                struct timeval tv = {.tv_sec = 120, .tv_usec = 0};
                setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

                Conn* c = &g_tcp_conn;
                c->read = tcp_read;
                c->write = tcp_write;
                c->fd = fd;
                c->peer_ip = peer.sin_addr.s_addr;
                c->rpos = c->rlen = 0;
                snprintf(c->peer, sizeof(c->peer), "%s", inet_ntoa(peer.sin_addr));
                agent_log("client %s", c->peer);
                serve(c, true);
                close(fd);
            }
            close(ls);
            svcSleepThread(1000000000ULL);
        }
        socketExit();
    }
}

// ---- USB ----
// usbComms with libnx's defaults (VID 057E, PID 3000, one bulk interface).
// Holding usb:ds keeps other homebrew (DBI's MTP) off the port, so it is
// opt-in: USB on writes usb.flag.

// libnx's synchronous usbComms reads through a bounce page when the buffer is
// not page-aligned, and its first transfer is then 0x1000 minus the
// misalignment: not a whole number of 512-byte packets, so a full packet
// from the PC overflows it and the endpoint is dead. It also waits forever.
// So: one page-aligned staging buffer, transfers in multiples of 512, and
// async URBs with a deadline. A URB still pending after a timeout is waited
// for again on the next call instead of being posted twice.
#define USB_XFER 0x10000
// Short: the PC sends a command's bytes back to back, so a 15 s gap means
// it is gone. An idle link just loops back into serve().
#define USB_TIMEOUT_NS (15ULL * 1000000000ULL)

static u8 g_usb_in[USB_XFER] __attribute__((aligned(0x1000)));
static u8 g_usb_out[USB_XFER] __attribute__((aligned(0x1000)));
static size_t g_usb_in_pos, g_usb_in_len;
static bool g_usb_read_pending, g_usb_write_pending;
static u32 g_usb_read_urb, g_usb_write_urb;

static int usb_read(Conn* c, void* buf, size_t max) {
    (void)c;
    if (g_usb_in_pos == g_usb_in_len) {
        if (!g_usb_read_pending) {
            Result rc = usbCommsReadAsync(g_usb_in, USB_XFER, &g_usb_read_urb, 0);
            if (R_FAILED(rc)) {
                svcSleepThread(1000000000ULL);  // not configured yet
                return -1;
            }
            g_usb_read_pending = true;
        }
        Event* ev = usbCommsGetReadCompletionEvent(0);
        if (R_FAILED(eventWait(ev, USB_TIMEOUT_NS))) return -1;  // still pending
        u32 got = 0;
        Result rc = usbCommsGetReadResult(g_usb_read_urb, &got, 0);
        g_usb_read_pending = false;
        if (R_FAILED(rc) || got == 0) return -1;
        g_usb_in_pos = 0;
        g_usb_in_len = got > USB_XFER ? USB_XFER : got;
    }
    size_t take = g_usb_in_len - g_usb_in_pos;
    if (take > max) take = max;
    memcpy(buf, g_usb_in + g_usb_in_pos, take);
    g_usb_in_pos += take;
    return (int)take;
}

static bool usb_write_wait(void) {
    Event* ev = usbCommsGetWriteCompletionEvent(0);
    if (R_FAILED(eventWait(ev, USB_TIMEOUT_NS))) return false;  // PC stopped reading
    u32 sent = 0;
    Result rc = usbCommsGetWriteResult(g_usb_write_urb, &sent, 0);
    g_usb_write_pending = false;
    return R_SUCCEEDED(rc);
}

// A transfer whose size is a multiple of 512 ends without a short packet,
// and the PC's read would wait for more: those end one byte early.
static bool usb_write(Conn* c, const void* buf, size_t n) {
    (void)c;
    const u8* p = buf;
    if (g_usb_write_pending && !usb_write_wait()) return false;
    while (n) {
        size_t take = n > USB_XFER - 1 ? USB_XFER - 1 : n;
        if (take % 512 == 0) take--;
        memcpy(g_usb_out, p, take);
        Result rc = usbCommsWriteAsync(g_usb_out, take, &g_usb_write_urb, 0);
        if (R_FAILED(rc)) return false;
        g_usb_write_pending = true;
        if (!usb_write_wait()) return false;
        p += take;
        n -= take;
    }
    return true;
}

static Thread g_usb_thread;
static bool g_usb_started;
static Conn g_usb_conn;

static void usb_main(void* arg) {
    (void)arg;
    Result rc = usbCommsInitialize();
    if (R_FAILED(rc)) {
        agent_log("usbCommsInitialize 0x%x", rc);
        return;
    }
    agent_log("usb ready");
    Conn* c = &g_usb_conn;
    c->read = usb_read;
    c->write = usb_write;
    c->fd = -1;
    c->peer_ip = 0;
    snprintf(c->peer, sizeof(c->peer), "usb");
    for (;;) {
        c->rpos = c->rlen = 0;
        g_usb_in_pos = g_usb_in_len = 0;
        serve(c, false);
    }
}

static bool usb_start(void) {
    if (g_usb_started) return true;
    Result rc = threadCreate(&g_usb_thread, usb_main, NULL, NULL, 0x8000, 0x2C, -2);
    if (R_FAILED(rc)) {
        agent_log("usb thread 0x%x", rc);
        return false;
    }
    threadStart(&g_usb_thread);
    g_usb_started = true;
    return true;
}

void cmd_usb(Conn* c, int argc, char** argv) {
    (void)argc;
    if (strcasecmp(argv[1], "on") == 0) {
        FILE* f = fopen(NXAGENT_USB_FLAG, "w");
        if (f) fclose(f);
        if (!usb_start()) {
            reply_err(c, 0, "could not start the USB thread");
            return;
        }
        reply_text(c, "usb on");
    } else if (strcasecmp(argv[1], "off") == 0) {
        remove(NXAGENT_USB_FLAG);
        reply_text(c, g_usb_started ? "usb off from the next start" : "usb off");
    } else {
        reply_text(c, "usb %s", g_usb_started ? "on" : "off");
    }
}

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    mkdir("sdmc:/config", 0777);
    mkdir(NXAGENT_DIR, 0777);
    remove(NXAGENT_LOG_PATH);
    agent_log("nxagent %s up, HOS %u.%u.%u", NXAGENT_VERSION, HOSVER_MAJOR(hosversionGet()),
              HOSVER_MINOR(hosversionGet()), HOSVER_MICRO(hosversionGet()));
    auth_load_key();

    struct stat st;
    if (stat(NXAGENT_USB_FLAG, &st) == 0) usb_start();

    tcp_server();
    return 0;
}
