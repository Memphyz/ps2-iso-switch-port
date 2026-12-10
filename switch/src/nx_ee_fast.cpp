// The EE's bookkeeping between guest instructions, made cheaper. Linker
// wraps (CMakeLists.txt) over PS2Recomp's runtime, which stays untouched.
//
// Every guest call (dispatchGuestBranch) charges 8 EE cycles and every
// backward branch of the generated code 32 (eeCheckpointDue), through
// EeScheduler::accountCycles. Each charge, however small, then:
// - advances the four EE timers (PS2Memory::advanceEeTimers): a hash map
//   lookup of GIF_STAT, and per running timer two 64-bit divisions;
// - runs the IOP for those cycles (IopSubsystem::runEeCycles): its whole
//   scheduling round (DMA and callback queues, timers, the ready list) for a
//   cycle or four.
// Hundreds of thousands of times a frame. Here both take their cycles in
// batches of kBatchCycles instead: the same cycles in all, the timers'
// interrupts and the IOP's progress up to kBatchCycles late (3.5 us of the
// EE's 294.912 MHz). What could see the difference is kept exact:
// - a guest read or write of the timer registers first brings the timers up
//   to date (its interrupts go out with the next charge);
// - the scheduler's wait for the next timer interrupt counts the cycles
//   still held back;
// - a timer reset drops them.
//
// And dispatchGuestBranch's call path, for a function the table has, done
// here inline: upstream's goes through hasFunction and lookupFunction out of
// line, and lookupFunction writes the pc into a thread_local history for
// its error messages (with -mtp=soft, a call for the thread pointer).
// Jumps, returns and missing functions still take upstream's path.
//
// All of it runs on the EE executor's thread alone.

#include "ps2_runtime.h"
#include "runtime/ee_scheduler.h"
#include "runtime/ps2_memory.h"

#include <cstdint>

namespace
{
#ifndef NX_EE_BATCH_CYCLES
#define NX_EE_BATCH_CYCLES 1024
#endif
    // 1 gives upstream's behaviour back (CMake: -DGHC_EE_BATCH_CYCLES=1).
    constexpr uint64_t kBatchCycles = NX_EE_BATCH_CYCLES;

    uint64_t s_timerCycles = 0;   // charged, not yet given to the timers
    uint32_t s_timerCarry = 0;    // interrupts a flush raised, for the next charge
    uint64_t s_iopCycles = 0;     // charged, not yet given to the IOP

    // The EE timers' registers: T0 to T3 at 0x10000000, 0x800 apart.
    bool isTimerRegister(uint32_t address)
    {
        const uint32_t physical = address >= 0x80000000u ? address & 0x1FFFFFFFu : address;
        return physical - 0x10000000u < 0x2000u;
    }
}

extern "C"
{
    uint32_t __real__ZN9PS2Memory15advanceEeTimersEm(PS2Memory *memory, uint64_t cycles);
    uint64_t __real__ZNK9PS2Memory31cyclesUntilNextEeTimerInterruptEv(const PS2Memory *memory);
    void __real__ZN9PS2Memory13resetEeTimersEv(PS2Memory *memory);
    void __real__ZN4ps2x3iop12IopSubsystem11runEeCyclesEm(void *iop, uint64_t cycles);

    uint8_t __real__ZN9PS2Memory5read8Ej(PS2Memory *memory, uint32_t address);
    uint16_t __real__ZN9PS2Memory6read16Ej(PS2Memory *memory, uint32_t address);
    uint32_t __real__ZN9PS2Memory6read32Ej(PS2Memory *memory, uint32_t address);
    uint64_t __real__ZN9PS2Memory6read64Ej(PS2Memory *memory, uint32_t address);
    __m128i __real__ZN9PS2Memory7read128Ej(PS2Memory *memory, uint32_t address);
    void __real__ZN9PS2Memory6write8Ejh(PS2Memory *memory, uint32_t address, uint8_t value);
    void __real__ZN9PS2Memory7write16Ejt(PS2Memory *memory, uint32_t address, uint16_t value);
    void __real__ZN9PS2Memory7write32Ejj(PS2Memory *memory, uint32_t address, uint32_t value);
    void __real__ZN9PS2Memory7write64Ejm(PS2Memory *memory, uint32_t address, uint64_t value);
    void __real__ZN9PS2Memory8write128Ej11__Int64x2_t(PS2Memory *memory, uint32_t address, __m128i value);

    bool __real__ZN10PS2Runtime19dispatchGuestBranchEPhP12R5900ContextjjjNS_15GuestBranchKindEPKc(
        PS2Runtime *runtime, uint8_t *rdram, R5900Context *ctx, uint32_t targetPc, uint32_t sourcePc,
        uint32_t fallthroughPc, PS2Runtime::GuestBranchKind kind, const char *debugName);
}

namespace
{
    void flushTimers(PS2Memory *memory)
    {
        if (s_timerCycles == 0u)
            return;
        const uint64_t cycles = s_timerCycles;
        s_timerCycles = 0u;
        s_timerCarry |= __real__ZN9PS2Memory15advanceEeTimersEm(memory, cycles);
    }
}

extern "C"
{
    uint32_t __wrap__ZN9PS2Memory15advanceEeTimersEm(PS2Memory *memory, uint64_t cycles)
    {
        s_timerCycles += cycles;
        if (s_timerCycles >= kBatchCycles)
            flushTimers(memory);
        const uint32_t raised = s_timerCarry;
        s_timerCarry = 0u;
        return raised;
    }

    uint64_t __wrap__ZNK9PS2Memory31cyclesUntilNextEeTimerInterruptEv(const PS2Memory *memory)
    {
        const uint64_t cycles = __real__ZNK9PS2Memory31cyclesUntilNextEeTimerInterruptEv(memory);
        if (cycles == UINT64_MAX)
            return cycles;
        return cycles > s_timerCycles ? cycles - s_timerCycles : 1u;
    }

    void __wrap__ZN9PS2Memory13resetEeTimersEv(PS2Memory *memory)
    {
        s_timerCycles = 0u;
        s_timerCarry = 0u;
        __real__ZN9PS2Memory13resetEeTimersEv(memory);
    }

    void __wrap__ZN4ps2x3iop12IopSubsystem11runEeCyclesEm(void *iop, uint64_t cycles)
    {
        s_iopCycles += cycles;
        if (s_iopCycles < kBatchCycles)
            return;
        const uint64_t batch = s_iopCycles;
        s_iopCycles = 0u;
        __real__ZN4ps2x3iop12IopSubsystem11runEeCyclesEm(iop, batch);
    }

#define NX_TIMER_READ(type, name)                                                                  \
    type __wrap_##name(PS2Memory *memory, uint32_t address)                                        \
    {                                                                                              \
        if (isTimerRegister(address))                                                              \
            flushTimers(memory);                                                                   \
        return __real_##name(memory, address);                                                     \
    }
#define NX_TIMER_WRITE(type, name)                                                                 \
    void __wrap_##name(PS2Memory *memory, uint32_t address, type value)                            \
    {                                                                                              \
        if (isTimerRegister(address))                                                              \
            flushTimers(memory);                                                                   \
        __real_##name(memory, address, value);                                                     \
    }

    NX_TIMER_READ(uint8_t, _ZN9PS2Memory5read8Ej)
    NX_TIMER_READ(uint16_t, _ZN9PS2Memory6read16Ej)
    NX_TIMER_READ(uint32_t, _ZN9PS2Memory6read32Ej)
    NX_TIMER_READ(uint64_t, _ZN9PS2Memory6read64Ej)
    NX_TIMER_READ(__m128i, _ZN9PS2Memory7read128Ej)
    NX_TIMER_WRITE(uint8_t, _ZN9PS2Memory6write8Ejh)
    NX_TIMER_WRITE(uint16_t, _ZN9PS2Memory7write16Ejt)
    NX_TIMER_WRITE(uint32_t, _ZN9PS2Memory7write32Ejj)
    NX_TIMER_WRITE(uint64_t, _ZN9PS2Memory7write64Ejm)
    NX_TIMER_WRITE(__m128i, _ZN9PS2Memory8write128Ej11__Int64x2_t)

    bool __wrap__ZN10PS2Runtime19dispatchGuestBranchEPhP12R5900ContextjjjNS_15GuestBranchKindEPKc(
        PS2Runtime *runtime, uint8_t *rdram, R5900Context *ctx, uint32_t targetPc, uint32_t sourcePc,
        uint32_t fallthroughPc, PS2Runtime::GuestBranchKind kind, const char *debugName)
    {
        using Kind = PS2Runtime::GuestBranchKind;
        PS2Runtime::RecompiledFunction function = nullptr;
        if ((kind == Kind::DirectCall || kind == Kind::IndirectCall) && (targetPc & 3u) == 0u &&
            targetPc >= g_ps2RecompiledFunctionTableBase && targetPc < g_ps2RecompiledFunctionTableEnd)
        {
            const uint32_t slot = (targetPc - g_ps2RecompiledFunctionTableBase) >> 2;
            if (slot < g_ps2RecompiledFunctionTableSlotCount)
                function = g_ps2RecompiledFunctionTable[slot];
        }
        if (!function)
            return __real__ZN10PS2Runtime19dispatchGuestBranchEPhP12R5900ContextjjjNS_15GuestBranchKindEPKc(
                runtime, rdram, ctx, targetPc, sourcePc, fallthroughPc, kind, debugName);

        // Upstream's call path, step for step.
        ctx->pc = targetPc;
        EeScheduler &scheduler = runtime->eeScheduler();
        if (scheduler.checkpointDue(EeScheduler::kGuestDispatchCycles))
            return false;
        function(rdram, ctx, runtime);
        if (runtime->isStopRequested() || ctx->pc == 0u)
            return false;
        if (scheduler.unwindingToDispatcher())
            return false;
        // Stubs and syscall handlers return without touching pc.
        if (ctx->pc == targetPc)
            ctx->pc = fallthroughPc;
        return ctx->pc == fallthroughPc;
    }
}
