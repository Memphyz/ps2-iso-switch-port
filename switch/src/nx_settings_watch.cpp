// settings::rereadGraphics, which the game thread calls at the end of every
// frame (render/native_rnd.cpp's onEndDrawing), asks the file system for
// settings.ini's time to pick up an edit made while playing. On the Switch
// that is a request to the SD on the game thread each frame: 3.5% of its
// time in the profile of a song, nearly all of its service calls, and as
// long as the card is busy (the log, a song's audio) when it is.
//
// Here a thread of its own looks at the file's time every two seconds, and
// the game's call goes through to upstream's (which looks again and reads
// the file) only once that changed.
// Linked with -Wl,--wrap=_ZN3gh28settings14rereadGraphicsEv.

#include <sys/stat.h>

#include <atomic>
#include <chrono>
#include <thread>

extern "C" void __real__ZN3gh28settings14rereadGraphicsEv();

namespace
{
    std::atomic<bool> s_changed{false};
    std::atomic<bool> s_watching{false};

    void watch()
    {
        // Where upstream's path() puts settings.ini on the Switch.
        const char *const path = "settings.ini"; // in the working directory: the edition's own folder too
        struct stat seen {};
        stat(path, &seen);
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            struct stat now {};
            if (stat(path, &now) == 0 && (now.st_mtime != seen.st_mtime || now.st_size != seen.st_size))
            {
                seen = now;
                s_changed = true;
            }
        }
    }
}

extern "C" void __wrap__ZN3gh28settings14rereadGraphicsEv()
{
    if (!s_watching.exchange(true))
    {
        // The first call primes upstream's time as it would have.
        __real__ZN3gh28settings14rereadGraphicsEv();
        std::thread(watch).detach();
        return;
    }
    if (s_changed.exchange(false))
        __real__ZN3gh28settings14rereadGraphicsEv();
}
