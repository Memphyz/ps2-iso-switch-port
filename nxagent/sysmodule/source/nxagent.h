// nxagent: a background sysmodule that lets a PC drive the console over TCP.
// One text request line per command, binary-safe replies (see docs/guia/12-agente.md).
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <switch.h>

#define NXAGENT_VERSION "0.2.0"
#define NXAGENT_PORT 6200
#define NXAGENT_PROGRAM_ID 0x4200000000004E58ULL
#define NXAGENT_LOG_PATH "sdmc:/config/nxagent/agent.log"

// Chunk size of file transfers.
#define NXAGENT_IO_CHUNK 0x40000

// Growable byte buffer for text replies.
typedef struct {
    char* data;
    size_t size;
    size_t cap;
} Buf;

void buf_printf(Buf* b, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
void buf_free(Buf* b);

bool net_send_all(int fd, const void* p, size_t n);
bool net_recv_all(int fd, void* p, size_t n);

// Replies: "OK <n>\n" + n bytes, or "ERR <result> <message>\n".
bool reply_header(int fd, u64 n);
void reply_ok(int fd, const void* data, size_t n);
void reply_text(int fd, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
void reply_buf(int fd, Buf* b);
void reply_err(int fd, Result rc, const char* fmt, ...) __attribute__((format(printf, 3, 4)));

void agent_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// Services that are opened on first use and kept open.
bool svc_ensure(int fd, const char* name, Result (*init)(void), bool* ready);

// Command handlers: argv[0] is the command.
typedef void (*Handler)(int fd, int argc, char** argv);

void cmd_ls(int fd, int argc, char** argv);
void cmd_stat(int fd, int argc, char** argv);
void cmd_get(int fd, int argc, char** argv);
void cmd_put(int fd, int argc, char** argv);
void cmd_rm(int fd, int argc, char** argv);
void cmd_mkdir(int fd, int argc, char** argv);
void cmd_mv(int fd, int argc, char** argv);
void cmd_df(int fd, int argc, char** argv);
void cmd_mount(int fd, int argc, char** argv);
void cmd_umount(int fd, int argc, char** argv);

void cmd_info(int fd, int argc, char** argv);
void cmd_ps(int fd, int argc, char** argv);
void cmd_app(int fd, int argc, char** argv);
void cmd_killapp(int fd, int argc, char** argv);
void cmd_kill(int fd, int argc, char** argv);
void cmd_apps(int fd, int argc, char** argv);
void cmd_uninstall(int fd, int argc, char** argv);
void cmd_shot(int fd, int argc, char** argv);
void cmd_reboot(int fd, int argc, char** argv);
void cmd_shutdown(int fd, int argc, char** argv);

void cmd_hold(int fd, int argc, char** argv);
void cmd_press(int fd, int argc, char** argv);
void cmd_stick(int fd, int argc, char** argv);
void cmd_detach(int fd, int argc, char** argv);
