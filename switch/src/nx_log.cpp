// GHClassic.log off the game's path. Upstream leaves stderr, which it points
// at GHClassic.log, unbuffered and flushes it after every line
// (host/log.cpp), so each line was a write to the SD under the log's lock,
// on whatever thread logged it: the host's per-second lines, the game's
// own. One SD write can take tens of milliseconds, and the songs stream
// their audio off the same card.
//
// Here stderr gets a 256 KB buffer, its flushes do nothing, and a thread of
// its own puts what built up on the card every two seconds, holding
// stderr's lock only to copy it out (flushOut). A crash's lines
// still go straight to the file (host/log.cpp writes them to the
// descriptor); what was buffered before them is lost.
//
// Upstream ends with std::cerr.flush() and std::_Exit(0) (main.cpp), which
// runs no stdio cleanup: _Exit puts the buffer on the card first, or a run's
// last two seconds (its "[log] closed", a scenario's results) were lost.
//
// Linked with -Wl,--wrap=setvbuf -Wl,--wrap=fflush -Wl,--wrap=_Exit.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unistd.h>
#include <thread>

extern "C"
{
    int __real_setvbuf(FILE *stream, char *buffer, int mode, size_t size);
    int __real_fflush(FILE *stream);
    [[noreturn]] void __real__Exit(int code);
}

namespace
{
    constexpr size_t kBuffer = 256u * 1024u;
    char s_buffer[kBuffer];
    std::atomic<bool> s_buffered{false};

    char s_copy[kBuffer];

    // What built up, taken out under stderr's lock (a copy, microseconds) and
    // written to the card after letting go of it. fflush wrote it holding the
    // lock, and one SD write can take 50 to 240 ms: every thread that logged
    // meanwhile stopped with it, the host's main one included, which logs
    // each second. Those were the song's worst hitches ("[hitch] host 240 ms:
    // before 238", the main thread in log::write waiting on the lock;
    // build/bench, 2026-12-11). stderr is opened for appending, so a write()
    // to its descriptor lands at the end.
    std::mutex s_flushing; // one flushOut at a time: the lines stay in order

    void flushOut()
    {
        std::lock_guard hold(s_flushing);
        flockfile(stderr);
        unsigned char *const base = stderr->_bf._base;
        const size_t n = base ? static_cast<size_t>(stderr->_p - base) : 0u;
        if (n)
        {
            std::memcpy(s_copy, base, n);
            stderr->_p = base;
            stderr->_w = stderr->_bf._size;
        }
        funlockfile(stderr);
        for (size_t at = 0; at < n;)
        {
            const ssize_t wrote = write(fileno(stderr), s_copy + at, n - at);
            if (wrote <= 0)
                break;
            at += static_cast<size_t>(wrote);
        }
    }

    void flusher()
    {
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            flushOut();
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

extern "C" [[noreturn]] void __wrap__Exit(int code)
{
    if (s_buffered.load(std::memory_order_relaxed))
        flushOut();
    __real__Exit(code);
}
