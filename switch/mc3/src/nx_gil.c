/* Waiting for a turn at the guest lock, on Horizon's address arbiter.
 *
 * The signaller moves `turn` before it looks at `asleep`, and the sleeper
 * counts itself in `asleep` before the kernel compares `turn`: one of the two
 * always sees the other, so no wake is lost and no system call is made when
 * nobody sleeps.
 */
#include <stdio.h>
#include <stdlib.h>
#include <switch.h>

#include "nx_gil.h"

int nx_gil_sleep(nx_gil_slot *slot, int32_t turn, int64_t ns)
{
    __atomic_add_fetch(&slot->asleep, 1, __ATOMIC_SEQ_CST);
    Result rc = svcWaitForAddress(&slot->turn, ArbitrationType_WaitIfEqual, turn, ns);
    __atomic_sub_fetch(&slot->asleep, 1, __ATOMIC_SEQ_CST);
    return rc != KERNELRESULT(TimedOut);
}

void nx_gil_signal(nx_gil_slot *slot)
{
    __atomic_add_fetch(&slot->turn, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&slot->asleep, __ATOMIC_SEQ_CST))
        svcSignalToAddress(&slot->turn, SignalType_Signal, 0, -1);
}

int nx_gil_spin(const volatile uint64_t *value, uint64_t want, int us)
{
    u64 end = armGetSystemTick() + armNsToTicks((u64)us * 1000);
    do {
        for (int i = 0; i < 16; ++i) {
            if (__atomic_load_n(value, __ATOMIC_SEQ_CST) == want)
                return 1;
            __asm__ volatile("yield");
        }
    } while (armGetSystemTick() < end);
    return 0;
}

void nx_gil_guest_thread(const char *label)
{
    const char *setting = getenv("MC3_GAME_PRIO");
    s32 want = setting ? atoi(setting) : 58, now = 0;
    svcGetThreadPriority(&now, CUR_THREAD_HANDLE);
    if (now > want) /* the audio's and the interrupts' are above already */
        svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)want);
    fprintf(stderr, "[gil] guest thread %s: priority %d, was %d\n", label ? label : "?", (int)(now > want ? want : now),
            (int)now);
}
