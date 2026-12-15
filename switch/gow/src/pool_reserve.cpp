// More blocks for the game's fixed block pools when one runs out.
//
// The developers' hidden menu (it is on the disc, and the game builds it with
// every level) takes its items from 12 pools of fixed-size blocks (0x17E9B8),
// filled once from a heap with nothing left over. With several levels in
// memory the 0x80 pool ran dry: 0x13DA10 returned NULL, the callers (0x18C168,
// 0x18C8B0) never check, and the items were built at address 0 and registered
// in the level's list, which unloading the level then walked into.
//
// A pool found empty gets a batch of blocks from 0x80000-0xA0000: on the PS2
// the kernel's, here used by nobody (the game's ELF starts at 0x100000, the
// runtime's own guest heap takes 0xA0000-0xFF000, gow_overrides.cpp). They go
// back to the pool's free list like any other, so the total is bounded.
//
// GOW_POOL_DIAG=1 prints what is left of each pool and who holds the blocks,
// at each level unload and every 16384 allocations. GOW_POOL_RESERVE=0 turns
// the extra blocks off.

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#define GUEST_ARGS uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime
extern "C" void __real__Z21sub_0013DA10_0x13da10PhP12R5900ContextP10PS2Runtime(GUEST_ARGS);
extern "C" void __real__Z21sub_0013DB18_0x13db18PhP12R5900ContextP10PS2Runtime(GUEST_ARGS);

namespace
{
    constexpr uint32_t kPoolTable = 0x0029C750u; // 12 pointers
    constexpr uint32_t kArenaEnd = 0x000A0000u;
    constexpr uint32_t kBatch = 16u;
    constexpr uint32_t kMaxNodes = 100000u;
    uint32_t s_arena = 0x00080000u;

    bool readable(uint32_t address)
    {
        return address >= 0x00080000u && address < 0x01FFFF00u && (address & 3u) == 0u;
    }

    uint32_t read32(const uint8_t *rdram, uint32_t address)
    {
        uint32_t value;
        std::memcpy(&value, rdram + address, sizeof(value));
        return value;
    }

    void write32(uint8_t *rdram, uint32_t address, uint32_t value)
    {
        std::memcpy(rdram + address, &value, sizeof(value));
    }

    bool reserveOn()
    {
        static const bool on = [] { const char *v = std::getenv("GOW_POOL_RESERVE"); return !(v && *v == '0'); }();
        return on;
    }

    // The pool's free list is empty: chain a batch of blocks in, if it is one of the 12.
    void refill(uint8_t *rdram, uint32_t pool)
    {
        uint32_t i = 0;
        while (i < 12u && read32(rdram, kPoolTable + 4u * i) != pool)
            ++i;
        if (i == 12u || read32(rdram, pool) != 0x31415927u)
            return;
        const uint32_t size = (read32(rdram, pool + 8u) + 15u) & ~15u;
        uint32_t added = 0, head = 0;
        while (size != 0u && added < kBatch && s_arena + size <= kArenaEnd)
        {
            write32(rdram, s_arena, head);
            head = s_arena;
            s_arena += size;
            ++added;
        }
        write32(rdram, pool + 0x10u, head);
        static unsigned lines = 0;
        if (++lines <= 100u)
            std::fprintf(stderr, "[pools] %s ran out: %u blocks added, %u KB of the reserve left\n",
                         (std::to_string(size) + "-byte pool").c_str(), added, (kArenaEnd - s_arena) / 1024u);
    }

    bool poolDiag()
    {
        static const bool on = [] { const char *v = std::getenv("GOW_POOL_DIAG"); return v && *v == '1'; }();
        return on;
    }

    // Blocks out of the pools by who asked (diagnostic only; as many entries as the pools have blocks).
    std::unordered_map<uint32_t, uint64_t> s_owner; // block -> size << 32 | caller

    void reportOwners()
    {
        std::map<uint64_t, uint32_t> live;
        for (const auto &[block, owner] : s_owner)
            ++live[owner];
        std::vector<std::pair<uint32_t, uint64_t>> top;
        for (const auto &[owner, n] : live)
            top.push_back({n, owner});
        std::sort(top.rbegin(), top.rend());
        std::string line;
        char text[48];
        for (size_t i = 0; i < top.size() && i < 14u; ++i)
        {
            std::snprintf(text, sizeof(text), " %x@%x:%u", uint32_t(top[i].second >> 32), uint32_t(top[i].second), top[i].first);
            line += text;
        }
        std::fprintf(stderr, "[pools] live size@caller:count%s\n", line.c_str());
    }

    // Pool: +4 heap, +8 block size, +0xE blocks added at a time, +0x10 free list, +0x14 blocks of memory added.
    // Heap: ring of free areas from +4, {size in words (25 bits), next}.
    void reportPools(const uint8_t *rdram, const char *when)
    {
        std::string line;
        char text[64];
        uint32_t heap = 0;
        for (uint32_t i = 0; i < 12u; ++i)
        {
            const uint32_t pool = read32(rdram, 0x0029C750u + 4u * i);
            if (!readable(pool))
                continue;
            heap = read32(rdram, pool + 4u);
            uint32_t free = 0, grown = 0;
            for (uint32_t n = read32(rdram, pool + 0x10u); readable(n) && free < kMaxNodes; n = read32(rdram, n))
                ++free;
            for (uint32_t n = read32(rdram, pool + 0x14u); readable(n) && grown < kMaxNodes; n = read32(rdram, n))
                ++grown;
            std::snprintf(text, sizeof(text), " %x:%u+%u", read32(rdram, pool + 8u), free, grown);
            line += text;
        }
        uint32_t words = 0, largest = 0, areas = 0;
        if (readable(heap))
            for (uint32_t n = read32(rdram, heap + 4u); n != heap && readable(n) && areas < kMaxNodes; n = read32(rdram, n + 4u), ++areas)
            {
                const uint32_t size = read32(rdram, n) & 0x01FFFFFFu;
                words += size;
                largest = size > largest ? size : largest;
            }
        std::fprintf(stderr, "[pools] %s size:free+grown%s | heap 0x%x free %u KB in %u, largest %u KB\n", when,
                     line.c_str(), heap, words / 256u, areas, largest / 256u);
        reportOwners();
    }
}

void gowReportPools(const uint8_t *rdram, const char *when)
{
    if (poolDiag())
        reportPools(rdram, when);
}

extern "C" void __wrap__Z21sub_0013DA10_0x13da10PhP12R5900ContextP10PS2Runtime(GUEST_ARGS)
{
    const uint32_t pool = GPR_U32(ctx, 4);
    const bool entry = ctx->pc == 0x0013DA10u && readable(pool);
    // +0xE: blocks the pool adds by itself. Those grow from their heap.
    if (entry && reserveOn() && read32(rdram, pool + 0x10u) == 0u && (read32(rdram, pool + 0xCu) >> 16) == 0u)
        refill(rdram, pool);
    if (!entry || !poolDiag())
        return __real__Z21sub_0013DA10_0x13da10PhP12R5900ContextP10PS2Runtime(rdram, ctx, runtime);

    static uint32_t count = 0, failures = 0;
    const uint32_t size = read32(rdram, pool + 8u), caller = GPR_U32(ctx, 31);
    __real__Z21sub_0013DA10_0x13da10PhP12R5900ContextP10PS2Runtime(rdram, ctx, runtime);
    if (ctx->pc == caller && GPR_U32(ctx, 2) != 0u)
        s_owner[GPR_U32(ctx, 2)] = uint64_t(size) << 32 | caller;
    else if (ctx->pc == caller && ++failures <= 40u)
    {
        std::fprintf(stderr, "[pools] no memory: pool=0x%x size=0x%x by=0x%x\n", pool, size, caller);
        if (failures == 1u)
            reportPools(rdram, "first failure");
    }
    if ((++count & 16383u) == 0u)
        reportPools(rdram, "periodic");
}

extern "C" void __wrap__Z21sub_0013DB18_0x13db18PhP12R5900ContextP10PS2Runtime(GUEST_ARGS)
{
    if (poolDiag() && ctx->pc == 0x0013DB18u)
        s_owner.erase(GPR_U32(ctx, 5));
    __real__Z21sub_0013DB18_0x13db18PhP12R5900ContextP10PS2Runtime(rdram, ctx, runtime);
}
