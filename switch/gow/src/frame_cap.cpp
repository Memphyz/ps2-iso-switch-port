// A 30 fps cap on the game's own frames (GOW_FRAME_CAP, default 30; 0 off).
//
// God of War ends each frame in 0x17A1D0 (called from 0x17A36C), which waits
// for the next VBlank; its time step follows the time that passed (variable
// step from an EE timer, gow_overrides.cpp gowLogicTimeStep), so fewer frames
// mean larger steps, not slow motion. Uncapped, light scenes (the title, menus) run at
// 38-60 frames and heavy ones at 20: the pace jumps. Capped, every scene
// that can holds 30, and the host's 60 Hz shows each frame twice.
//
// -Wl,--wrap of the generated function: at its entry at a frame end, before
// the 30 Hz slot comes, the EE thread is delayed on the guest clock
// (EeScheduler::delayCurrent, as upstream's GOW_EXPERIMENTAL_LOGIC_FPS does
// for faster rates). delayCurrent does not return: the thread resumes at
// ctx->pc, this same entry, which then finds the slot reached. A frame more
// than a slot late starts the next slot from now (no catch-up bursts).
//
// The guest clock is first brought level with the host's. While the game
// computes, it advances by the cycles counted in the recompiled code, fewer
// than the Switch takes, and nothing recovered the difference: on the ship it
// ran at 0.75 of real time, so the game was in slow motion and the cap's
// 33 ms were 45 (22.4 frames a second, whatever the rest of the port gained).
// EeScheduler::catchUpToHost (upstream's, for the movie player) advances to
// the last event the host's clock has passed, at most the next VBlank; the
// scheduler then runs what came due and comes back to this entry, until the
// two are level. GOW_CLOCK_CATCHUP=0 leaves the guest clock behind.
//
// With the slot reached the frame ends there, without the wait for the next
// VBlank (as upstream's rates above 60 do): the guest's VBlanks are not the
// screen's, and a frame ready in 37 ms left at 50, the next multiple of 16.7.
// Menus, movies and fixed-step moments (originalStep) keep the original wait.
// GOW_FRAME_VBLANK=1 brings it back everywhere.

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ee_scheduler.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" void __real__Z21sub_0017A1D0_0x17a1d0PhP12R5900ContextP10PS2Runtime(uint8_t *rdram, R5900Context *ctx,
                                                                     PS2Runtime *runtime);

namespace
{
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

    bool keepVBlank()
    {
        static const bool on = [] {
            const char *v = std::getenv("GOW_FRAME_VBLANK");
            return v && *v == '1';
        }();
        return on;
    }

    bool catchUp()
    {
        static const bool on = [] {
            const char *v = std::getenv("GOW_CLOCK_CATCHUP");
            return !(v && *v == '0');
        }();
        return on;
    }

    uint32_t read32(const uint8_t *rdram, uint32_t address)
    {
        uint32_t value;
        std::memcpy(&value, rdram + address, sizeof(value));
        return value;
    }

    // gow_overrides.cpp's gowLogicOriginalStep: the game is not measuring its
    // own step (loading, menus, a movie).
    bool originalStep(const uint8_t *rdram)
    {
        const uint32_t movie = read32(rdram, 0x0029C838u);
        return read32(rdram, 0x0029C65Cu) == 0u || read32(rdram, 0x0029C660u) != 0u ||
               read32(rdram, 0x0029C654u) != 1u || (movie >= 3u && movie <= 11u);
    }
}

extern "C" void __wrap__Z21sub_0017A1D0_0x17a1d0PhP12R5900ContextP10PS2Runtime(uint8_t *rdram, R5900Context *ctx,
                                                                     PS2Runtime *runtime)
{
    const uint64_t step = period();
    const bool frameEnd = ctx->pc == 0x0017A1D0u && GPR_U32(ctx, 31) == 0x0017A36Cu;
    const bool interruptible = (ctx->cop0_status & 0x10000u) != 0u;
    if (frameEnd && interruptible && catchUp() &&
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
        if (!keepVBlank() && !originalStep(rdram))
        {
            constexpr uint32_t zero = 0;
            std::memcpy(rdram + 0x0029C7D4u, &zero, sizeof(zero)); // the VBlanks since the last frame, as the original does
            ctx->pc = GPR_U32(ctx, 31);
            return;
        }
    }
    __real__Z21sub_0017A1D0_0x17a1d0PhP12R5900ContextP10PS2Runtime(rdram, ctx, runtime);
}
