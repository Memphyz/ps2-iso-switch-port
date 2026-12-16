/* nsp.c -- what an installed title lacks next to an NRO
 *
 * - The process handle: hbloader hands it to an NRO; here the process sends it
 *   to itself through a session, as hbloader does.
 * - The working folder: sdmc:/switch/bully (saves, config.txt, logs, caches).
 * - The game's files: read from the romfs when they are there, else from the SD.
 *
 * Linked with --wrap=envGetOwnProcessHandle, fopen, fopen64, opendir, stat.
 */
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>
#include <unistd.h>

#include "nsp.h"

#define DATA_DIR "sdmc:/switch/bully"

static bool s_romfs;
static Handle s_process = INVALID_HANDLE;

Result nsp_rc[4];

static void receive_handle(void *session)
{
  // The server side of one request; the handle arrives as a copied handle.
  u32 *base = armGetTls();
  s32 index = 0;
  Handle server = (Handle)(uintptr_t)session;
  base[0] = base[1] = 0;
  if (R_SUCCEEDED(svcReplyAndReceive(&index, &server, 1, INVALID_HANDLE, UINT64_MAX)))
  {
    HipcParsedRequest r = hipcParseRequest(base);
    if (r.meta.num_copy_handles == 1)
      s_process = r.data.copy_handles[0];
  }
  svcCloseHandle(server);
}

Handle __real_envGetOwnProcessHandle(void);
Handle __wrap_envGetOwnProcessHandle(void)
{
  const Handle given = __real_envGetOwnProcessHandle();
  if (given != INVALID_HANDLE)
    return given;
  if (s_process != INVALID_HANDLE)
    return s_process;
  // Atmosphere's kernel gives it directly (InfoType_MesosphereCurrentProcess)
  u64 own = 0;
  nsp_rc[0] = svcGetInfo(&own, 65001, INVALID_HANDLE, 0);
  if (R_SUCCEEDED(nsp_rc[0]) && own)
    return s_process = (Handle)own;
  Handle server, client;
  nsp_rc[1] = svcCreateSession(&server, &client, 0, 0);
  if (R_FAILED(nsp_rc[1]))
    return INVALID_HANDLE;
  Thread t;
  nsp_rc[2] = threadCreate(&t, receive_handle, (void *)(uintptr_t)server, NULL, 0x4000, 0x2C, -2);
  if (R_SUCCEEDED(nsp_rc[2]))
  {
    if (R_SUCCEEDED(threadStart(&t)))
    {
      hipcMakeRequestInline(armGetTls(), .num_copy_handles = 1).copy_handles[0] = CUR_PROCESS_HANDLE;
      nsp_rc[3] = svcSendSyncRequest(client); // fails once the server closes: expected
      threadWaitForExit(&t);
    }
    threadClose(&t);
  }
  svcCloseHandle(client);
  return s_process;
}

static const char *game_file(const char *path, char *buf, size_t size)
{
  if (!s_romfs || !path)
    return NULL;
  while (path[0] == '.' && path[1] == '/')
    path += 2;
  if (strcmp(path, "assets") && strncmp(path, "assets/", 7) && strcmp(path, "libBully.so") && strcmp(path, "libc++_shared.so"))
    return NULL;
  snprintf(buf, size, "romfs:/%s", path);
  return buf;
}

FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
  char buf[512];
  const char *in = mode && mode[0] == 'r' && !strchr(mode, '+') ? game_file(path, buf, sizeof(buf)) : NULL;
  FILE *f = in ? __real_fopen(in, mode) : NULL;
  return f ? f : __real_fopen(path, mode);
}
FILE *__wrap_fopen64(const char *path, const char *mode) { return __wrap_fopen(path, mode); }

DIR *__real_opendir(const char *path);
DIR *__wrap_opendir(const char *path)
{
  char buf[512];
  const char *in = game_file(path, buf, sizeof(buf));
  DIR *d = in ? __real_opendir(in) : NULL;
  return d ? d : __real_opendir(path);
}

int __real_stat(const char *path, struct stat *st);
int __wrap_stat(const char *path, struct stat *st)
{
  char buf[512];
  const char *in = game_file(path, buf, sizeof(buf));
  return in && __real_stat(in, st) == 0 ? 0 : __real_stat(path, st);
}

int nsp_has_romfs(void) { return s_romfs; }

void nsp_init(void)
{
  if (!envIsNso())
    return;
  struct stat st;
  s_romfs = R_SUCCEEDED(romfsInit()) && __real_stat("romfs:/assets/data_0.zip", &st) == 0;
  mkdir("sdmc:/switch", 0777);
  mkdir(DATA_DIR, 0777);
  chdir(DATA_DIR);
}
