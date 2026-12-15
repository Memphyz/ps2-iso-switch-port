// A 30 fps cap on the game's own frames (GOW_FRAME_CAP, default 30; 0 off),
// and the game's flips for the presenter.
//
// The same as God of War's (switch/gow/src/frame_cap.cpp has the reasons and
// the measurements), at God of War II's addresses:
//
// - 0x186D38 ends a frame by waiting for the next VBlank; 0x186E08 calls it
//   (return address 0x186EEC). The movie player calls it too, from 0x1910A8,
//   and keeps the original wait. Instruction by instruction it is God of
//   War's 0x17A1D0.
// - 0x18A0E0 takes the time step from an EE timer, 1 to 4 fields long, when
//   bit 0 of [0x2D80E0] is set; bit 1 asks for one fixed step (after a load).
//   [0x2D80B8] is the rate asked for: 60, one field.
// - 0x2D8108 counts the VBlanks since the last frame; the wait clears it.
// - 0x18AD10 sets the display registers (0x18A8B8): the flip, which tells
//   present_on_flip.cpp that there is a new frame to take.
//
// At the frame's end the guest clock is brought level with the host's
// (EeScheduler::catchUpToHost), or the game runs in slow motion whenever the
// Switch needs longer than the counted cycles; then the EE thread is delayed
// to the 30 Hz slot. delayCurrent does not return: the thread resumes at
// ctx->pc, this same entry.

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ee_scheduler.h"
#include "runtime/gow_logic_present.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

#define GUEST_ARGS uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime

extern "C" void __real__Z21FUN_00186d38_0x186d38PhP12R5900ContextP10PS2Runtime(GUEST_ARGS);
extern "C" void __real__Z21FUN_0018ad10_0x18ad10PhP12R5900ContextP10PS2Runtime(GUEST_ARGS);

namespace
{
    constexpr uint32_t kFrameWait = 0x00186D38u;
    constexpr uint32_t kFrameEndReturn = 0x00186EECu;
    constexpr uint32_t kFlip = 0x0018AD10u;
    constexpr uint32_t kTargetRate = 0x002D80B8u;
    constexpr uint32_t kStepFlags = 0x002D80E0u;
    constexpr uint32_t kVBlanks = 0x002D8108u;

    bool setting(const char *name, bool fallback)
    {
        const char *v = std::getenv(name);
        return v && *v ? *v != '0' : fallback;
    }

    uint64_t period()
    {
        static const uint64_t cycles = [] {
            const char *v = std::getenv("GOW_FRAME_CAP");
            const long fps = v && *v ? std::strtol(v, nullptr, 10) : 30;
            return fps > 0 ? EeScheduler::kEeClockHz / static_cast<uint64_t>(fps) : 0ull;
        }();
        return cycles;
    }
    uint64_t s_next = 0;

    uint32_t read32(const uint8_t *rdram, uint32_t address)
    {
        uint32_t value;
        std::memcpy(&value, rdram + address, sizeof(value));
        return value;
    }

    // the game is not measuring its own step, or asks for another rate
    bool originalStep(const uint8_t *rdram)
    {
        const uint32_t flags = read32(rdram, kStepFlags);
        return (flags & 3u) != 1u || read32(rdram, kTargetRate) != 60u;
    }
}

extern "C" void __wrap__Z21FUN_00186d38_0x186d38PhP12R5900ContextP10PS2Runtime(GUEST_ARGS)
{
    static const bool keepVBlank = setting("GOW_FRAME_VBLANK", false);
    static const bool catchUp = setting("GOW_CLOCK_CATCHUP", true);
    const uint64_t step = period();
    const bool frameEnd = ctx->pc == kFrameWait && GPR_U32(ctx, 31) == kFrameEndReturn;
    const bool interruptible = (ctx->cop0_status & 0x10000u) != 0u;
    if (frameEnd && interruptible && catchUp &&
        runtime->eeScheduler().catchUpToHost(EeScheduler::kEeClockHz / 60u) != 0u)
        // Through the scheduler, which runs the events now due and resumes at ctx->pc, here. A plain return
        // would not do: dispatchGuestBranch takes a return at the entry address for a finished function.
        runtime->eeScheduler().delayCurrent(1u);
    if (step && frameEnd && interruptible)
    {
        const uint64_t now = runtime->eeScheduler().currentEeCycle();
        if (s_next != 0 && now < s_next)
            runtime->eeScheduler().delayCurrent(s_next - now); // resumes here, at the entry
        s_next = (s_next != 0 && now < s_next + step) ? s_next + step : now + step;
        if (!keepVBlank && !originalStep(rdram))
        {
            constexpr uint32_t zero = 0;
            std::memcpy(rdram + kVBlanks, &zero, sizeof(zero)); // as the original does
            ctx->pc = GPR_U32(ctx, 31);
            return;
        }
    }
    __real__Z21FUN_00186d38_0x186d38PhP12R5900ContextP10PS2Runtime(rdram, ctx, runtime);
}

extern "C" void __wrap__Z21FUN_0018ad10_0x18ad10PhP12R5900ContextP10PS2Runtime(GUEST_ARGS)
{
    const bool entry = ctx->pc == kFlip;
    const uint32_t ra = GPR_U32(ctx, 31);
    __real__Z21FUN_0018ad10_0x18ad10PhP12R5900ContextP10PS2Runtime(rdram, ctx, runtime);
    if (entry && ctx->pc == ra)
        gow_logic_present::noteFlip();
}
