// Threads get 128 KB of stack on the Switch when nobody asks for a size
// (measured by switch/probe), and std::thread never asks. Upstream's game
// thread runs the recompiled code on a plain std::thread, sized for desktops
// (macOS gives secondary threads 512 KB, Linux 8 MB). Linked with
// -Wl,--wrap=pthread_create, every thread is made with at least kStack:
// newlib's attributes cannot tell a size left at its default from one asked
// for, so any smaller one is raised.
//
// Cores: in a song the game made 30 frames a second while the main thread
// (the host: SDL, the renderer) sat idle two thirds of the time waiting for
// them, as if the game's thread only got the core when the host left it.
// Horizon does not time-slice threads of one priority, and a pthread starts
// where libnx puts it (the log says which core it found). New threads take
// cores 1 and 2 by turns to start on, free to move between them; core 0 is the main thread's alone.

#include <pthread.h>
#include <switch.h>

#include <atomic>
#include <cstddef>
#include <algorithm>
#include <cstdio>
#include <string>

namespace
{
    constexpr size_t kStack = 4u * 1024u * 1024u;
    // Cores 1 and 2: a thread starts on its turn of them and the kernel may
    // move it to the other. Pinned to one core each, the two busy threads
    // of the boot shared core 1 half and half and the boot took twice as
    // long. Core 0 stays the host's: a thread of the same priority moved
    // there would hold it off until it waits (no time slicing), the likely
    // cause of host stalls up to 150 ms with 0x7.
    constexpr uint32_t kCores = 0x6u;

    struct Start
    {
        void *(*start)(void *);
        void *arg;
        int number;
        int core;
    };

    std::atomic<int> s_created{0};

    void watch(int number, int core);

    void *startOnCore(void *raw)
    {
        const Start start = *static_cast<Start *>(raw);
        delete static_cast<Start *>(raw);
        const uint32_t found = svcGetCurrentProcessorNumber();
        const Result result = svcSetThreadCoreMask(CUR_THREAD_HANDLE, start.core, kCores);
        watch(start.number, start.core);
        std::fprintf(stderr, "[nx] thread %d: started on core %u, now prefers core %d of 1-2 (%x)\n", start.number, found,
                     start.core, static_cast<unsigned>(result));
        return start.start(start.arg);
    }
}

extern "C" int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *),
                                     void *arg);

extern "C" int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *),
                                     void *arg)
{
    const int number = s_created.fetch_add(1) + 1;
    Start *on = new Start{start, arg, number, 1 + (number - 1) % 2};
    pthread_attr_t own;
    int result;
    if (attr)
    {
        size_t asked = 0;
        if (pthread_attr_getstacksize(attr, &asked) == 0 && asked >= kStack)
        {
            result = __real_pthread_create(thread, attr, startOnCore, on);
            if (result != 0)
                delete on;
            return result;
        }
        own = *attr;
    }
    else
        pthread_attr_init(&own);
    pthread_attr_setstacksize(&own, kStack);
    result = __real_pthread_create(thread, &own, startOnCore, on);
    if (result != 0)
        delete on;
    if (!attr)
        pthread_attr_destroy(&own);
    return result;
}

// How busy each thread was since the last call: its CPU time (the kernel's
// tick count for it, 19.2 MHz) over the wall time, a line for the log.
namespace
{
    struct Watched
    {
        Handle handle = 0;
        int number = 0;
        int core = 0;
        uint64_t ticks = 0;
    };
    constexpr int kWatched = 48;
    Watched s_watched[kWatched];
    std::atomic<int> s_watchedCount{0};
    uint64_t s_lastTick = 0;
    std::atomic<Handle> s_busiest{0};

    void watch(int number, int core)
    {
        const int at = s_watchedCount.fetch_add(1);
        if (at < kWatched)
            s_watched[at] = {threadGetCurHandle(), number, core, 0};
    }
}

namespace nx_threads
{
    void watchMain()
    {
        watch(0, static_cast<int>(svcGetCurrentProcessorNumber()));
    }

    Handle busiest()
    {
        return s_busiest.load();
    }

    int watched(Handle *handles, int *numbers, int most)
    {
        const int count = std::min({s_watchedCount.load(), kWatched, most});
        for (int i = 0; i < count; ++i)
        {
            handles[i] = s_watched[i].handle;
            numbers[i] = s_watched[i].number;
        }
        return count;
    }

    Handle mainHandle()
    {
        const int count = std::min(s_watchedCount.load(), kWatched);
        for (int i = 0; i < count; ++i)
            if (s_watched[i].number == 0)
                return s_watched[i].handle;
        return 0;
    }

    std::string busyLine()
    {
        const uint64_t now = armGetSystemTick();
        const uint64_t wall = s_lastTick ? now - s_lastTick : 0;
        s_lastTick = now;
        std::string line = "[nx] threads busy:";
        const int count = std::min(s_watchedCount.load(), kWatched);
        unsigned busiestPercent = 0;
        Handle busiest = 0;
        for (int i = 0; i < count; ++i)
        {
            Watched &w = s_watched[i];
            uint64_t ticks = 0;
            if (R_FAILED(svcGetInfo(&ticks, InfoType_ThreadTickCount, w.handle, UINT64_MAX)))
                continue;
            const uint64_t spent = ticks - w.ticks;
            w.ticks = ticks;
            if (!wall)
                continue;
            const unsigned percent = static_cast<unsigned>(spent * 100u / wall);
            if (w.number != 0 && percent > busiestPercent)
            {
                busiestPercent = percent;
                busiest = w.handle;
            }
            if (percent == 0)
                continue;
            char part[32];
            std::snprintf(part, sizeof part, " t%d@c%d %u%%", w.number, w.core, percent);
            line += part;
        }
        if (busiest)
            s_busiest.store(busiest);
        return line;
    }
}
