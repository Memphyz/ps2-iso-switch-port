#pragma once

// switch/src/nx_diag.cpp: file I/O and contended locks, per frame and per
// second.

#include <cstdint>

namespace nx_diag
{
    struct FrameWaits
    {
        uint64_t ioUs = 0;  // in reads, writes, opens and stats
        uint64_t ioOps = 0;
        uint64_t lockUs = 0; // waiting on a mutex another thread held
    };

    // The game's (or the main) thread's since the last take, then zeroed.
    FrameWaits take(bool game);
    // The per-second [diag] line's thread.
    void start();
}
