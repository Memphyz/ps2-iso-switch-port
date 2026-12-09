// GHClassic.log off the game's path. Upstream leaves stderr, which it points
// at GHClassic.log, unbuffered and flushes it after every line
// (host/log.cpp), so each line was a write to the SD under the log's lock,
// on whatever thread logged it: the host's per-second lines, the game's
// own. One SD write can take tens of milliseconds, and the songs stream
// their audio off the same card.
//
// Here stderr gets a 256 KB buffer, its flushes do nothing, and a thread of
// its own puts what built up on the card every two seconds. A crash's lines
// still go straight to the file (host/log.cpp writes them to the
// descriptor); what was buffered before them is lost.
//
// Linked with -Wl,--wrap=setvbuf -Wl,--wrap=fflush.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

extern "C"
{
    int __real_setvbuf(FILE *stream, char *buffer, int mode, size_t size);
    int __real_fflush(FILE *stream);
}

namespace
{
    constexpr size_t kBuffer = 256u * 1024u;
    char s_buffer[kBuffer];
    std::atomic<bool> s_buffered{false};

    void flusher()
    {
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            __real_fflush(stderr);
        }
    }
}

extern "C" int __wrap_setvbuf(FILE *stream, char *buffer, int mode, size_t size)
{
    if (stream != stderr || mode != _IONBF)
        return __real_setvbuf(stream, buffer, mode, size);
    const int result = __real_setvbuf(stream, s_buffer, _IOFBF, kBuffer);
    if (result == 0 && !s_buffered.exchange(true))
        std::thread(flusher).detach();
    return result;
}

extern "C" int __wrap_fflush(FILE *stream)
{
    if (stream == stderr && s_buffered.load(std::memory_order_relaxed))
        return 0;
    return __real_fflush(stream);
}
