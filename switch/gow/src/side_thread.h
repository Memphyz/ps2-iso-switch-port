// Helper threads of the Switch layer (sampler, latch pacing, logs), started
// with libnx directly. Through pthread_create they would take a number in
// nx_threads' list and shift the game's threads, whose core placement
// (NX_THREAD_CORES) goes by that number.
#pragma once

#include <switch.h>

inline void startSideThread(Thread &thread, void (*entry)(void *), size_t stack = 0x20000)
{
    if (R_SUCCEEDED(threadCreate(&thread, entry, nullptr, nullptr, stack, 0x2C, -2)))
        threadStart(&thread);
}
