// Counters on what may slow or stall the EE scheduler on the Switch, read
// each second by the frontend's log (switch/src/host/nx_frontend.cpp):
//
// - C++ throws: the scheduler moves between guest threads by throwing
//   (EeDispatcherTransfer), 14 us each here (docs/guia/03-sondagem.md).
// - Timed condition waits: the scheduler paces the guest with
//   condition_variable::wait_until, which libstdc++ turns into
//   pthread_cond_timedwait on the realtime clock. How long each was asked to
//   wait against how long it took tells an oversleeping wait.
//
// Linked with -Wl,--wrap=__cxa_throw -Wl,--wrap=pthread_cond_timedwait.

#include "nx_trace.h"

#include <atomic>
#include <cstdint>
#include <ctime>
#include <pthread.h>
#include <switch.h>
#include <unwind.h>

#include <cstdio>
#include <cstring>
#include <mutex>

namespace
{
    // Audio: what the synth hands SDL (host/audio.cpp's pull, once a device
    // period), and how long it takes between hand-offs.
    std::atomic<uint64_t> s_audioPuts{0};
    std::atomic<uint64_t> s_audioFrames{0};
    std::atomic<int64_t> s_audioWorstGapUs{0};
    std::atomic<int64_t> s_audioLastUs{0};

    std::atomic<uint64_t> s_throws{0};
    std::atomic<uint64_t> s_waits{0};
    std::atomic<uint64_t> s_waitsTimedOut{0};
    std::atomic<int64_t> s_askedUs{0};
    std::atomic<int64_t> s_tookUs{0};
    std::atomic<int64_t> s_worstOverUs{0};

    // Per waiting thread: how long it waited this second, and where the
    // longest wait came from (return addresses, as offsets into the .elf).
    struct WaitTally
    {
        uint32_t handle = 0;
        uint64_t waits = 0;
        int64_t tookUs = 0;
        int64_t longestUs = 0;
        uintptr_t where[8] = {};
        int depth = 0;
    };
    std::mutex s_waitersMutex;
    WaitTally s_waiters[8];

    struct Walk
    {
        uintptr_t *out;
        int size;
        int count;
    };

    _Unwind_Reason_Code step(_Unwind_Context *context, void *arg)
    {
        Walk &walk = *static_cast<Walk *>(arg);
        if (walk.count >= walk.size)
            return _URC_END_OF_STACK;
        walk.out[walk.count++] = _Unwind_GetIP(context);
        return _URC_NO_REASON;
    }

    uintptr_t moduleBase()
    {
        MemoryInfo info{};
        u32 page = 0;
        if (R_FAILED(svcQueryMemory(&info, &page, reinterpret_cast<u64>(&moduleBase))))
            return 0;
        return info.addr;
    }

    void noteWait(int64_t took)
    {
        const uint32_t handle = threadGetCurHandle();
        uintptr_t where[8] = {};
        int depth = 0;
        const std::lock_guard lock(s_waitersMutex);
        WaitTally *slot = nullptr;
        for (WaitTally &w : s_waiters)
            if (w.handle == handle || w.handle == 0)
            {
                slot = &w;
                break;
            }
        if (!slot)
            return;
        slot->handle = handle;
        ++slot->waits;
        slot->tookUs += took;
        if (took > slot->longestUs)
        {
            Walk walk{where, 8, 0};
            _Unwind_Backtrace(step, &walk);
            depth = walk.count;
            slot->longestUs = took;
            std::memcpy(slot->where, where, sizeof where);
            slot->depth = depth;
        }
    }

    int64_t nowUs(clockid_t clock)
    {
        timespec t{};
        clock_gettime(clock, &t);
        return static_cast<int64_t>(t.tv_sec) * 1000000 + t.tv_nsec / 1000;
    }
}

extern "C"
{
    struct SDL_AudioStream;
    bool __real_SDL_PutAudioStreamData(SDL_AudioStream *, const void *, int);

    bool __wrap_SDL_PutAudioStreamData(SDL_AudioStream *stream, const void *buf, int len)
    {
        const int64_t now = nowUs(CLOCK_MONOTONIC);
        const int64_t last = s_audioLastUs.exchange(now);
        if (last != 0)
        {
            const int64_t gap = now - last;
            int64_t worst = s_audioWorstGapUs.load(std::memory_order_relaxed);
            while (gap > worst && !s_audioWorstGapUs.compare_exchange_weak(worst, gap))
            {
            }
        }
        s_audioPuts.fetch_add(1, std::memory_order_relaxed);
        s_audioFrames.fetch_add(static_cast<uint64_t>(len) / 8u, std::memory_order_relaxed);
        return __real_SDL_PutAudioStreamData(stream, buf, len);
    }

    void __real___cxa_throw(void *, void *, void (*)(void *));

    void __wrap___cxa_throw(void *object, void *type, void (*destroy)(void *))
    {
        s_throws.fetch_add(1, std::memory_order_relaxed);
        __real___cxa_throw(object, type, destroy);
        __builtin_unreachable();
    }

    int __real_pthread_cond_timedwait(pthread_cond_t *, pthread_mutex_t *, const timespec *);

    int __wrap_pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const timespec *abstime)
    {
        const int64_t start = nowUs(CLOCK_REALTIME);
        const int64_t asked = abstime ? static_cast<int64_t>(abstime->tv_sec) * 1000000 + abstime->tv_nsec / 1000 - start : 0;
        const int64_t steady0 = nowUs(CLOCK_MONOTONIC);
        const int result = __real_pthread_cond_timedwait(cond, mutex, abstime);
        const int64_t took = nowUs(CLOCK_MONOTONIC) - steady0;
        s_waits.fetch_add(1, std::memory_order_relaxed);
        noteWait(took);
        if (result != 0)
        {
            s_waitsTimedOut.fetch_add(1, std::memory_order_relaxed);
            s_askedUs.fetch_add(asked > 0 ? asked : 0, std::memory_order_relaxed);
            s_tookUs.fetch_add(took, std::memory_order_relaxed);
            const int64_t over = took - (asked > 0 ? asked : 0);
            int64_t worst = s_worstOverUs.load(std::memory_order_relaxed);
            while (over > worst && !s_worstOverUs.compare_exchange_weak(worst, over))
            {
            }
        }
        return result;
    }
}

namespace nx_trace
{
    Counters take()
    {
        Counters c;
        c.throws = s_throws.exchange(0);
        c.audioPuts = s_audioPuts.exchange(0);
        c.audioFrames = s_audioFrames.exchange(0);
        c.audioWorstGapUs = s_audioWorstGapUs.exchange(0);
        c.waits = s_waits.exchange(0);
        c.waitsTimedOut = s_waitsTimedOut.exchange(0);
        c.askedUs = s_askedUs.exchange(0);
        c.tookUs = s_tookUs.exchange(0);
        c.worstOverUs = s_worstOverUs.exchange(0);
        const uintptr_t base = moduleBase();
        const std::lock_guard lock(s_waitersMutex);
        for (WaitTally &w : s_waiters)
        {
            if (w.handle == 0 || w.waits == 0)
                continue;
            char line[512];
            int n = std::snprintf(line, sizeof line, "[nx] waiter %08x: %llu waits, %lld us, longest %lld us at",
                                  w.handle, static_cast<unsigned long long>(w.waits), static_cast<long long>(w.tookUs),
                                  static_cast<long long>(w.longestUs));
            for (int i = 0; i < w.depth && n < static_cast<int>(sizeof line) - 24; ++i)
                n += std::snprintf(line + n, sizeof line - n, " +0x%lx", static_cast<unsigned long>(w.where[i] - base));
            c.waiters += line;
            c.waiters += '\n';
            w.waits = 0;
            w.tookUs = 0;
            w.longestUs = 0;
            w.depth = 0;
        }
        return c;
    }
}

// SDL's audio device thread is a plain pthread: priority 0x2C on the
// process's default core, as the game's own threads, and Horizon does not
// time-slice threads of one priority. When one of those spun, the device
// thread never ran again and the sound stopped for good (some runs, not
// others). Its callback, on its first call, moves the thread to core 2 at
// a priority above the game's; the callback itself is short. A callback
// that is entered and does not come back shows in the log as stuck.
// Linked with -Wl,--wrap=SDL_OpenAudioDeviceStream.
extern "C"
{
    struct SDL_AudioStream;
    struct SDL_AudioSpec;
    typedef void (*NxAudioCallback)(void *, SDL_AudioStream *, int, int);
    SDL_AudioStream *__real_SDL_OpenAudioDeviceStream(uint32_t, const SDL_AudioSpec *, NxAudioCallback, void *);
}

namespace
{
    NxAudioCallback s_pullReal = nullptr;
    std::atomic<int64_t> s_pullEnteredUs{0};

    void pullTrampoline(void *user, SDL_AudioStream *stream, int additional, int total)
    {
        static bool moved = false;
        if (!moved)
        {
            moved = true;
            const Result core = svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, 1u << 2);
            const Result priority = svcSetThreadPriority(CUR_THREAD_HANDLE, 0x28);
            std::fprintf(stderr, "[audio] device thread to core 2 (%x), priority 0x28 (%x)\n",
                         static_cast<unsigned>(core), static_cast<unsigned>(priority));
        }
        s_pullEnteredUs.store(nowUs(CLOCK_MONOTONIC), std::memory_order_relaxed);
        s_pullReal(user, stream, additional, total);
        s_pullEnteredUs.store(0, std::memory_order_relaxed);
    }
}

extern "C" SDL_AudioStream *__wrap_SDL_OpenAudioDeviceStream(uint32_t device, const SDL_AudioSpec *spec,
                                                             NxAudioCallback callback, void *user)
{
    if (!callback)
        return __real_SDL_OpenAudioDeviceStream(device, spec, callback, user);
    s_pullReal = callback;
    return __real_SDL_OpenAudioDeviceStream(device, spec, pullTrampoline, user);
}

namespace nx_trace
{
    int64_t audioStuckMs()
    {
        const int64_t entered = s_pullEnteredUs.load(std::memory_order_relaxed);
        return entered ? (nowUs(CLOCK_MONOTONIC) - entered) / 1000 : 0;
    }
}

// SDL's Switch audio (SDL_switchaudio.c) keeps two wave buffers and, after
// queueing one, loops on audrenWaitFrame until the renderer reports it
// playing. Some runs the sound stopped for good partway through a song,
// with the callback not stuck in it but never called again: the device
// thread looping there for a buffer that would never play. This watches
// that loop: past 200 ms of waits with no buffer queued, the voice is
// stopped, every buffer it had marked done, and the last one queued again
// with the voice started, which lets either of SDL's loops out (its
// buffer is then playing, or done). Logged as "[audio] device restarted".
// Linked with -Wl,--wrap=audrvVoiceAddWaveBuf -Wl,--wrap=audrenWaitFrame.
extern "C"
{
    bool __real_audrvVoiceAddWaveBuf(AudioDriver *d, int id, AudioDriverWaveBuf *wavebuf);
    void __real_audrenWaitFrame(void);
}

namespace
{
    AudioDriver *s_audioDriver = nullptr;
    AudioDriverWaveBuf *s_audioBufs[4] = {};
    AudioDriverWaveBuf *s_audioLast = nullptr;
    int s_audioVoice = 0;
    int s_audioWaitsInRow = 0;
    std::atomic<uint32_t> s_audioRestarts{0};

    // The renderer's frame is 5 ms.
    constexpr int kStuckWaits = 40;
}

extern "C" bool __wrap_audrvVoiceAddWaveBuf(AudioDriver *d, int id, AudioDriverWaveBuf *wavebuf)
{
    s_audioDriver = d;
    s_audioVoice = id;
    s_audioLast = wavebuf;
    s_audioWaitsInRow = 0;
    for (AudioDriverWaveBuf *&slot : s_audioBufs)
        if (slot == wavebuf || !slot)
        {
            slot = wavebuf;
            break;
        }
    return __real_audrvVoiceAddWaveBuf(d, id, wavebuf);
}

extern "C" void __wrap_audrenWaitFrame(void)
{
    __real_audrenWaitFrame();
    if (!s_audioDriver || ++s_audioWaitsInRow < kStuckWaits)
        return;
    s_audioWaitsInRow = 0;
    const uint32_t drops = audrvVoiceGetVoiceDropsCount(s_audioDriver, s_audioVoice);
    audrvVoiceStop(s_audioDriver, s_audioVoice);
    for (AudioDriverWaveBuf *buf : s_audioBufs)
        if (buf)
            buf->state = AudioDriverWaveBufState_Done;
    if (s_audioLast)
        __real_audrvVoiceAddWaveBuf(s_audioDriver, s_audioVoice, s_audioLast);
    audrvVoiceStart(s_audioDriver, s_audioVoice);
    const uint32_t n = s_audioRestarts.fetch_add(1) + 1;
    std::fprintf(stderr, "[audio] device restarted (%u so far): no buffer played in 200 ms, voice drops %u\n", n,
                 drops);
}
