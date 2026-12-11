// What a hitch could be waiting on, counted per thread: file I/O (newlib's
// _read_r, _write_r, _open_r, _stat_r, under every fread, ifstream and
// stat) and contended mutexes (pthread_mutex_lock under std::mutex: timed
// only when a try fails). The game's thread (nx_threads::busiest) and the
// main one each keep a running total the frame-level logs take and reset
// (a frame's own I/O and lock time); every thread adds to a per-second
// tally, logged with the clocks and the SoC's temperature by a thread of
// its own (docs/guia/09-desempenho.md).
//
// Linked with -Wl,--wrap=_read_r -Wl,--wrap=_write_r -Wl,--wrap=_open_r
// -Wl,--wrap=_stat_r -Wl,--wrap=pthread_mutex_lock.

#include "nx_diag.h"
#include "nx_disc_cache.h"

extern "C" unsigned nx_malloc_arena_mb(void);
extern "C" int nx_keep_clocks(void);
#include "nx_threads.h"

#include <switch.h>

#include <pthread.h>
#include <sys/reent.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

extern "C"
{
    _ssize_t __real__read_r(struct _reent *r, int fd, void *buf, size_t n);
    _ssize_t __real__write_r(struct _reent *r, int fd, const void *buf, size_t n);
    int __real__open_r(struct _reent *r, const char *path, int flags, int mode);
    int __real__stat_r(struct _reent *r, const char *path, struct stat *st);
    int __real_pthread_mutex_lock(pthread_mutex_t *mutex);
}

namespace
{
    uint64_t nowUs()
    {
        return armTicksToNs(armGetSystemTick()) / 1000u;
    }

    enum Who
    {
        kGame,
        kHost,
        kOther,
        kWhoCount
    };
    const char *const kWhoNames[kWhoCount] = {"game", "host", "other"};

    Who who()
    {
        const Handle self = threadGetCurHandle();
        if (self == nx_threads::busiest())
            return kGame;
        if (self == nx_threads::mainHandle())
            return kHost;
        return kOther;
    }

    struct Tally
    {
        std::atomic<uint64_t> ops{0}, bytes{0}, us{0}, worstUs{0};
    };
    enum Kind
    {
        kRead,
        kWrite,
        kOpen,
        kStat,
        kLock,
        kKindCount
    };
    const char *const kKindNames[kKindCount] = {"read", "write", "open", "stat", "lock"};

    // Per second, per thread kind and operation.
    Tally s_second[kWhoCount][kKindCount];
    // Per frame: I/O and lock time of the game's and the main thread.
    std::atomic<uint64_t> s_frameIoUs[2], s_frameIoOps[2], s_frameLockUs[2];

    // The slowest open of the second, and the slowest lock's caller.
    std::mutex s_worstMutex;
    std::string s_worstOpen;
    uint64_t s_worstOpenUs = 0;
    std::atomic<uintptr_t> s_worstLockAt{0};

    void raise(std::atomic<uint64_t> &worst, uint64_t value)
    {
        uint64_t seen = worst.load(std::memory_order_relaxed);
        while (value > seen && !worst.compare_exchange_weak(seen, value))
        {
        }
    }

    void count(Kind kind, uint64_t bytes, uint64_t us)
    {
        const Who w = who();
        Tally &t = s_second[w][kind];
        t.ops.fetch_add(1, std::memory_order_relaxed);
        t.bytes.fetch_add(bytes, std::memory_order_relaxed);
        t.us.fetch_add(us, std::memory_order_relaxed);
        raise(t.worstUs, us);
        if (w == kOther)
            return;
        if (kind == kLock)
            s_frameLockUs[w].fetch_add(us, std::memory_order_relaxed);
        else
        {
            s_frameIoUs[w].fetch_add(us, std::memory_order_relaxed);
            s_frameIoOps[w].fetch_add(1, std::memory_order_relaxed);
        }
    }

    uintptr_t textBase()
    {
        MemoryInfo info{};
        u32 page = 0;
        if (R_FAILED(svcQueryMemory(&info, &page, reinterpret_cast<u64>(&textBase))))
            return 0;
        return info.addr;
    }

    uint32_t clockMhz(PcvModuleId module)
    {
        ClkrstSession session;
        u32 hz = 0;
        if (R_SUCCEEDED(clkrstOpenSession(&session, module, 3)))
        {
            clkrstGetClockRate(&session, &hz);
            clkrstCloseSession(&session);
        }
        return hz / 1000000u;
    }

    void logger()
    {
        const uintptr_t base = textBase();
        const bool clocks = R_SUCCEEDED(clkrstInitialize());
        const bool temperature = R_SUCCEEDED(tsInitialize());
        TsSession sensor{};
        const bool session = temperature && hosversionAtLeast(10, 0, 0) &&
                             R_SUCCEEDED(tsOpenSession(&sensor, TsDeviceCode_LocationInternal));
        for (int second = 1;; ++second)
        {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            std::string line = "[diag]";
            char part[160];
            for (int w = 0; w < kWhoCount; ++w)
                for (int k = 0; k < kKindCount; ++k)
                {
                    Tally &t = s_second[w][k];
                    const uint64_t ops = t.ops.exchange(0);
                    const uint64_t bytes = t.bytes.exchange(0);
                    const uint64_t us = t.us.exchange(0);
                    const uint64_t worst = t.worstUs.exchange(0);
                    if (!ops)
                        continue;
                    std::snprintf(part, sizeof part, " %s %s %llu x %.1f ms (worst %.1f)%s", kWhoNames[w],
                                  kKindNames[k], static_cast<unsigned long long>(ops), us / 1000.0, worst / 1000.0,
                                  bytes ? (" " + std::to_string(bytes / 1024u) + " KB").c_str() : "");
                    line += part;
                    line += " |";
                }
            {
                std::lock_guard lock(s_worstMutex);
                if (s_worstOpenUs >= 5000)
                {
                    std::snprintf(part, sizeof part, " slowest open %.1f ms %s |", s_worstOpenUs / 1000.0,
                                  s_worstOpen.c_str());
                    line += part;
                }
                s_worstOpenUs = 0;
                s_worstOpen.clear();
            }
            if (const uintptr_t at = s_worstLockAt.exchange(0))
            {
                std::snprintf(part, sizeof part, " slowest lock from +0x%lx |",
                              static_cast<unsigned long>(at - base));
                line += part;
            }
            line += nx_disc_cache::stats();
            // Every second: the system sets its own clocks again when the
            // app first gets the focus, about a second into the boot, and the
            // boot's script parsing is the heaviest CPU work there is
            // (gh80s.log, 2026-12-11: 1020/307 MHz for the first 5 s).
            if (const int raised = nx_keep_clocks())
            {
                std::snprintf(part, sizeof part, " clocks raised again: %d", raised);
                line += part;
            }
            if (second % 5 == 0)
            {
                std::snprintf(part, sizeof part, " small-block arena %u MB", nx_malloc_arena_mb());
                line += part;
                if (clocks)
                {
                    std::snprintf(part, sizeof part, " clocks cpu %u gpu %u mem %u MHz", clockMhz(PcvModuleId_CpuBus),
                                  clockMhz(PcvModuleId_GPU), clockMhz(PcvModuleId_EMC));
                    line += part;
                }
                float celsius = 0.0f;
                s32 whole = 0;
                if (session ? R_SUCCEEDED(tsSessionGetTemperature(&sensor, &celsius))
                            : temperature && R_SUCCEEDED(tsGetTemperature(TsLocation_Internal, &whole)) &&
                                  ((celsius = static_cast<float>(whole)), true))
                {
                    std::snprintf(part, sizeof part, " soc %.0f C", celsius);
                    line += part;
                }
            }
            std::fprintf(stderr, "%s\n", line.c_str());
        }
    }
}

extern "C" _ssize_t __wrap__read_r(struct _reent *r, int fd, void *buf, size_t n)
{
    const uint64_t start = nowUs();
    if (long cached = 0; nx_disc_cache::read(fd, buf, n, cached))
    {
        count(kRead, cached > 0 ? static_cast<uint64_t>(cached) : 0, nowUs() - start);
        return cached;
    }
    const _ssize_t got = __real__read_r(r, fd, buf, n);
    count(kRead, got > 0 ? static_cast<uint64_t>(got) : 0, nowUs() - start);
    return got;
}

extern "C" _ssize_t __wrap__write_r(struct _reent *r, int fd, const void *buf, size_t n)
{
    const uint64_t start = nowUs();
    const _ssize_t put = __real__write_r(r, fd, buf, n);
    count(kWrite, put > 0 ? static_cast<uint64_t>(put) : 0, nowUs() - start);
    return put;
}

extern "C" int __wrap__open_r(struct _reent *r, const char *path, int flags, int mode)
{
    const uint64_t start = nowUs();
    const int fd = __real__open_r(r, path, flags, mode);
    nx_disc_cache::opened(fd, path, flags);
    const uint64_t us = nowUs() - start;
    count(kOpen, 0, us);
    if (us >= 5000 && path)
    {
        std::lock_guard lock(s_worstMutex);
        if (us > s_worstOpenUs)
        {
            s_worstOpenUs = us;
            s_worstOpen = path;
        }
    }
    return fd;
}

extern "C" int __wrap__stat_r(struct _reent *r, const char *path, struct stat *st)
{
    const uint64_t start = nowUs();
    const int result = __real__stat_r(r, path, st);
    count(kStat, 0, nowUs() - start);
    return result;
}

extern "C" int __wrap_pthread_mutex_lock(pthread_mutex_t *mutex)
{
    if (pthread_mutex_trylock(mutex) == 0)
        return 0;
    const uint64_t start = nowUs();
    const int result = __real_pthread_mutex_lock(mutex);
    const uint64_t us = nowUs() - start;
    count(kLock, 0, us);
    if (us >= 2000)
        s_worstLockAt.store(reinterpret_cast<uintptr_t>(__builtin_return_address(0)), std::memory_order_relaxed);
    return result;
}

namespace nx_diag
{
    FrameWaits take(bool game)
    {
        const int w = game ? kGame : kHost;
        return {s_frameIoUs[w].exchange(0), s_frameIoOps[w].exchange(0), s_frameLockUs[w].exchange(0)};
    }

    void start()
    {
        std::thread(logger).detach();
    }
}
