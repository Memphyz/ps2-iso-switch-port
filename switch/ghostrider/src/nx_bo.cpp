// GPU buffers used again instead of made anew.
//
// Ghost Rider passes hundreds of textures through GS memory each frame. For every one that is not in the cache nouveau
// makes a buffer (nvMapCreate, the mapping on the GPU) and takes it apart later: system calls that held 45% of the render
// thread. The idea is from switch/mc3/src/nx_bo.c, which keeps the upload buffers only; here the textures' own count too,
// and with thousands of them alive the idle ones are kept in lists, filled when the last user lets go (nouveau_bo_ref).
//
// The pool holds one reference of its own, so a count of one means idle. A buffer goes back only for the same flags,
// size and tiling. The writes into it are queued on the GPU behind the draws that still read the old content, and
// nouveau_bo_map waits for the GPU. The content is not cleared.
//
//   GOW_GL_BO_POOL=<MB>  idle buffers kept at most (48; 0 = off)

#include <nouveau.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <list>
#include <mutex>
#include <unordered_map>

extern "C"
{
    int __real_nouveau_bo_new(struct nouveau_device *, uint32_t, uint32_t, uint64_t, union nouveau_bo_config *, struct nouveau_bo **);
    void __real_nouveau_bo_ref(struct nouveau_bo *, struct nouveau_bo **);
}

namespace
{
    constexpr uint32_t kMark = 0x20000000u; // in nouveau_bo::flags, a bit the driver does not use: the pool knows this one
    constexpr size_t kReferences = 0x50;    // nouveau_bo_priv, from nouveau_bo_ref's code
    constexpr uint64_t kLargest = 1u << 20; // bigger ones are render targets, which start out cleared

    struct Entry;
    using Idle = std::list<Entry *>;
    struct Entry
    {
        nouveau_bo *bo = nullptr;
        Idle *bucket = nullptr;
        bool idle = false;
        Idle::iterator inBucket, inAge;
    };
    std::mutex s_mutex;
    std::unordered_map<nouveau_bo *, Entry> s_entries;
    std::unordered_map<uint64_t, Idle> s_buckets; // by kind, see key()
    Idle s_age;                                   // all idle ones, the oldest first
    uint64_t s_idleBytes = 0;

    uint64_t limit()
    {
        static const uint64_t bytes = [] {
            const char *v = std::getenv("GOW_GL_BO_POOL");
            return (v ? std::strtoull(v, nullptr, 10) : 48ull) << 20;
        }();
        return bytes;
    }

    int references(nouveau_bo *bo)
    {
        return __atomic_load_n(reinterpret_cast<int *>(reinterpret_cast<char *>(bo) + kReferences), __ATOMIC_ACQUIRE);
    }

    uint64_t key(uint32_t flags, uint32_t align, uint64_t size, const nouveau_bo_config *config)
    {
        const uint64_t tiling = config ? (static_cast<uint64_t>(config->nvc0.memtype) << 32 | config->nvc0.tile_mode) + 1u : 0u;
        uint64_t k = size;
        for (uint64_t part : {static_cast<uint64_t>(flags), static_cast<uint64_t>(align), tiling})
            k = (k ^ (k >> 29) ^ part) * 0x9E3779B97F4A7C15ull;
        return k;
    }

    void setBusy(Entry &e)
    {
        e.idle = false;
        e.bucket->erase(e.inBucket);
        s_age.erase(e.inAge);
        s_idleBytes -= e.bo->size;
    }
}

extern "C" int __wrap_nouveau_bo_new(struct nouveau_device *dev, uint32_t flags, uint32_t align, uint64_t size,
                                     union nouveau_bo_config *config, struct nouveau_bo **out)
{
    if (limit() == 0u || size == 0u || size >= kLargest)
        return __real_nouveau_bo_new(dev, flags, align, size, config, out);
    std::lock_guard<std::mutex> lock(s_mutex);
    Idle &bucket = s_buckets[key(flags, align, size, config)];
    if (!bucket.empty())
    {
        Entry &e = *bucket.front(); // the one idle for longest: the GPU is the most likely done with it
        if (e.bo->device == dev && references(e.bo) == 1)
        {
            setBusy(e);
            *out = nullptr;
            __real_nouveau_bo_ref(e.bo, out);
            return 0;
        }
    }
    const int error = __real_nouveau_bo_new(dev, flags, align, size, config, out);
    if (error != 0)
        return error;
    Entry &e = s_entries[*out];
    e.bucket = &bucket;
    __real_nouveau_bo_ref(*out, &e.bo);
    e.bo->flags |= kMark;
    return 0;
}

extern "C" void __wrap_nouveau_bo_ref(struct nouveau_bo *bo, struct nouveau_bo **slot)
{
    nouveau_bo *const old = *slot;
    const bool known = old && old != bo && (old->flags & kMark) != 0u;
    if (!known)
    {
        __real_nouveau_bo_ref(bo, slot);
        return;
    }
    std::lock_guard<std::mutex> lock(s_mutex); // the pool's reference keeps `old` alive from here on
    __real_nouveau_bo_ref(bo, slot);
    if (references(old) != 1)
        return;
    Entry &e = s_entries[old];
    if (e.idle || !e.bo)
        return;
    e.idle = true;
    e.inBucket = e.bucket->insert(e.bucket->end(), &e);
    e.inAge = s_age.insert(s_age.end(), &e);
    s_idleBytes += old->size;
    while (s_idleBytes > limit() && !s_age.empty())
    {
        Entry &oldest = *s_age.front();
        nouveau_bo *victim = oldest.bo;
        setBusy(oldest);
        s_entries.erase(victim);
        victim->flags &= ~kMark;
        __real_nouveau_bo_ref(nullptr, &victim);
    }
}
