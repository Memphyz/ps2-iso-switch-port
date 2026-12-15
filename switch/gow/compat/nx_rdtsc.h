// x86's time-stamp counter for upstream's cost counters (GOW_*_COST).
// sse2neon's _rdtsc reads cntvct_el0, which Horizon traps (Data Abort,
// 2168-0002); cntpct_el0 is the same 19.2 MHz timer and is readable.
#pragma once
#include <stdint.h>
#undef __rdtsc
#define __rdtsc gow_nx_rdtsc
static inline uint64_t gow_nx_rdtsc(void)
{
    uint64_t ticks;
    __asm__ __volatile__("mrs %0, cntpct_el0" : "=r"(ticks));
    return ticks;
}
