// Small blocks, served from size classes in front of newlib's malloc.
//
// newlib's dlmalloc takes one lock and walks its bins on every call, and the
// recompiled game allocates all the time: EeScheduler::processPendingEvents
// builds an empty std::deque on every call, and libstdc++'s deque allocates
// a map and a 512-byte node even empty. In a song the game's thread spent
// 12% of its time in malloc and free (docs/guia/09-desempenho.md, profiler).
//
// Blocks of up to 2 KB come from one arena taken from newlib at the first
// call: 64 KB runs, each cut into one size class, and a free list per
// class, under a libnx Mutex each (never a spin lock: Horizon does not
// time-slice threads of equal priority, so a spinner could starve the
// holder on its core). Larger blocks, and small ones once the arena is
// used up, go to newlib as before. A pointer is ours if it is inside the
// arena, so free and realloc tell the two apart exactly.
//
// newlib's own realloc, calloc and memalign call _malloc_r and _free_r
// across objects, so the wraps reach them too: they are handed only sizes
// past the classes, which stay newlib's. Linked with
// -Wl,--wrap=_malloc_r,--wrap=_free_r,--wrap=_realloc_r,--wrap=_calloc_r,
// --wrap=_memalign_r,--wrap=_malloc_usable_size_r.

#include <switch.h>

#include <sys/reent.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>

extern "C"
{
    void *__real__malloc_r(struct _reent *r, size_t n);
    void __real__free_r(struct _reent *r, void *p);
    void *__real__realloc_r(struct _reent *r, void *p, size_t n);
    void *__real__memalign_r(struct _reent *r, size_t align, size_t n);
    size_t __real__malloc_usable_size_r(struct _reent *r, void *p);
}

namespace
{
    constexpr size_t kArenaBytes = 48u << 20;
    constexpr size_t kRunBytes = 64u << 10;
    constexpr size_t kRuns = kArenaBytes / kRunBytes;
    constexpr size_t kLargest = 2048;

    constexpr uint16_t kClassSizes[] = {16,  32,  48,  64,  80,   96,   112,  128,  160,  192,  224,  256,
                                        320, 384, 448, 512, 640,  768,  896,  1024, 1280, 1536, 1792, 2048};
    constexpr int kClasses = sizeof kClassSizes / sizeof kClassSizes[0];

    struct FreeBlock
    {
        FreeBlock *next;
    };

    struct Class
    {
        Mutex mutex = 0;
        FreeBlock *free = nullptr;
        uint8_t *bump = nullptr, *bumpEnd = nullptr; // the class's newest run
    };

    Mutex s_arenaMutex = 0;
    uint8_t *s_arena = nullptr, *s_arenaEnd = nullptr;
    size_t s_nextRun = 0;
    bool s_tried = false;
    uint8_t s_runClass[kRuns];
    Class s_classes[kClasses];
    uint8_t s_classOf[kLargest / 16 + 1]; // by (size + 15) / 16

    // At the first call, under s_arenaMutex.
    void setUp(struct _reent *r)
    {
        s_tried = true;
        int c = 0;
        for (size_t i = 0; i <= kLargest / 16; ++i)
        {
            while (kClassSizes[c] < i * 16)
                ++c;
            s_classOf[i] = static_cast<uint8_t>(c);
        }
        void *arena = __real__memalign_r(r, kRunBytes, kArenaBytes);
        if (!arena)
            return;
        s_arena = static_cast<uint8_t *>(arena);
        s_arenaEnd = s_arena + kArenaBytes;
    }

    bool ours(const void *p)
    {
        const uint8_t *b = static_cast<const uint8_t *>(p);
        return b >= s_arena && b < s_arenaEnd;
    }

    int classFor(size_t n)
    {
        return s_classOf[(n + 15u) / 16u];
    }

    // A block of class c, nullptr once the arena is used up.
    void *take(int c)
    {
        Class &k = s_classes[c];
        mutexLock(&k.mutex);
        void *out = nullptr;
        if (k.free)
        {
            out = k.free;
            k.free = k.free->next;
        }
        else
        {
            if (k.bump == k.bumpEnd)
            {
                mutexLock(&s_arenaMutex);
                if (s_nextRun < kRuns)
                {
                    s_runClass[s_nextRun] = static_cast<uint8_t>(c);
                    k.bump = s_arena + s_nextRun * kRunBytes;
                    k.bumpEnd = k.bump + (kRunBytes / kClassSizes[c]) * kClassSizes[c];
                    ++s_nextRun;
                }
                mutexUnlock(&s_arenaMutex);
            }
            if (k.bump != k.bumpEnd)
            {
                out = k.bump;
                k.bump += kClassSizes[c];
            }
        }
        mutexUnlock(&k.mutex);
        return out;
    }

    int classOfBlock(const void *p)
    {
        return s_runClass[(static_cast<const uint8_t *>(p) - s_arena) / kRunBytes];
    }

    void give(void *p)
    {
        Class &k = s_classes[classOfBlock(p)];
        FreeBlock *block = static_cast<FreeBlock *>(p);
        mutexLock(&k.mutex);
        block->next = k.free;
        k.free = block;
        mutexUnlock(&k.mutex);
    }

    bool ready(struct _reent *r)
    {
        if (__builtin_expect(!s_tried, 0))
        {
            mutexLock(&s_arenaMutex);
            if (!s_tried)
                setUp(r);
            mutexUnlock(&s_arenaMutex);
        }
        return s_arena != nullptr;
    }

    void *small(struct _reent *r, size_t n)
    {
        if (n <= kLargest && ready(r))
            if (void *p = take(classFor(n ? n : 1)))
                return p;
        return nullptr;
    }
}

extern "C" void *__wrap__malloc_r(struct _reent *r, size_t n)
{
    if (void *p = small(r, n))
        return p;
    return __real__malloc_r(r, n);
}

extern "C" void __wrap__free_r(struct _reent *r, void *p)
{
    if (!p)
        return;
    if (ours(p))
        give(p);
    else
        __real__free_r(r, p);
}

extern "C" size_t __wrap__malloc_usable_size_r(struct _reent *r, void *p)
{
    if (p && ours(p))
        return kClassSizes[classOfBlock(p)];
    return __real__malloc_usable_size_r(r, p);
}

extern "C" void *__wrap__realloc_r(struct _reent *r, void *p, size_t n)
{
    if (!p)
        return __wrap__malloc_r(r, n);
    if (n == 0)
    {
        __wrap__free_r(r, p);
        return nullptr;
    }
    size_t had;
    if (ours(p))
    {
        had = kClassSizes[classOfBlock(p)];
        if (n <= had)
            return p;
    }
    else
    {
        // newlib's realloc mallocs the new size itself: only past the
        // classes, so what it gets back is its own.
        if (n > kLargest)
            return __real__realloc_r(r, p, n);
        had = __real__malloc_usable_size_r(r, p);
    }
    void *grown = __wrap__malloc_r(r, n);
    if (!grown)
        return nullptr;
    std::memcpy(grown, p, had < n ? had : n);
    __wrap__free_r(r, p);
    return grown;
}

extern "C" void *__wrap__calloc_r(struct _reent *r, size_t count, size_t size)
{
    size_t n;
    if (__builtin_mul_overflow(count, size, &n))
    {
        r->_errno = ENOMEM;
        return nullptr;
    }
    void *p = __wrap__malloc_r(r, n);
    if (p)
        std::memset(p, 0, n);
    return p;
}

extern "C" void *__wrap__memalign_r(struct _reent *r, size_t align, size_t n)
{
    if (align <= 16u)
        return __wrap__malloc_r(r, n);
    // A power-of-two class is aligned to its size: its runs are 64 KB
    // aligned and cut in whole blocks.
    if (align <= kLargest && (align & (align - 1u)) == 0u && n <= kLargest)
    {
        size_t want = n > align ? n : align;
        size_t pow = 16;
        while (pow < want)
            pow <<= 1;
        if (void *p = small(r, pow))
            return p;
    }
    // newlib's memalign mallocs size plus alignment and more: past the
    // classes once the size or the alignment is.
    if (n <= kLargest && align <= kLargest)
        n = kLargest + 1u;
    return __real__memalign_r(r, align, n);
}

// For the [diag] line: how much of the arena the classes have taken.
extern "C" unsigned nx_malloc_arena_mb(void)
{
    return static_cast<unsigned>((s_nextRun * kRunBytes) >> 20);
}
