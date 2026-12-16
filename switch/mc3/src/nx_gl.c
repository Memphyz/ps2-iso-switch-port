/* The renderer's and the game's threads on the Switch.
 *
 * The driver's thread (Mesa's glthread): nv2a_gl's thread was the limit in
 * races, at 97% of a core, and half of that is Mesa and nouveau, spread over
 * dozens of small functions. Mesa can queue the GL calls for a second thread
 * that runs the driver. Its EGL for the Switch never turns that on, so it is
 * done here, right after nv2a_gl loads the entry points.
 *
 * The game's thread: with that out of the way it is the limit. It takes the
 * guest lock by priority (RECOMP_GIL_EAGER) and runs one step above the other
 * threads, so it does not wait for the end of their 10 ms slices. The lock
 * itself is in patches/guest-lock.patch.
 *
 * Put in place by the linker's --wrap (cmake/extra.cmake).
 *
 *   MC3_GL_DRIVER_THREAD=0  the driver on nv2a_gl's thread, as upstream
 *   MC3_GL_DRIVER_RING=0    Mesa's own queue between the two threads
 *   MC3_GL_ASYNC_TEXTURES=0 textures uploaded by the GL thread, as Mesa does
 *   MC3_GAME_PRIO=59        the game's thread at the priority of the others
 *   MC3_GL_SAMPLE=1  where the GL thread (=2: the game's, =3: the driver's) is, every ms, to
 *                    glprof-<n>.txt each 30 s ("count pc lr callers",
 *                    offsets into the program: tools/glprof.py)
 */
#include <EGL/egl.h>
#include <arm_neon.h>
#include <malloc.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <threads.h>

#include "gl_api.h"
#include "nx_gil.h"

#define TURN_NS 30000000000ull /* a file of samples */

static Handle s_gl_thread;

/* --- the sampler ---------------------------------------------------------- */

#define SLOTS 65536u
#define FRAMES 8 /* callers kept */
static struct {
    uint32_t pc, lr, n, up[FRAMES];
} s_hits[SLOTS];
static Thread s_sampler;

static Handle s_sampled, s_game_thread;

/* The game's main thread says so here as it starts, before the renderer. */
void __real_xbox_gil_mark_main(void);
void __wrap_xbox_gil_mark_main(void);
void __wrap_xbox_gil_mark_main(void)
{
    const char *setting = getenv("MC3_GAME_PRIO");
    int priority = setting ? atoi(setting) : 58;
    s_game_thread = threadGetCurHandle();
    Result rc = svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)priority);
    fprintf(stderr, "[gl] game thread at priority %d: 0x%x\n", priority, rc);
    __real_xbox_gil_mark_main();
}

static void sample_thread(void *arg)
{
    MemoryInfo text;
    u32 page;
    (void)arg;
    svcQueryMemory(&text, &page, (u64)&sample_thread);
    for (int window = 0;; ++window) {
        u64 end = armTicksToNs(armGetSystemTick()) + TURN_NS;
        memset(s_hits, 0, sizeof s_hits);
        while (armTicksToNs(armGetSystemTick()) < end) {
            ThreadContext ctx;
            svcSleepThread(1000000);
            if (!s_sampled || R_FAILED(svcSetThreadActivity(s_sampled, ThreadActivity_Paused)))
                continue;
            Result rc = svcGetThreadContext3(&ctx, s_sampled);
            uint32_t up[FRAMES] = {0};
            if (R_SUCCEEDED(rc)) {
                const u64 *fp = (const u64 *)ctx.fp;
                for (int i = 0; i < FRAMES && fp && !((u64)fp & 7); ++i, fp = (const u64 *)fp[0]) {
                    MemoryInfo at;
                    u32 unused;
                    svcQueryMemory(&at, &unused, (u64)fp);
                    if (!(at.perm & Perm_R) || fp[1] - text.addr >= text.size)
                        break;
                    up[i] = (uint32_t)(fp[1] - text.addr);
                }
            }
            svcSetThreadActivity(s_sampled, ThreadActivity_Runnable);
            if (R_FAILED(rc))
                continue;
            uint32_t pc = ctx.pc.x - text.addr < text.size ? (uint32_t)(ctx.pc.x - text.addr) : ~0u;
            uint32_t lr = ctx.lr - text.addr < text.size ? (uint32_t)(ctx.lr - text.addr) : ~0u;
            uint32_t h = (pc * 2654435761u ^ lr * 40503u ^ up[1] * 97u ^ up[2] * 31u ^ up[3] ^ up[5] * 7u) % SLOTS;
            for (uint32_t i = 0; i < 64; ++i, h = (h + 1) % SLOTS)
                if (!s_hits[h].n || (s_hits[h].pc == pc && s_hits[h].lr == lr && !memcmp(s_hits[h].up, up, sizeof up))) {
                    s_hits[h].pc = pc;
                    s_hits[h].lr = lr;
                    memcpy(s_hits[h].up, up, sizeof up);
                    s_hits[h].n++;
                    break;
                }
        }
        char path[96];
        snprintf(path, sizeof path, "sdmc:/switch/" MC3_SD_DIR "/glprof-%d.txt", window % 16);
        FILE *f = fopen(path, "wb");
        if (!f)
            continue;
        for (uint32_t h = 0; h < SLOTS; ++h)
            if (s_hits[h].n)
            {
                fprintf(f, "%u %x %x", s_hits[h].n, s_hits[h].pc, s_hits[h].lr);
                for (int i = 0; i < FRAMES; ++i)
                    fprintf(f, " %x", s_hits[h].up[i]);
                fputc('\n', f);
            }
        fclose(f);
        fprintf(stderr, "[gl] %s written\n", path);
    }
}

/* --- the driver's thread --------------------------------------------------- */

/* Mesa 20.1 (switch-mesa 20.1.0-5), built into the program. Its headers are
 * not in the package: what is used of gl_context is at these offsets, taken
 * from _mesa_glthread_init, glthread_thread_initialization and
 * st_set_background_context, and checked before anything is written. */
struct gl_context;
struct gl_context *_glapi_get_context(void);
void _glapi_set_dispatch(void *table);
void _mesa_glthread_init(struct gl_context *ctx);
void _mesa_glthread_finish(struct gl_context *ctx);
void _mesa_glthread_flush_batch(struct gl_context *ctx);
#define CTX_MARSHAL_TABLE 0x38
#define CTX_CLIENT_DISPATCH 0x40
#define CTX_SERVER_DISPATCH 0x48
#define CTX_GLTHREAD 0x50 /* starts with its queue */
#define CTX_SET_BACKGROUND 0x10950
static const uint32_t s_background_code[] = {0x91408000, 0xF9574400, 0xF9400002, 0xF9400C42};

static struct gl_context *s_threaded;
static Handle s_driver_thread;
static int s_creating, s_create_rc = -1;

/* On the new thread, as its first work. Mesa's own would ask the EGL for a
 * hook that the Switch's does not have. */
static void driver_thread_starts(struct gl_context *ctx, void *queue)
{
    (void)ctx;
    (void)queue;
    s_driver_thread = threadGetCurHandle();
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 0, 0x7); /* any of the three */
}

/* Mesa takes 0 for success, newlib's thrd_success is 4: it thought the thread
 * had not started and freed what the thread was using. */
int __real_thrd_create(thrd_t *thread, thrd_start_t run, void *arg);
int __wrap_thrd_create(thrd_t *thread, thrd_start_t run, void *arg);
int __wrap_thrd_create(thrd_t *thread, thrd_start_t run, void *arg)
{
    if (!__atomic_load_n(&s_creating, __ATOMIC_ACQUIRE) || threadGetCurHandle() != s_gl_thread)
        return __real_thrd_create(thread, run, arg);
    /* shaders compile on it: the default 128 KB are too few */
    pthread_attr_t big;
    pthread_attr_init(&big);
    pthread_attr_setstacksize(&big, 2u << 20);
    int rc = pthread_create(thread, &big, (void *(*)(void *))(void (*)(void))run, arg);
    pthread_attr_destroy(&big);
    s_create_rc = rc;
    return rc;
}

/* Mesa's queue between the two threads is a mutex and two conditions: handing
 * over a batch of 8 KB of calls cost the GL thread an eighth of its time. Here
 * a ring with one writer and one reader; nobody enters the kernel unless the
 * other side sleeps. Besides Mesa's batches it takes work of our own, in order
 * with them. Mesa has 8 batches: one being filled, so 7 may be out. */
#define RING 256u
#define BATCHES 7u
struct util_queue;
struct util_queue_fence {
    uint64_t lock[2], condition[2]; /* Mesa's, unused here */
    int signalled;
};
typedef void (*Execute)(void *job, int thread);
static struct {
    void *job;
    struct util_queue_fence *fence; /* none: not a batch */
    Execute run;
} s_ring[RING];
static struct util_queue *s_queue;
static uint64_t s_put, s_done, s_batches_put, s_batches_done;
static nx_gil_slot s_work, s_room;

#define WAIT_FOR(slot, ready) \
    for (;;) { \
        int32_t turn = __atomic_load_n(&(slot)->turn, __ATOMIC_SEQ_CST); \
        if (ready) \
            break; \
        nx_gil_sleep(slot, turn, 100000000); \
    }
#define NOW(value) __atomic_load_n(&(value), __ATOMIC_SEQ_CST)

static void driver_loop(void *unused, int thread)
{
    (void)unused;
    for (uint64_t at = 0;; ++at) {
        u64 end = armGetSystemTick() + armNsToTicks(10000);
        while (NOW(s_put) == at && armGetSystemTick() < end)
            __asm__ volatile("yield");
        WAIT_FOR(&s_work, NOW(s_put) != at);
        struct util_queue_fence *fence = s_ring[at % RING].fence;
        s_ring[at % RING].run(s_ring[at % RING].job, thread);
        if (fence) {
            __atomic_store_n(&fence->signalled, 1, __ATOMIC_SEQ_CST);
            __atomic_add_fetch(&s_batches_done, 1, __ATOMIC_SEQ_CST);
        }
        __atomic_store_n(&s_done, at + 1, __ATOMIC_SEQ_CST);
        nx_gil_signal(&s_room);
    }
}

static void push(void *job, struct util_queue_fence *fence, Execute run)
{
    WAIT_FOR(&s_room, s_put - NOW(s_done) < RING && (!fence || s_batches_put - NOW(s_batches_done) < BATCHES));
    if (fence) {
        __atomic_store_n(&fence->signalled, 0, __ATOMIC_SEQ_CST);
        ++s_batches_put;
    }
    s_ring[s_put % RING].job = job;
    s_ring[s_put % RING].fence = fence;
    s_ring[s_put % RING].run = run;
    __atomic_store_n(&s_put, s_put + 1, __ATOMIC_SEQ_CST);
    nx_gil_signal(&s_work);
}

void __real_util_queue_add_job(struct util_queue *queue, void *job, struct util_queue_fence *fence, Execute run,
                               Execute cleanup, size_t size);
void __wrap_util_queue_add_job(struct util_queue *queue, void *job, struct util_queue_fence *fence, Execute run,
                               Execute cleanup, size_t size);
void __wrap_util_queue_add_job(struct util_queue *queue, void *job, struct util_queue_fence *fence, Execute run,
                               Execute cleanup, size_t size)
{
    if (s_queue && queue == s_queue)
        push(job, fence, run);
    else
        __real_util_queue_add_job(queue, job, fence, run, cleanup, size);
}

/* Mesa waits for its last batch; ours may come after it. With everything done
 * its own check finds nothing to wait for and runs the batch being filled. */
static void drain(struct gl_context *ctx)
{
    if (s_queue && ctx == s_threaded)
        WAIT_FOR(&s_room, NOW(s_done) == s_put);
}

void __real__mesa_glthread_finish(struct gl_context *ctx);
void __wrap__mesa_glthread_finish(struct gl_context *ctx);
void __wrap__mesa_glthread_finish(struct gl_context *ctx)
{
    drain(ctx);
    __real__mesa_glthread_finish(ctx);
}

void __real__mesa_glthread_finish_before(struct gl_context *ctx, const char *call);
void __wrap__mesa_glthread_finish_before(struct gl_context *ctx, const char *call);
void __wrap__mesa_glthread_finish_before(struct gl_context *ctx, const char *call)
{
    drain(ctx);
    __real__mesa_glthread_finish_before(ctx, call);
}

/* --- texture uploads on the driver's thread -------------------------------- */

/* Mesa runs a call that reads the caller's memory on the caller's thread, once
 * the queue is empty: each new texture made the GL thread wait for all it had
 * sent. Here the texels are copied and the call goes into the queue. On the
 * way BGRA becomes RGBA, which is how the driver keeps it: Mesa's own
 * conversion goes texel by texel, 85% of an upload's time. */
#define PENDING_MAX (32u << 20)
typedef struct {
    enum { IMAGE, SUB_IMAGE, COMPRESSED } kind;
    GLenum target, format, type;
    GLint level, internal, x, y, row_length;
    GLsizei w, h, size;
    int texels;
    size_t bytes;
    uint8_t data[] __attribute__((aligned(16)));
} Upload;
static PFN_glTexImage2D real_image;
static PFN_glTexSubImage2D real_sub_image;
static PFN_glCompressedTexImage2D real_compressed;
static PFN_glPixelStorei real_pixel_store;
static PFN_glGenTextures real_gen_textures;
static GLint s_row_length;
static size_t s_pending;

static void upload(void *job, int thread)
{
    Upload *u = job;
    const void *data = u->texels ? u->data : NULL;
    (void)thread;
    _glapi_set_dispatch(*(void **)((char *)s_threaded + CTX_SERVER_DISPATCH));
    if (u->row_length)
        real_pixel_store(GL_UNPACK_ROW_LENGTH, 0);
    if (u->kind == IMAGE)
        real_image(u->target, u->level, u->internal, u->w, u->h, 0, u->format, u->type, data);
    else if (u->kind == SUB_IMAGE)
        real_sub_image(u->target, u->level, u->x, u->y, u->w, u->h, u->format, u->type, data);
    else
        real_compressed(u->target, u->level, u->format, u->w, u->h, 0, u->size, data);
    if (u->row_length)
        real_pixel_store(GL_UNPACK_ROW_LENGTH, u->row_length);
    __atomic_sub_fetch(&s_pending, u->bytes, __ATOMIC_SEQ_CST);
    free(u);
}

static Upload *upload_new(size_t bytes)
{
    if (NOW(s_pending) + bytes > PENDING_MAX)
        return NULL;
    Upload *u = memalign(16, sizeof *u + bytes);
    if (u) {
        memset(u, 0, sizeof *u);
        u->bytes = bytes;
    }
    return u;
}

static void upload_send(Upload *u)
{
    __atomic_add_fetch(&s_pending, u->bytes, __ATOMIC_SEQ_CST);
    _mesa_glthread_flush_batch(s_threaded);
    push(u, NULL, upload);
}

/* 8-bit RGBA or BGRA texels as rows without gaps, red first. */
static void copy_texels(uint8_t *to, const uint8_t *from, GLsizei w, GLsizei h, size_t pitch, int swap)
{
    static const uint8_t order[16] = {2, 1, 0, 3, 6, 5, 4, 7, 10, 9, 8, 11, 14, 13, 12, 15};
    uint8x16_t table = vld1q_u8(order);
    for (GLsizei y = 0; y < h; ++y, from += pitch, to += (size_t)w * 4) {
        GLsizei x = 0;
        if (!swap) {
            memcpy(to, from, (size_t)w * 4);
            continue;
        }
        for (; x + 4 <= w; x += 4)
            vst1q_u8(to + x * 4, vqtbl1q_u8(vld1q_u8(from + x * 4), table));
        for (; x < w; ++x)
            for (int c = 0; c < 4; ++c)
                to[x * 4 + c] = from[x * 4 + order[c]];
    }
}

static Upload *upload_texels(GLsizei w, GLsizei h, GLenum format, GLenum type, const void *data)
{
    if ((format != GL_BGRA && format != GL_RGBA) || type != GL_UNSIGNED_BYTE || w < 1 || h < 1)
        return NULL;
    Upload *u = upload_new(data ? (size_t)w * h * 4 : 0);
    if (!u)
        return NULL;
    u->texels = data != NULL;
    if (data)
        copy_texels(u->data, data, w, h, (size_t)(s_row_length ? s_row_length : w) * 4, format == GL_BGRA);
    u->format = GL_RGBA;
    u->type = type;
    u->w = w;
    u->h = h;
    u->row_length = s_row_length;
    return u;
}

static void GLAPIENTRY image(GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h, GLint border,
                             GLenum format, GLenum type, const void *data)
{
    Upload *u = upload_texels(w, h, format, type, data);
    if (!u) {
        real_image(target, level, internal, w, h, border, format, type, data);
        return;
    }
    u->kind = IMAGE;
    u->target = target;
    u->level = level;
    u->internal = internal;
    upload_send(u);
}

static void GLAPIENTRY sub_image(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format,
                                 GLenum type, const void *data)
{
    Upload *u = data ? upload_texels(w, h, format, type, data) : NULL;
    if (!u) {
        real_sub_image(target, level, x, y, w, h, format, type, data);
        return;
    }
    u->kind = SUB_IMAGE;
    u->target = target;
    u->level = level;
    u->x = x;
    u->y = y;
    upload_send(u);
}

static void GLAPIENTRY compressed(GLenum target, GLint level, GLenum format, GLsizei w, GLsizei h, GLint border,
                                  GLsizei size, const void *data)
{
    Upload *u = data && size > 0 && !s_row_length ? upload_new((size_t)size) : NULL;
    if (!u) {
        real_compressed(target, level, format, w, h, border, size, data);
        return;
    }
    memcpy(u->data, data, (size_t)size);
    u->kind = COMPRESSED;
    u->texels = 1;
    u->target = target;
    u->level = level;
    u->format = format;
    u->w = w;
    u->h = h;
    u->size = size;
    upload_send(u);
}

static void GLAPIENTRY pixel_store(GLenum name, GLint value)
{
    if (name == GL_UNPACK_ROW_LENGTH)
        s_row_length = value;
    real_pixel_store(name, value);
}

/* Names by the handful: asking for one waits for the queue too. */
static void GLAPIENTRY gen_textures(GLsizei n, GLuint *names)
{
    static GLuint spare[64];
    static int left;
    for (GLsizei i = 0; i < n; ++i) {
        if (!left) {
            real_gen_textures(64, spare);
            left = 64;
        }
        names[i] = spare[--left];
    }
}

static void take_uploads(void)
{
    const char *setting = getenv("MC3_GL_ASYNC_TEXTURES");
    if (setting && setting[0] == '0')
        return;
    real_image = p_glTexImage2D;
    real_sub_image = p_glTexSubImage2D;
    real_compressed = p_glCompressedTexImage2D;
    real_pixel_store = p_glPixelStorei;
    real_gen_textures = p_glGenTextures;
    p_glTexImage2D = image;
    p_glTexSubImage2D = sub_image;
    p_glCompressedTexImage2D = compressed;
    p_glPixelStorei = pixel_store;
    p_glGenTextures = gen_textures;
}

/* The context has no error checks: nothing to ask, and asking would wait for
 * the whole queue (nv2a_gl does, twice for each texture). */
static GLenum GLAPIENTRY no_error(void)
{
    return 0;
}

static void start_driver_thread(void)
{
    const char *setting = getenv("MC3_GL_DRIVER_THREAD");
    char *ctx = (char *)_glapi_get_context();
    if ((setting && setting[0] == '0') || !ctx) {
        fprintf(stderr, "[gl] driver on a thread of its own: off\n");
        return;
    }
    void **hook = (void **)(ctx + CTX_SET_BACKGROUND);
    MemoryInfo text;
    u32 page;
    svcQueryMemory(&text, &page, (u64)&start_driver_thread);
    if ((u64)*hook - text.addr >= text.size || memcmp(*hook, s_background_code, sizeof s_background_code)) {
        fprintf(stderr, "[gl] driver on a thread of its own: off, this Mesa is not the one known\n");
        return;
    }
    *hook = (void *)driver_thread_starts;
    __atomic_store_n(&s_creating, 1, __ATOMIC_RELEASE);
    _mesa_glthread_init((struct gl_context *)ctx);
    __atomic_store_n(&s_creating, 0, __ATOMIC_RELEASE);
    void *marshal = *(void **)(ctx + CTX_MARSHAL_TABLE);
    if (!s_driver_thread || !marshal || *(void **)(ctx + CTX_CLIENT_DISPATCH) != marshal) {
        fprintf(stderr, "[gl] driver on a thread of its own: did not start (create %d, thread %x, table %p, in force %p)\n",
                s_create_rc, s_driver_thread, marshal, *(void **)(ctx + CTX_CLIENT_DISPATCH));
        return;
    }
    setting = getenv("MC3_GL_DRIVER_RING");
    if (!setting || setting[0] != '0') {
        static struct util_queue_fence never;
        struct util_queue *queue = (struct util_queue *)(ctx + CTX_GLTHREAD);
        __real_util_queue_add_job(queue, &never, &never, driver_loop, NULL, 0); /* a job of NULL is skipped */
        s_queue = queue;
    }
    if (!strcmp(getenv("MESA_NO_ERROR"), "1"))
        p_glGetError = no_error;
    _glapi_set_dispatch(marshal);
    s_threaded = (struct gl_context *)ctx;
    if (s_queue)
        take_uploads();
    fprintf(stderr, "[gl] driver on a thread of its own: on\n");
}

static void report_driver_thread(void)
{
    static u64 since, used;
    static int on = -1;
    u64 now = armGetSystemTick(), ticks = 0;
    if (on < 0)
        on = getenv("MC3_PERF") != NULL;
    if (!on || armTicksToNs(now - since) < 10000000000ull)
        return;
    svcGetInfo(&ticks, InfoType_ThreadTickCount, s_driver_thread, (u64)-1);
    if (since)
        fprintf(stderr, "[gl] driver thread: %u%% of a core\n", (unsigned)(100 * (ticks - used) / (now - since)));
    since = now;
    used = ticks;
}

/* The swap works on the context from this thread, past the queue. */
EGLBoolean __real_eglSwapBuffers(EGLDisplay display, EGLSurface surface);
EGLBoolean __wrap_eglSwapBuffers(EGLDisplay display, EGLSurface surface);
EGLBoolean __wrap_eglSwapBuffers(EGLDisplay display, EGLSurface surface)
{
    if (s_threaded) {
        _mesa_glthread_finish(s_threaded);
        report_driver_thread();
    }
    return __real_eglSwapBuffers(display, surface);
}

/* --- set-up --------------------------------------------------------------- */

/* Before upstream's defaults, which keep what is already set; the settings
 * file comes later and wins. */
__attribute__((constructor)) static void gl_defaults(void)
{
    setenv("MESA_NO_ERROR", "1", 0); /* no argument checks in the driver */
    setenv("RECOMP_GIL_EAGER", "1", 0);
    setenv("RECOMP_GL_LEAN", "1", 0); /* only the uniforms that changed */
}

int __real_nv2a_gl_load(void *(*getproc)(const char *name));
int __wrap_nv2a_gl_load(void *(*getproc)(const char *name));
int __wrap_nv2a_gl_load(void *(*getproc)(const char *name))
{
    int missing = __real_nv2a_gl_load(getproc);
    const char *sample = getenv("MC3_GL_SAMPLE");

    fprintf(stderr, "[gl] driver checks %s\n", strcmp(getenv("MESA_NO_ERROR"), "1") ? "on" : "off");
    s_gl_thread = threadGetCurHandle();
    s_sampled = sample && sample[0] == '2' ? s_game_thread : s_gl_thread;
    if (sample && sample[0] >= '1' && sample[0] <= '3'
        && R_SUCCEEDED(threadCreate(&s_sampler, sample_thread, NULL, NULL, 0x8000, 0x20, 0)))
        threadStart(&s_sampler);

    start_driver_thread();
    if (sample && sample[0] == '3')
        s_sampled = s_driver_thread;
    return missing;
}
