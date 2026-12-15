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
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" char __start__[];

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

    // NX_THREAD_CORES="<number>:<core>:<mask>,..." (env, read when the thread
    // starts) gives thread <number> another preferred core and core mask, to
    // try placements without rebuilding. Unset, every thread gets kCores.
    bool placementFor(int number, int &core, uint32_t &mask)
    {
        const char *text = std::getenv("NX_THREAD_CORES");
        while (text && *text)
        {
            int n = 0, c = 0;
            unsigned m = 0;
            if (std::sscanf(text, "%d:%d:%x", &n, &c, &m) == 3 && n == number)
            {
                core = c;
                mask = m;
                return true;
            }
            text = std::strchr(text, ',');
            if (text)
                ++text;
        }
        return false;
    }

    // NX_THREAD_PRIO="<number>:<priority>,..." (env, hex priority as Horizon
    // counts it: lower runs first, 0x2C is the default) gives thread <number>
    // another priority. A thread of a higher one takes the core from a lower
    // one as soon as it is ready, which matters here: Horizon does not
    // time-slice threads of one priority.
    bool priorityFor(int number, int &priority)
    {
        const char *text = std::getenv("NX_THREAD_PRIO");
        while (text && *text)
        {
            int n = 0;
            unsigned p = 0;
            if (std::sscanf(text, "%d:%x", &n, &p) == 2 && n == number)
            {
                priority = static_cast<int>(p);
                return true;
            }
            text = std::strchr(text, ',');
            if (text)
                ++text;
        }
        return false;
    }

    void *startOnCore(void *raw)
    {
        Start start = *static_cast<Start *>(raw);
        delete static_cast<Start *>(raw);
        const uint32_t found = svcGetCurrentProcessorNumber();
        uint32_t mask = kCores;
        placementFor(start.number, start.core, mask);
        const Result result = svcSetThreadCoreMask(CUR_THREAD_HANDLE, start.core, mask);
        int priority = 0;
        if (priorityFor(start.number, priority))
        {
            const Result set = svcSetThreadPriority(CUR_THREAD_HANDLE, static_cast<u32>(priority));
            std::fprintf(stderr, "[nx] thread %d: priority 0x%x (%x)\n", start.number, priority, static_cast<unsigned>(set));
        }
        watch(start.number, start.core);
        // What the thread runs, to tell the threads apart in the log: its
        // entry, and for std::thread the vtable of the state object it gets
        // (addr2line or nm on the ELF names the lambda). Offsets from the
        // module's start.
        uintptr_t vtable = 0;
        MemoryInfo info{};
        u32 page = 0;
        const uintptr_t arg = reinterpret_cast<uintptr_t>(start.arg);
        if (arg && (arg & 7u) == 0 && R_SUCCEEDED(svcQueryMemory(&info, &page, arg)) && (info.perm & Perm_R) &&
            arg + 8 <= info.addr + info.size)
            vtable = *reinterpret_cast<const uintptr_t *>(arg);
        const uintptr_t base = reinterpret_cast<uintptr_t>(__start__);
        std::fprintf(stderr, "[nx] thread %d: started on core %u, now prefers core %d of mask %x (%x) entry +0x%lx state +0x%lx\n",
                     start.number, found, start.core, static_cast<unsigned>(mask), static_cast<unsigned>(result),
                     static_cast<unsigned long>(reinterpret_cast<uintptr_t>(start.start) - base),
                     static_cast<unsigned long>(vtable >= base ? vtable - base : 0));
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
