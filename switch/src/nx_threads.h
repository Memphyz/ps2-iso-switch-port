#pragma once

// switch/src/nx_threads.cpp: where each thread runs and how busy it is.

#include <string>

namespace nx_threads
{
    // Counts the calling (main) thread in busyLine as t0.
    void watchMain();
    // Each thread's share of a core since the last call, for the log.
    std::string busyLine();
    // The busiest thread but the main one, as the last busyLine found it.
    unsigned busiest();
    // The main thread's, once watchMain ran; 0 before.
    unsigned mainHandle();
    // Every thread watched so far (some may have ended): its handle and its
    // number as busyLine names it (0 the main one). Returns how many.
    int watched(unsigned *handles, int *numbers, int most);
}
