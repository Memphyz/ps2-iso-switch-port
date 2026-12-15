// NSP install, streamed: the PFS0 is read once, front to back, from the link
// (INSTALL) or from a file (INSTALLFILE). Nothing is staged on the SD card,
// so a NSP over FAT32's 4 GB installs too.
//
// For each NCA: a placeholder in ncm, written as the bytes arrive, its
// SHA-256 checked against the name (the content id is the hash's first 16
// bytes), then registered. Then the CNMT inside the meta NCA goes into the
// content meta database, the ticket (if any) into es, and the title into
// ns's application records. A NSP signed by you needs sigpatches to run.
#include "nxagent.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_FILES 64
#define MAX_METAS 8
#define MAX_RECORDS 16

typedef struct {
    Conn* c;     // link source, or
    FILE* f;     // file source
    u64 left;    // bytes of the NSP not read yet
    bool broken; // the source failed: stop, the link is gone
} Src;

static bool src_read(Src* s, void* buf, size_t n) {
    if (s->broken || n > s->left) return false;
    bool ok = s->c ? conn_recv_all(s->c, buf, n) : fread(buf, 1, n, s->f) == n;
    if (!ok) {
        s->broken = true;
        return false;
    }
    s->left -= n;
    return true;
}

static bool src_skip(Src* s, u64 n, u8* scratch, size_t cap) {
    while (n) {
        size_t take = n < cap ? (size_t)n : cap;
        if (!src_read(s, scratch, take)) return false;
        n -= take;
    }
    return true;
}

typedef struct {
    u64 offset;
    u64 size;
    const char* name;
} Entry;

typedef struct {
    NcmContentId id;
    u64 size;
} MetaNca;

// ns ContentStorageRecord.
typedef struct {
    NcmContentMetaKey key;
    u8 storage_id;
    u8 padding[7];
} StorageRecord;

typedef struct {
    NcmStorageId storage;
    NcmContentStorage cs;
    NcmContentMetaDatabase db;
    bool cs_open, db_open;
    NcmContentId written[MAX_FILES];
    int nwritten;
    MetaNca metas[MAX_METAS];
    int nmetas;
    u8* tik;
    size_t tik_size;
    u8* cert;
    size_t cert_size;
    Result rc;
    char err[256];
    Buf summary;
} Install;

static bool fail(Install* in, Result rc, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
static bool fail(Install* in, Result rc, const char* fmt, ...) {
    if (in->err[0]) return false;  // keep the first error
    in->rc = rc;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(in->err, sizeof(in->err), fmt, ap);
    va_end(ap);
    agent_log("install: %s (0x%x)", in->err, rc);
    return false;
}

static int hexval(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

// "<32 hex>.nca" or "<32 hex>.cnmt.nca" -> content id.
static bool name_to_id(const char* name, NcmContentId* id) {
    for (int i = 0; i < 16; i++) {
        int hi = hexval(name[2 * i]), lo = hexval(name[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        id->c[i] = (u8)(hi << 4 | lo);
    }
    return name[32] == '.';
}

static bool ends_with(const char* s, const char* suffix) {
    size_t a = strlen(s), b = strlen(suffix);
    return a >= b && strcasecmp(s + a - b, suffix) == 0;
}

// Streams one NCA into a placeholder and registers it.
static bool install_nca(Install* in, Src* src, const Entry* e, u8* chunk) {
    NcmContentId id;
    if (!name_to_id(e->name, &id)) {
        fail(in, 0, "%s: name is not a content id", e->name);
        src_skip(src, e->size, chunk, NXAGENT_IO_CHUNK);
        return false;
    }

    bool has = false;
    if (R_SUCCEEDED(ncmContentStorageHas(&in->cs, &has, &id)) && has)
        ncmContentStorageDelete(&in->cs, &id);  // reinstall: replace it

    NcmPlaceHolderId ph;
    Result rc = ncmContentStorageGeneratePlaceHolderId(&in->cs, &ph);
    if (R_SUCCEEDED(rc)) {
        ncmContentStorageDeletePlaceHolder(&in->cs, &ph);
        rc = ncmContentStorageCreatePlaceHolder(&in->cs, &id, &ph, (s64)e->size);
    }
    bool writing = R_SUCCEEDED(rc);
    if (!writing) fail(in, rc, "%s: create placeholder", e->name);

    Sha256Context sha;
    sha256ContextCreate(&sha);
    u64 off = 0;
    while (off < e->size) {
        size_t take = e->size - off < NXAGENT_IO_CHUNK ? (size_t)(e->size - off) : NXAGENT_IO_CHUNK;
        if (!src_read(src, chunk, take)) {
            if (writing) ncmContentStorageDeletePlaceHolder(&in->cs, &ph);
            return fail(in, 0, "%s: the NSP ended early", e->name);
        }
        if (writing) {
            sha256ContextUpdate(&sha, chunk, take);
            rc = ncmContentStorageWritePlaceHolder(&in->cs, &ph, off, chunk, take);
            if (R_FAILED(rc)) {
                fail(in, rc, "%s: write (storage full?)", e->name);
                ncmContentStorageDeletePlaceHolder(&in->cs, &ph);
                writing = false;  // keep reading: the stream must stay in step
            }
        }
        off += take;
    }
    if (!writing) return false;

    u8 hash[SHA256_HASH_SIZE];
    sha256ContextGetHash(&sha, hash);
    if (memcmp(hash, id.c, sizeof(id.c)) != 0) {
        ncmContentStorageDeletePlaceHolder(&in->cs, &ph);
        return fail(in, 0, "%s: SHA-256 does not match the name (corrupt transfer?)", e->name);
    }
    rc = ncmContentStorageRegister(&in->cs, &id, &ph);
    if (R_FAILED(rc)) {
        ncmContentStorageDeletePlaceHolder(&in->cs, &ph);
        return fail(in, rc, "%s: register", e->name);
    }
    if (in->nwritten < MAX_FILES) in->written[in->nwritten++] = id;
    if (ends_with(e->name, ".cnmt.nca") && in->nmetas < MAX_METAS) {
        in->metas[in->nmetas].id = id;
        in->metas[in->nmetas].size = e->size;
        in->nmetas++;
    }
    return true;
}

static bool read_small(Install* in, Src* src, const Entry* e, u8** out, size_t* out_size, u8* chunk) {
    u8* p = e->size <= 0x10000 ? malloc(e->size ? e->size : 1) : NULL;
    if (!p) {
        fail(in, 0, "%s: too big", e->name);
        src_skip(src, e->size, chunk, NXAGENT_IO_CHUNK);
        return false;
    }
    if (!src_read(src, p, e->size)) {
        free(p);
        return fail(in, 0, "%s: the NSP ended early", e->name);
    }
    free(*out);
    *out = p;
    *out_size = e->size;
    return true;
}

// Reads the .cnmt file out of an installed meta NCA.
static u8* read_cnmt(Install* in, const NcmContentId* id, size_t* out_size) {
    char path[FS_MAX_PATH] = {0};
    Result rc = ncmContentStorageGetPath(&in->cs, path, sizeof(path), id);
    if (R_FAILED(rc)) {
        fail(in, rc, "meta NCA path");
        return NULL;
    }
    FsFileSystem fs;
    rc = fsOpenFileSystemWithId(&fs, 0, FsFileSystemType_ContentMeta, path, FsContentAttributes_All);
    if (R_FAILED(rc)) {
        fail(in, rc, "open meta NCA (keys or sigpatches?)");
        return NULL;
    }
    u8* data = NULL;
    FsDir dir;
    rc = fsFsOpenDirectory(&fs, "/", FsDirOpenMode_ReadFiles, &dir);
    if (R_SUCCEEDED(rc)) {
        FsDirectoryEntry entry;
        s64 count = 0;
        while (R_SUCCEEDED(fsDirRead(&dir, &count, 1, &entry)) && count == 1) {
            if (!ends_with(entry.name, ".cnmt")) continue;
            char file_path[FS_MAX_PATH];
            snprintf(file_path, sizeof(file_path), "/%s", entry.name);
            FsFile file;
            if (R_SUCCEEDED(fsFsOpenFile(&fs, file_path, FsOpenMode_Read, &file))) {
                s64 size = 0;
                fsFileGetSize(&file, &size);
                data = malloc(size);
                u64 got = 0;
                if (data && R_SUCCEEDED(fsFileRead(&file, 0, data, size, FsReadOption_None, &got)) &&
                    got == (u64)size) {
                    *out_size = (size_t)size;
                } else {
                    free(data);
                    data = NULL;
                }
                fsFileClose(&file);
            }
            break;
        }
        fsDirClose(&dir);
    }
    fsFsClose(&fs);
    if (!data) fail(in, rc, "no .cnmt in the meta NCA");
    return data;
}

// ---- ns application records (no libnx wrappers) ----

// IApplicationManagerInterface, from ns:am2's getter on [3.0.0+]: the session
// libnx keeps under nsGetServiceSession_ApplicationManagerInterface is only
// opened before 3.0.0 (on 22.1.0 it gives 0xE401, invalid handle).
static Service* appman(void) {
    static Service srv;
    static bool open;
    if (!open && R_SUCCEEDED(nsGetApplicationManagerInterface(&srv))) open = true;
    return &srv;
}

static Result ns_list_records(u64 app_id, StorageRecord* out, s32 cap, s32* count) {
    const struct {
        u64 offset;
        u64 app_id;
    } in = {0, app_id};
    return serviceDispatchInOut(appman(), 17, in, *count,
                                .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out},
                                .buffers = {{out, cap * sizeof(StorageRecord)}});
}

static Result ns_delete_record(u64 app_id) {
    return serviceDispatchIn(appman(), 27, app_id);
}

static Result ns_push_record(u64 app_id, const StorageRecord* recs, s32 count) {
    const struct {
        u8 last_event;  // 3: installed
        u8 padding[7];
        u64 app_id;
    } in = {3, {0}, app_id};
    return serviceDispatchIn(appman(), 16, in,
                             .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In},
                             .buffers = {{recs, count * sizeof(StorageRecord)}});
}

static void ns_invalidate_control(u64 app_id) {
    serviceDispatchIn(appman(), 404, app_id);
}

static Result es_import_ticket(const void* tik, size_t tik_size, const void* cert, size_t cert_size) {
    Service es;
    Result rc = smGetService(&es, "es");
    if (R_FAILED(rc)) return rc;
    rc = serviceDispatch(&es, 1,
                         .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In,
                                          SfBufferAttr_HipcMapAlias | SfBufferAttr_In},
                         .buffers = {{tik, tik_size}, {cert, cert_size}});
    serviceClose(&es);
    return rc;
}

// Puts the title on the HOME menu: the new key replaces any of the same id
// in the title's record; base, update and add-ons stay side by side.
static bool push_record(Install* in, u64 app_id, const NcmContentMetaKey* key) {
    StorageRecord recs[MAX_RECORDS];
    s32 count = 0;
    if (R_FAILED(ns_list_records(app_id, recs, MAX_RECORDS - 1, &count))) count = 0;
    s32 kept = 0;
    for (s32 i = 0; i < count; i++)
        if (recs[i].key.id != key->id) recs[kept++] = recs[i];
    memset(&recs[kept], 0, sizeof(recs[kept]));
    recs[kept].key = *key;
    recs[kept].storage_id = (u8)in->storage;
    kept++;
    if (count > 0) ns_delete_record(app_id);
    Result rc = ns_push_record(app_id, recs, kept);
    if (R_FAILED(rc)) return fail(in, rc, "push application record");
    ns_invalidate_control(app_id);
    return true;
}

// Older versions of the same id: drop their meta key and the contents the
// new install does not share.
static void remove_older(Install* in, const NcmContentMetaKey* key) {
    NcmContentMetaKey old;
    if (R_FAILED(ncmContentMetaDatabaseGetLatestContentMetaKey(&in->db, &old, key->id))) return;
    // The same version too: its contents not rewritten by this install would stay on the SD with no owner.
    if (old.type != key->type) return;
    NcmContentInfo infos[32];
    s32 n = 0;
    if (R_SUCCEEDED(ncmContentMetaDatabaseListContentInfo(&in->db, &n, infos, 32, &old, 0))) {
        for (s32 i = 0; i < n; i++) {
            bool shared = false;
            for (int j = 0; j < in->nwritten; j++)
                if (!memcmp(infos[i].content_id.c, in->written[j].c, 16)) shared = true;
            if (!shared) ncmContentStorageDelete(&in->cs, &infos[i].content_id);
        }
    }
    ncmContentMetaDatabaseRemove(&in->db, &old);
}

// CNMT -> content meta database -> application record.
static bool install_meta(Install* in, const MetaNca* meta) {
    size_t size = 0;
    u8* cnmt = read_cnmt(in, &meta->id, &size);
    if (!cnmt) return false;
    bool ok = false;
    u8* out = NULL;
    if (size < 0x20) {
        fail(in, 0, "cnmt too small");
        goto done;
    }
    NcmContentMetaKey key = {0};
    memcpy(&key.id, cnmt + 0x00, 8);
    memcpy(&key.version, cnmt + 0x08, 4);
    key.type = cnmt[0x0C];
    key.install_type = NcmContentInstallType_Full;
    u16 ext_size, content_count, meta_count;
    memcpy(&ext_size, cnmt + 0x0E, 2);
    memcpy(&content_count, cnmt + 0x10, 2);
    memcpy(&meta_count, cnmt + 0x12, 2);
    u8 attributes = cnmt[0x14];

    size_t ext_off = 0x20;
    size_t infos_off = ext_off + ext_size;
    size_t metas_off = infos_off + (size_t)content_count * sizeof(NcmPackagedContentInfo);
    size_t extra_off = metas_off + (size_t)meta_count * sizeof(NcmContentMetaInfo);
    u32 extra_size = 0;
    if (key.type == NcmContentMetaType_Patch && ext_size >= sizeof(NcmPatchMetaExtendedHeader))
        memcpy(&extra_size, cnmt + ext_off + 12, 4);
    if (extra_off + extra_size > size) {
        fail(in, 0, "cnmt is truncated");
        goto done;
    }

    u64 app_id = key.id;
    if ((key.type == NcmContentMetaType_Patch || key.type == NcmContentMetaType_AddOnContent) &&
        ext_size >= 8)
        memcpy(&app_id, cnmt + ext_off, 8);

    // Header, extended header, content infos (the meta NCA itself first,
    // delta fragments left out), meta infos, then a patch's extended data.
    size_t out_cap = sizeof(NcmContentMetaHeader) + ext_size +
                     (content_count + 1) * sizeof(NcmContentInfo) +
                     meta_count * sizeof(NcmContentMetaInfo) + extra_size;
    out = calloc(1, out_cap);
    if (!out) {
        fail(in, 0, "out of memory");
        goto done;
    }
    size_t pos = sizeof(NcmContentMetaHeader);
    memcpy(out + pos, cnmt + ext_off, ext_size);
    pos += ext_size;

    NcmContentInfo self = {0};
    self.content_id = meta->id;
    ncmU64ToContentInfoSize(meta->size, &self);
    self.content_type = NcmContentType_Meta;
    memcpy(out + pos, &self, sizeof(self));
    pos += sizeof(self);
    u16 written = 1;
    for (u16 i = 0; i < content_count; i++) {
        NcmPackagedContentInfo pkg;
        memcpy(&pkg, cnmt + infos_off + i * sizeof(pkg), sizeof(pkg));
        if (pkg.info.content_type == NcmContentType_DeltaFragment) continue;
        memcpy(out + pos, &pkg.info, sizeof(pkg.info));
        pos += sizeof(pkg.info);
        written++;
    }
    memcpy(out + pos, cnmt + metas_off, meta_count * sizeof(NcmContentMetaInfo));
    pos += meta_count * sizeof(NcmContentMetaInfo);
    memcpy(out + pos, cnmt + extra_off, extra_size);
    pos += extra_size;

    NcmContentMetaHeader header = {
        .extended_header_size = ext_size,
        .content_count = written,
        .content_meta_count = meta_count,
        .attributes = attributes,
        .storage_id = 0,
    };
    memcpy(out, &header, sizeof(header));

    remove_older(in, &key);
    Result rc = ncmContentMetaDatabaseSet(&in->db, &key, out, pos);
    if (R_FAILED(rc)) {
        fail(in, rc, "content meta database set");
        goto done;
    }
    rc = ncmContentMetaDatabaseCommit(&in->db);
    if (R_FAILED(rc)) {
        fail(in, rc, "content meta database commit");
        goto done;
    }
    if (!push_record(in, app_id, &key)) goto done;
    static const char* kTypes[] = {"application", "patch", "addon", "delta", "datapatch"};
    const char* type = key.type >= 0x80 && key.type <= 0x84 ? kTypes[key.type - 0x80] : "other";
    buf_printf(&in->summary, "%016llX\t%u\t%s\t%u\n", (unsigned long long)key.id, key.version, type,
               written);
    ok = true;
done:
    free(out);
    free(cnmt);
    return ok;
}

static bool g_ns, g_ncm;
static Result open_ns(void) { return nsInitialize(); }
static Result open_ncm(void) { return ncmInitialize(); }

static void run_install(Conn* c, Src* src, const char* storage_arg) {
    Install in = {0};
    in.storage = NcmStorageId_SdCard;
    if (storage_arg && strcasecmp(storage_arg, "nand") == 0) in.storage = NcmStorageId_BuiltInUser;

    u8* chunk = malloc(NXAGENT_IO_CHUNK);
    u8* header = NULL;
    Entry entries[MAX_FILES];
    u32 nfiles = 0;

    if (!chunk) {
        fail(&in, 0, "out of memory");
        goto finish;
    }
    Result rc;
    if (!g_ncm) {
        rc = open_ncm();
        if (R_FAILED(rc)) {
            fail(&in, rc, "could not open ncm");
            goto finish;
        }
        g_ncm = true;
    }
    if (!g_ns) {
        rc = open_ns();
        if (R_FAILED(rc)) {
            fail(&in, rc, "could not open ns");
            goto finish;
        }
        g_ns = true;
    }
    rc = ncmOpenContentStorage(&in.cs, in.storage);
    if (R_FAILED(rc)) {
        fail(&in, rc, "open content storage");
        goto finish;
    }
    in.cs_open = true;
    rc = ncmOpenContentMetaDatabase(&in.db, in.storage);
    if (R_FAILED(rc)) {
        fail(&in, rc, "open content meta database");
        goto finish;
    }
    in.db_open = true;

    // PFS0: magic, file count, string table size, then 0x18-byte entries.
    u8 head[0x10];
    if (!src_read(src, head, sizeof(head))) {
        fail(&in, 0, "the NSP ended early");
        goto finish;
    }
    u32 strtab_size;
    memcpy(&nfiles, head + 4, 4);
    memcpy(&strtab_size, head + 8, 4);
    if (memcmp(head, "PFS0", 4) != 0 || nfiles == 0 || nfiles > MAX_FILES || strtab_size > 0x8000) {
        nfiles = 0;
        fail(&in, 0, "not a NSP (PFS0)");
        goto finish;
    }
    size_t table = nfiles * 0x18 + strtab_size;
    header = malloc(table + 1);
    if (!header || !src_read(src, header, table)) {
        nfiles = 0;
        fail(&in, 0, "the NSP ended early");
        goto finish;
    }
    header[table] = '\0';
    const char* strtab = (const char*)header + nfiles * 0x18;
    for (u32 i = 0; i < nfiles; i++) {
        const u8* raw = header + i * 0x18;
        u32 name_off;
        memcpy(&entries[i].offset, raw, 8);
        memcpy(&entries[i].size, raw + 8, 8);
        memcpy(&name_off, raw + 16, 4);
        entries[i].name = name_off < strtab_size ? strtab + name_off : "";
    }
    // In data order (they almost always are).
    for (u32 i = 1; i < nfiles; i++) {
        Entry e = entries[i];
        u32 j = i;
        while (j > 0 && entries[j - 1].offset > e.offset) {
            entries[j] = entries[j - 1];
            j--;
        }
        entries[j] = e;
    }

    u64 pos = 0;
    for (u32 i = 0; i < nfiles && !src->broken; i++) {
        const Entry* e = &entries[i];
        if (e->offset < pos) {
            fail(&in, 0, "%s overlaps the previous file", e->name);
            break;
        }
        if (!src_skip(src, e->offset - pos, chunk, NXAGENT_IO_CHUNK)) break;
        pos = e->offset;
        bool ok;
        if (ends_with(e->name, ".ncz")) {
            fail(&in, 0, "%s: NCZ (compressed) is not supported", e->name);
            ok = src_skip(src, e->size, chunk, NXAGENT_IO_CHUNK);
        } else if (ends_with(e->name, ".nca")) {
            if (in.err[0])  // an earlier file failed: just keep the stream in step
                ok = src_skip(src, e->size, chunk, NXAGENT_IO_CHUNK);
            else
                ok = install_nca(&in, src, e, chunk) || !src->broken;
        } else if (ends_with(e->name, ".tik")) {
            ok = read_small(&in, src, e, &in.tik, &in.tik_size, chunk) || !src->broken;
        } else if (ends_with(e->name, ".cert")) {
            ok = read_small(&in, src, e, &in.cert, &in.cert_size, chunk) || !src->broken;
        } else {
            ok = src_skip(src, e->size, chunk, NXAGENT_IO_CHUNK);
        }
        if (!ok) break;
        pos += e->size;
    }

    if (!in.err[0] && in.tik && in.cert) {
        rc = es_import_ticket(in.tik, in.tik_size, in.cert, in.cert_size);
        if (R_FAILED(rc)) fail(&in, rc, "import ticket");
    }
    if (!in.err[0] && in.nmetas == 0) fail(&in, 0, "no .cnmt.nca in the NSP");
    for (int i = 0; i < in.nmetas && !in.err[0]; i++) install_meta(&in, &in.metas[i]);

finish:
    // A NSP from the link is read to its end whatever happened, so the next
    // command lines up.
    if (src->c && !src->broken && src->left) conn_skip(src->c, src->left);
    if (in.err[0]) {
        // Undo what this install registered but never recorded.
        if (in.cs_open && in.summary.size == 0)
            for (int i = 0; i < in.nwritten; i++) ncmContentStorageDelete(&in.cs, &in.written[i]);
        if (!src->broken) reply_err(c, in.rc, "%s", in.err);
        buf_free(&in.summary);
    } else {
        agent_log("install ok");
        reply_buf(c, &in.summary);
    }
    if (in.db_open) ncmContentMetaDatabaseClose(&in.db);
    if (in.cs_open) ncmContentStorageClose(&in.cs);
    free(in.tik);
    free(in.cert);
    free(header);
    free(chunk);
}

// INSTALL size [sd|nand], then the NSP's bytes.
void cmd_install(Conn* c, int argc, char** argv) {
    Src src = {.c = c, .left = strtoull(argv[1], NULL, 0)};
    agent_log("install %llu bytes from %s", (unsigned long long)src.left, c->peer);
    run_install(c, &src, argc > 2 ? argv[2] : NULL);
}

// INSTALLFILE path [sd|nand]: a NSP already on the SD card.
void cmd_installfile(Conn* c, int argc, char** argv) {
    FILE* f = fopen(argv[1], "rb");
    if (!f) {
        reply_err(c, 0, "open %s", argv[1]);
        return;
    }
    fseeko(f, 0, SEEK_END);
    Src src = {.f = f, .left = (u64)ftello(f)};
    fseeko(f, 0, SEEK_SET);
    agent_log("install %s", argv[1]);
    run_install(c, &src, argc > 2 ? argv[2] : NULL);
    fclose(f);
}
