// A freeze of the game itself: when a level (WAD) is unloaded, its destructor
// 0x186BA8 tells every listener still in the level's list (0x17ED88). Seen once
// on the ship, after about 12 minutes there: one listener had been deleted
// without leaving the list, its memory was in use by something else, and the
// virtual call went to 0x51. The main thread stopped, with sound and image on.
//
// A deleted object needs no notice, so its node leaves the list before the
// walk and the others are told as always. The check looks at what the game is
// about to use (the vtable and the method it points to), so it can't catch a
// deleted object whose memory went to another one of the same kind.
//
// The list: {head, tail} pointing to itself when empty; node {next, object};
// the object's vtable at +0xC, entry +0x28 {this adjustment (s16), method}.
// 0x17ECE0(list, object) adds, 0x17ED28(list, object) removes.
//
// The last registrations are kept in a fixed ring, to name who left the stale
// node in the log ([stale-listener]). GOW_STALE_LISTENER_TEST=1 spoils the
// first node of the first unload, to see the guard work.

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

void gowReportPools(const uint8_t *rdram, const char *when); // pool_reserve.cpp

#define GUEST_ARGS uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime
extern "C" void __real__Z21sub_0017ECE0_0x17ece0PhP12R5900ContextP10PS2Runtime(GUEST_ARGS);
extern "C" void __real__Z21sub_0017ED88_0x17ed88PhP12R5900ContextP10PS2Runtime(GUEST_ARGS);


namespace
{
    constexpr uint32_t kRamSize = 0x02000000u;
    constexpr uint32_t kMaxNodes = 100000u;

    struct Registration
    {
        uint32_t object, vtable, caller;
    };
    std::array<Registration, 1024> s_recent{};
    uint32_t s_next = 0;

    bool readable(uint32_t address)
    {
        return address >= 0x00080000u && address < kRamSize - 0x100u && (address & 3u) == 0u;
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

    bool callable(const uint8_t *rdram, PS2Runtime *runtime, uint32_t object)
    {
        if (!readable(object))
            return false;
        const uint32_t vtable = read32(rdram, object + 0xCu);
        return readable(vtable) && runtime->hasFunction(read32(rdram, vtable + 0x2Cu));
    }

    void report(const uint8_t *rdram, uint32_t object)
    {
        static unsigned count = 0;
        if (++count > 50u)
            return;
        Registration who{};
        for (uint32_t i = 0; i < s_recent.size(); ++i)
        {
            const Registration &r = s_recent[(s_next - 1u - i) % s_recent.size()];
            if (r.object == object)
            {
                who = r;
                break;
            }
        }
        std::fprintf(stderr, "[stale-listener] dropped object=0x%x vtable now=0x%x registered vtable=0x%x by=0x%x\n",
                     object, readable(object) ? read32(rdram, object + 0xCu) : 0u, who.vtable, who.caller);
    }
}

extern "C" void __wrap__Z21sub_0017ECE0_0x17ece0PhP12R5900ContextP10PS2Runtime(GUEST_ARGS)
{
    if (ctx->pc == 0x0017ECE0u)
    {
        const uint32_t object = GPR_U32(ctx, 5);
        s_recent[s_next++ % s_recent.size()] = {object, readable(object) ? read32(rdram, object + 0xCu) : 0u, GPR_U32(ctx, 31)};
    }
    __real__Z21sub_0017ECE0_0x17ece0PhP12R5900ContextP10PS2Runtime(rdram, ctx, runtime);
}

extern "C" void __wrap__Z21sub_0017ED88_0x17ed88PhP12R5900ContextP10PS2Runtime(GUEST_ARGS)
{
    // Only at the entry: the function also comes here to resume after a wait.
    if (ctx->pc == 0x0017ED88u && readable(GPR_U32(ctx, 4)))
    {
        const uint32_t list = GPR_U32(ctx, 4);
        static bool test = [] { const char *v = std::getenv("GOW_STALE_LISTENER_TEST"); return v && *v == '1'; }();
        uint32_t previous = list, node = read32(rdram, list), total = 0, dropped = 0;
        while (node != list && readable(node) && total < kMaxNodes)
        {
            ++total;
            const uint32_t next = read32(rdram, node);
            if (test)
            {
                test = false;
                write32(rdram, node + 4u, 0x0000051Cu); // what a reused block looks like: not an object
            }
            const uint32_t object = read32(rdram, node + 4u);
            if (callable(rdram, runtime, object))
                previous = node;
            else
            {
                // The node itself (8 bytes of the pool 0x17ECA8 made) is left behind: returning it here would
                // mean running guest code in the middle of the call.
                report(rdram, object);
                write32(rdram, previous, next);
                ++dropped;
            }
            node = next;
        }
        if (total != 0u)
            gowReportPools(rdram, "unload");
        std::fprintf(stderr, "[stale-listener] level unload: %u listeners, %u dropped\n", total, dropped);
    }
    __real__Z21sub_0017ED88_0x17ed88PhP12R5900ContextP10PS2Runtime(rdram, ctx, runtime);
}
