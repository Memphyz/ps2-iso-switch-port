// GOW_NX_BUSY=1: every 5 s, how much CPU each game thread really ran
// (svcGetInfo ThreadTickCount, nx_threads::busyLine): unlike the runtime's
// *_ms counters and the sampling profiler, a thread that is ready but waits
// for its core does not count. "[nx] threads busy: t1@c1 87% ...", threads
// numbered as NX_THREAD_CORES numbers them.

#include "nx_threads.h"
#include "side_thread.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{
    Thread s_thread;

    struct Start
    {
        Start()
        {
            if (!std::getenv("GOW_NX_BUSY"))
                return;
            startSideThread(s_thread, [](void *) {
                for (;;)
                {
                    svcSleepThread(5000000000ll);
                    const std::string line = nx_threads::busyLine();
                    std::fprintf(stderr, "%s\n", line.c_str());
                }
            });
        }
    } s_start; // userAppInit (env.txt, the defaults) runs before static constructors
}
