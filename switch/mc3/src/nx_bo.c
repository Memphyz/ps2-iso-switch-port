/* GPU buffers for uploads, used again instead of made anew.
 *
 * For each level of each texture nouveau makes a buffer, writes the texels and
 * frees it once the GPU has copied them: some six system calls and a memset a
 * level, most of the 0.5 to 0.9 s the game stood still when an area's textures
 * came in. Here such buffers stay in a pool. The pool holds a reference, so a
 * count of one means that nobody else has the buffer; nouveau_bo_map waits for
 * the GPU in any case. Their content is not cleared.
 *
 *   MC3_GL_BO_POOL=0  off
 */
#include <nouveau.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#define STAGING (NOUVEAU_BO_GART | NOUVEAU_BO_MAP)
#define REFCNT 0x50 /* nouveau_bo_priv, from nouveau_bo_ref's code */
#define CLASSES 8   /* 4 KB to 512 KB */
#define MOST 512

static const int room[CLASSES] = {MOST, 256, 128, 64, 32, 16, 8, 4}; /* 2 MB each */
static struct {
    struct nouveau_bo *bo[MOST];
    int count, next;
} s_pool[CLASSES];
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;

int __real_nouveau_bo_new(struct nouveau_device *dev, uint32_t flags, uint32_t align, uint64_t size,
                          union nouveau_bo_config *config, struct nouveau_bo **out);
int __wrap_nouveau_bo_new(struct nouveau_device *dev, uint32_t flags, uint32_t align, uint64_t size,
                          union nouveau_bo_config *config, struct nouveau_bo **out);

static int references(struct nouveau_bo *bo)
{
    return __atomic_load_n((int *)((char *)bo + REFCNT), __ATOMIC_ACQUIRE);
}

int __wrap_nouveau_bo_new(struct nouveau_device *dev, uint32_t flags, uint32_t align, uint64_t size,
                          union nouveau_bo_config *config, struct nouveau_bo **out)
{
    static int on = -1;
    int class = 0, error;
    if (on < 0) {
        const char *setting = getenv("MC3_GL_BO_POOL");
        on = !(setting && setting[0] == '0');
    }
    while (class < CLASSES && (4096ull << class) < size)
        ++class;
    if (!on || flags != STAGING || align || config || !size || class == CLASSES)
        return __real_nouveau_bo_new(dev, flags, align, size, config, out);

    pthread_mutex_lock(&s_lock);
    /* They come back in the order they went out: if the next few are busy, so
     * are the others. */
    for (int tries = 0; tries < 8 && tries < s_pool[class].count; ++tries) {
        struct nouveau_bo *bo = s_pool[class].bo[s_pool[class].next];
        s_pool[class].next = (s_pool[class].next + 1) % s_pool[class].count;
        if (bo->device == dev && references(bo) == 1) {
            *out = NULL;
            nouveau_bo_ref(bo, out);
            pthread_mutex_unlock(&s_lock);
            return 0;
        }
    }
    error = __real_nouveau_bo_new(dev, flags, align, 4096ull << class, config, out);
    if (!error && s_pool[class].count < room[class] && references(*out) == 1) {
        struct nouveau_bo **slot = &s_pool[class].bo[s_pool[class].count++];
        *slot = NULL;
        nouveau_bo_ref(*out, slot);
    }
    pthread_mutex_unlock(&s_lock);
    return error;
}
