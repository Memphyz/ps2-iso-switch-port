// nxagent: a background sysmodule that lets a PC drive the console over TCP
// or USB. One text request line per command, binary-safe replies, and a
// challenge-response login first (see docs/guia/12-agente.md).
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <switch.h>

#define NXAGENT_VERSION "0.3.0"
#define NXAGENT_PORT 6200
#define NXAGENT_PROGRAM_ID 0x4200000000004E58ULL
#define NXAGENT_DIR "sdmc:/config/nxagent"
#define NXAGENT_LOG_PATH NXAGENT_DIR "/agent.log"
#define NXAGENT_KEY_PATH NXAGENT_DIR "/key"
#define NXAGENT_ALLOW_PATH NXAGENT_DIR "/allow"
#define NXAGENT_USB_FLAG NXAGENT_DIR "/usb.flag"

// Chunk size of file transfers and installs.
#define NXAGENT_IO_CHUNK 0x40000

// One client link: a TCP socket or the USB interface. Reads go through a
// small buffer, so request lines are not read a byte per call.
typedef struct Conn {
    int (*read)(struct Conn* c, void* buf, size_t max);  // >0 bytes, <=0 gone
    bool (*write)(struct Conn* c, const void* buf, size_t n);
    int fd;
    char peer[32];
    u32 peer_ip;  // network order; 0 for USB
    size_t rpos, rlen;
    u8 rbuf[0x4000];
} Conn;

// Growable byte buffer for text replies.
typedef struct {
    char* data;
    size_t size;
    size_t cap;
} Buf;

void buf_printf(Buf* b, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
void buf_free(Buf* b);

bool conn_send_all(Conn* c, const void* p, size_t n);
bool conn_recv_all(Conn* c, void* p, size_t n);
// Reads and throws away n bytes (to keep the stream in step after an error).
bool conn_skip(Conn* c, u64 n);

// Replies: "OK <n>\n" + n bytes, or "ERR <result> <message>\n".
bool reply_header(Conn* c, u64 n);
void reply_ok(Conn* c, const void* data, size_t n);
void reply_text(Conn* c, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
void reply_buf(Conn* c, Buf* b);
void reply_err(Conn* c, Result rc, const char* fmt, ...) __attribute__((format(printf, 3, 4)));

void agent_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// Services that are opened on first use and kept open.
bool svc_ensure(Conn* c, const char* name, Result (*init)(void), bool* ready);

// auth.c
bool auth_load_key(void);
bool auth_peer_allowed(u32 ip_be);
bool auth_login(Conn* c);  // greeting + AUTH; false closes the link

// Command handlers: argv[0] is the command.
typedef void (*Handler)(Conn* c, int argc, char** argv);

void cmd_ls(Conn* c, int argc, char** argv);
void cmd_stat(Conn* c, int argc, char** argv);
void cmd_get(Conn* c, int argc, char** argv);
void cmd_put(Conn* c, int argc, char** argv);
void cmd_rm(Conn* c, int argc, char** argv);
void cmd_mkdir(Conn* c, int argc, char** argv);
void cmd_mv(Conn* c, int argc, char** argv);
void cmd_df(Conn* c, int argc, char** argv);
void cmd_mount(Conn* c, int argc, char** argv);
void cmd_umount(Conn* c, int argc, char** argv);

void cmd_info(Conn* c, int argc, char** argv);
void cmd_ps(Conn* c, int argc, char** argv);
void cmd_app(Conn* c, int argc, char** argv);
void cmd_killapp(Conn* c, int argc, char** argv);
void cmd_kill(Conn* c, int argc, char** argv);
void cmd_apps(Conn* c, int argc, char** argv);
void cmd_uninstall(Conn* c, int argc, char** argv);
void cmd_shot(Conn* c, int argc, char** argv);
void cmd_reboot(Conn* c, int argc, char** argv);
void cmd_shutdown(Conn* c, int argc, char** argv);

void cmd_hold(Conn* c, int argc, char** argv);
void cmd_press(Conn* c, int argc, char** argv);
void cmd_stick(Conn* c, int argc, char** argv);
void cmd_detach(Conn* c, int argc, char** argv);

// install.c
void cmd_install(Conn* c, int argc, char** argv);      // INSTALL size [sd|nand], NSP follows
void cmd_installfile(Conn* c, int argc, char** argv);  // INSTALLFILE path [sd|nand]

// main.c
void cmd_usb(Conn* c, int argc, char** argv);  // USB on|off
