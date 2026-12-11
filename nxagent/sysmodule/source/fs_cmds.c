// File commands. Paths carry their device: sdmc:/..., or a BIS partition
// mounted with MOUNT (user:/, system:/, safe:/, prodinfof:/).
#include "nxagent.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static Result errno_result(void) {
    return MAKERESULT(Module_Libnx, 1000 + (errno & 0x1FF));
}

// Splits "dev:/a/b" into the device's FsFileSystem and "/a/b".
static FsFileSystem* device_fs(const char* path, const char** rest) {
    const char* colon = strchr(path, ':');
    if (!colon || colon == path || colon - path > 31) return NULL;
    char dev[32];
    memcpy(dev, path, colon - path);
    dev[colon - path] = '\0';
    *rest = colon + 1;
    return fsdevGetDeviceFileSystem(dev);
}

void cmd_ls(int fd, int argc, char** argv) {
    (void)argc;
    DIR* d = opendir(argv[1]);
    if (!d) {
        reply_err(fd, errno_result(), "opendir %s: %s", argv[1], strerror(errno));
        return;
    }
    Buf b = {0};
    char full[FS_MAX_PATH * 2];
    struct dirent* e;
    size_t base = strlen(argv[1]);
    bool slash = base && argv[1][base - 1] == '/';
    while ((e = readdir(d))) {
        snprintf(full, sizeof(full), "%s%s%s", argv[1], slash ? "" : "/", e->d_name);
        if (e->d_type == DT_DIR) {
            buf_printf(&b, "d\t0\t%s\n", e->d_name);
        } else {
            struct stat st;
            long long size = stat(full, &st) == 0 ? (long long)st.st_size : -1;
            buf_printf(&b, "f\t%lld\t%s\n", size, e->d_name);
        }
    }
    closedir(d);
    reply_buf(fd, &b);
}

void cmd_stat(int fd, int argc, char** argv) {
    (void)argc;
    struct stat st;
    if (stat(argv[1], &st) != 0) {
        reply_err(fd, errno_result(), "stat %s: %s", argv[1], strerror(errno));
        return;
    }
    if (S_ISDIR(st.st_mode))
        reply_text(fd, "d\t0");
    else
        reply_text(fd, "f\t%lld", (long long)st.st_size);
}

// GET path [offset [length]]: offset past the end gives an empty reply, so
// a client can poll a growing log.
void cmd_get(int fd, int argc, char** argv) {
    FILE* f = fopen(argv[1], "rb");
    if (!f) {
        reply_err(fd, errno_result(), "open %s: %s", argv[1], strerror(errno));
        return;
    }
    struct stat st;
    if (fstat(fileno(f), &st) != 0) {
        fclose(f);
        reply_err(fd, errno_result(), "stat %s", argv[1]);
        return;
    }
    u64 size = (u64)st.st_size;
    u64 off = argc > 2 ? strtoull(argv[2], NULL, 0) : 0;
    if (off > size) off = size;
    u64 len = size - off;
    if (argc > 3) {
        u64 want = strtoull(argv[3], NULL, 0);
        if (want < len) len = want;
    }
    if (off && fseeko(f, (off_t)off, SEEK_SET) != 0) {
        fclose(f);
        reply_err(fd, errno_result(), "seek %s", argv[1]);
        return;
    }
    void* chunk = malloc(NXAGENT_IO_CHUNK);
    if (!chunk) {
        fclose(f);
        reply_err(fd, 0, "out of memory");
        return;
    }
    // From here the header is out: a short read pads with zeros so the
    // stream stays in sync, and the client sees a size mismatch in content.
    if (reply_header(fd, len)) {
        while (len) {
            size_t want = len < NXAGENT_IO_CHUNK ? (size_t)len : NXAGENT_IO_CHUNK;
            size_t got = fread(chunk, 1, want, f);
            if (got < want) memset((u8*)chunk + got, 0, want - got);
            if (!net_send_all(fd, chunk, want)) break;
            len -= want;
        }
    }
    free(chunk);
    fclose(f);
}

static int mkdir_p(const char* path) {
    char tmp[FS_MAX_PATH * 2];
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t n = strlen(tmp);
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = '\0';
    char* start = strchr(tmp, ':');
    start = start ? start + 2 : tmp + 1;
    for (char* p = start; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0777);
            *p = '/';
        }
    }
    if (mkdir(tmp, 0777) != 0 && errno != EEXIST) return -1;
    return 0;
}

// PUT path size, then size raw bytes. Written to path.nxpart and renamed on
// success; the parent folders are created. The payload is always drained.
void cmd_put(int fd, int argc, char** argv) {
    (void)argc;
    u64 size = strtoull(argv[2], NULL, 0);
    char part[FS_MAX_PATH * 2];
    snprintf(part, sizeof(part), "%s.nxpart", argv[1]);

    char parent[FS_MAX_PATH * 2];
    snprintf(parent, sizeof(parent), "%s", argv[1]);
    char* slash = strrchr(parent, '/');
    if (slash && slash > strchr(parent, ':') + 1) {
        *slash = '\0';
        mkdir_p(parent);
    }

    FILE* f = fopen(part, "wb");
    int open_errno = errno;
    void* chunk = malloc(NXAGENT_IO_CHUNK);
    bool write_ok = f && chunk;
    u64 left = size;
    bool link_ok = true;
    while (left) {
        size_t want = left < NXAGENT_IO_CHUNK ? (size_t)left : NXAGENT_IO_CHUNK;
        u8 small[512];
        void* dst = chunk ? chunk : small;
        if (!chunk && want > sizeof(small)) want = sizeof(small);
        if (!net_recv_all(fd, dst, want)) {
            link_ok = false;
            break;
        }
        if (write_ok && fwrite(dst, 1, want, f) != want) write_ok = false;
        left -= want;
    }
    free(chunk);
    if (f) fclose(f);
    if (!link_ok) {
        remove(part);
        return;  // the peer is gone: nobody to answer
    }
    if (!f) {
        reply_err(fd, MAKERESULT(Module_Libnx, 1000 + open_errno), "open %s: %s", part,
                  strerror(open_errno));
        return;
    }
    if (!write_ok) {
        remove(part);
        reply_err(fd, 0, "write %s failed (card full?)", part);
        return;
    }
    remove(argv[1]);
    if (rename(part, argv[1]) != 0) {
        reply_err(fd, errno_result(), "rename to %s: %s", argv[1], strerror(errno));
        return;
    }
    reply_text(fd, "%llu", (unsigned long long)size);
}

void cmd_rm(int fd, int argc, char** argv) {
    (void)argc;
    struct stat st;
    if (stat(argv[1], &st) != 0) {
        reply_err(fd, errno_result(), "stat %s: %s", argv[1], strerror(errno));
        return;
    }
    if (!S_ISDIR(st.st_mode)) {
        if (remove(argv[1]) != 0)
            reply_err(fd, errno_result(), "remove %s: %s", argv[1], strerror(errno));
        else
            reply_ok(fd, NULL, 0);
        return;
    }
    const char* rest;
    FsFileSystem* fs = device_fs(argv[1], &rest);
    if (!fs) {
        reply_err(fd, 0, "no device in %s", argv[1]);
        return;
    }
    char path[FS_MAX_PATH] = {0};
    snprintf(path, sizeof(path), "%s", rest);
    Result rc = fsFsDeleteDirectoryRecursively(fs, path);
    if (R_FAILED(rc))
        reply_err(fd, rc, "delete %s", argv[1]);
    else
        reply_ok(fd, NULL, 0);
}

void cmd_mkdir(int fd, int argc, char** argv) {
    (void)argc;
    if (mkdir_p(argv[1]) != 0)
        reply_err(fd, errno_result(), "mkdir %s: %s", argv[1], strerror(errno));
    else
        reply_ok(fd, NULL, 0);
}

void cmd_mv(int fd, int argc, char** argv) {
    (void)argc;
    if (rename(argv[1], argv[2]) != 0)
        reply_err(fd, errno_result(), "rename %s: %s", argv[1], strerror(errno));
    else
        reply_ok(fd, NULL, 0);
}

// DF device: free and total bytes.
void cmd_df(int fd, int argc, char** argv) {
    (void)argc;
    char dev[40];
    snprintf(dev, sizeof(dev), "%s", argv[1]);
    char* colon = strchr(dev, ':');
    if (colon) *colon = '\0';
    FsFileSystem* fs = fsdevGetDeviceFileSystem(dev);
    if (!fs) {
        reply_err(fd, 0, "no device %s", dev);
        return;
    }
    s64 free_bytes = 0, total = 0;
    fsFsGetFreeSpace(fs, "/", &free_bytes);
    fsFsGetTotalSpace(fs, "/", &total);
    reply_text(fd, "%lld\t%lld", (long long)free_bytes, (long long)total);
}

typedef struct {
    const char* name;
    FsBisPartitionId id;
} BisMount;

static const BisMount kBisMounts[] = {
    {"user", FsBisPartitionId_User},
    {"system", FsBisPartitionId_System},
    {"safe", FsBisPartitionId_SafeMode},
    {"prodinfof", FsBisPartitionId_CalibrationFile},
};

// MOUNT user|system|safe|prodinfof: the NAND partition as name:/.
// Writes go to the real NAND (or the emuMMC, when booted from it).
void cmd_mount(int fd, int argc, char** argv) {
    (void)argc;
    for (size_t i = 0; i < sizeof(kBisMounts) / sizeof(kBisMounts[0]); i++) {
        if (strcmp(argv[1], kBisMounts[i].name) != 0) continue;
        if (fsdevGetDeviceFileSystem(argv[1])) {
            reply_ok(fd, NULL, 0);
            return;
        }
        FsFileSystem fs;
        Result rc = fsOpenBisFileSystem(&fs, kBisMounts[i].id, "");
        if (R_FAILED(rc)) {
            reply_err(fd, rc, "open BIS %s", argv[1]);
            return;
        }
        if (fsdevMountDevice(kBisMounts[i].name, fs) < 0) {
            reply_err(fd, 0, "mount %s failed", argv[1]);
            return;
        }
        reply_ok(fd, NULL, 0);
        return;
    }
    reply_err(fd, 0, "unknown partition %s (user, system, safe, prodinfof)", argv[1]);
}

void cmd_umount(int fd, int argc, char** argv) {
    (void)argc;
    if (strcmp(argv[1], "sdmc") == 0) {
        reply_err(fd, 0, "sdmc stays mounted");
        return;
    }
    if (fsdevUnmountDevice(argv[1]) != 0)
        reply_err(fd, 0, "%s is not mounted", argv[1]);
    else
        reply_ok(fd, NULL, 0);
}
