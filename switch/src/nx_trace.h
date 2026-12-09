#pragma once

// Counters from switch/src/nx_trace.cpp, each since the last take().

#include <cstdint>
#include <string>

namespace nx_trace
{
    struct Counters
    {
        uint64_t throws = 0;
        uint64_t audioPuts = 0;      // hand-offs to SDL's stream
        uint64_t audioFrames = 0;    // stereo frames handed off (48000 a second keeps up)
        int64_t audioWorstGapUs = 0; // the longest between two
        uint64_t waits = 0;
        uint64_t waitsTimedOut = 0;
        int64_t askedUs = 0;     // what the timed-out waits asked for, in all
        int64_t tookUs = 0;      // what they took, in all
        int64_t worstOverUs = 0; // the longest past what one asked
        std::string waiters;     // a line per waiting thread
    };

    Counters take();
    // How long the audio callback has been in, if it has not come back.
    int64_t audioStuckMs();
}
