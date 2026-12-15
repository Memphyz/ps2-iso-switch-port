// Says in the log when one of the game's fixed block pools runs out.
//
// God of War froze after hours because one of its pools ran dry and the
// callers never check (switch/gow/src/pool_reserve.cpp). God of War II has the
// same allocator at 0x14AE10 with other offsets and many more callers, some of
// which may count on a limit, so nothing is added here: only a line per
// failure, the first 40, with the pool and who asked.

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#define GUEST_ARGS uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime
extern "C" void __real__Z21FUN_0014ae10_0x14ae10PhP12R5900ContextP10PS2Runtime(GUEST_ARGS);

extern "C" void __wrap__Z21FUN_0014ae10_0x14ae10PhP12R5900ContextP10PS2Runtime(GUEST_ARGS)
{
    const bool entry = ctx->pc == 0x0014AE10u;
    const uint32_t pool = GPR_U32(ctx, 4), caller = GPR_U32(ctx, 31);
    __real__Z21FUN_0014ae10_0x14ae10PhP12R5900ContextP10PS2Runtime(rdram, ctx, runtime);
    if (!entry || ctx->pc != caller || GPR_U32(ctx, 2) != 0u) [[likely]]
        return;
    static unsigned failures = 0;
    if (++failures > 40u || pool > 0x01FFFF00u)
        return;
    uint32_t size;
    std::memcpy(&size, rdram + pool + 0x10u, sizeof(size));
    std::fprintf(stderr, "[pools] empty: pool=0x%x block=%u by=0x%x\n", pool, size, caller);
}
