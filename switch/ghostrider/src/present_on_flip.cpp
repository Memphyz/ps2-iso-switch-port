// Takes a new frame from the GS only when the game flips, off the host's
// thread.
//
// The host window latched the GS's frame once per guest VBlank
// (gs_host_present.cpp, needsLatch). With RAM presentation every latch costs
// the GS thread a compose, a readback and a copy, and the host two copies and
// an upload; in gameplay the game flips 8-15 times a second, so most of the
// ~45 latches a second fetched the same picture again. And a latch
// (GS::latchHostPresentationFrame) flushes the GS's command queue and waits
// for it: the host's frame rate was tied to how deep that queue is, so a
// deeper queue (more overlap between the GS stages) left the screen at 9 Hz.
//
// Here a presenter thread does the real latches, and the host's call
// (-Wl,--wrap) returns at once: the host then copies whatever frame the
// presenter latched last (copyLatchedHostPresentationFrame). The presenter
// latches:
//
// - when the game flips (gow_logic_present.h counts flips once enabled,
//   which this file does; the upstream uses it for its experimental high
//   logic rate);
// - once more ~20 ms after a flip: the asynchronous readback
//   (gs_readback.cpp) hands back the frame before, so the flip's own picture
//   arrives with the next latch;
// - every ~16 ms while the game has not flipped for 300 ms: the movies and
//   the loading screens draw without the flip function.
//
// After each latch it bumps the host's token (the same flip count), so the
// host copies and uploads the new frame.
//
// GOW_PRESENT_ON_FLIP=0 turns all of it off (a latch every VBlank on the
// host's thread, as upstream); GOW_PRESENT_ASYNC=0 keeps the latches on the
// host's thread, paced by flips.

#include "runtime/gow_logic_present.h"
#include "runtime/gs/gs_host_present.h"

#include <switch.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>

#include "side_thread.h"

class GS;
extern "C" void __real__ZN2GS26latchHostPresentationFrameEv(GS *gs);

namespace
{
    bool setting(const char *name)
    {
        const char *v = std::getenv(name);
        return !(v && v[0] == '0');
    }

    const bool s_onFlip = setting("GOW_PRESENT_ON_FLIP");
    const bool s_async = s_onFlip && setting("GOW_PRESENT_ASYNC");
    std::atomic<GS *> s_gs{nullptr};
    // flips the presenter itself added, to tell the game's flips apart
    std::atomic<uint64_t> s_own{0};
    // set once the runtime reports asynchronous presentations (switch/gow/patches/async-ram-present.patch)
    std::atomic<bool> s_readyHook{false};
    // GOW_PRESENT_DIAG: when the presenter last queued a presentation, and how long the frames took to come back
    std::atomic<uint64_t> s_lastLatch{0};
    std::atomic<uint64_t> s_readySum{0}, s_readyCount{0}, s_readyWorst{0};

    void bumpHostToken()
    {
        s_own.fetch_add(1, std::memory_order_relaxed);
        gow_logic_present::flips.fetch_add(1, std::memory_order_release);
    }

    void run()
    {
        using namespace gow_logic_present;
        // the game's flips so far: the count minus our own bumps
        const auto gameFlips = [] {
            return flips.load(std::memory_order_acquire) - s_own.load(std::memory_order_relaxed);
        };
        uint64_t seen = gameFlips();
        uint64_t lastReal = armGetSystemTick();
        bool followUp = false;
        const auto ms = [](uint64_t ticks) { return armTicksToNs(ticks) / 1000000u; };
        for (;;)
        {
            // gowInstallLogicRate stores false at start-up: assert it again
            if (!enabled.load(std::memory_order_relaxed))
                enabled.store(true, std::memory_order_relaxed);
            svcSleepThread(followUp ? 20000000 : (s_async ? 2000000 : 16000000));
            const uint64_t now = armGetSystemTick();
            const uint64_t game = gameFlips();
            bool latch = false;
            if (game != seen)
            {
                seen = game;
                lastReal = now;
                static const bool follow = [] {
                    const char *v = std::getenv("GOW_PRESENT_FOLLOWUP");
                    return !v || v[0] != '0';
                }();
                followUp = follow;
                latch = s_async; // the host latches on the game's flip by itself otherwise
            }
            else if (followUp || ms(now - lastReal) >= 300)
            {
                if (!followUp)
                    svcSleepThread(14000000); // with the 2 ms above, about one VBlank
                followUp = false;
                latch = true;
            }
            if (!latch)
                continue;
            if (s_async)
            {
                GS *gs = s_gs.load(std::memory_order_acquire);
                if (!gs)
                    continue;
                const uint64_t t0 = armGetSystemTick();
                s_lastLatch.store(t0, std::memory_order_relaxed);
                __real__ZN2GS26latchHostPresentationFrameEv(gs);
                // GOW_PRESENT_DIAG=1: how long a latch takes, which is how far
                // the GS's queue runs behind the game (it waits for the queue)
                static const bool diag = std::getenv("GOW_PRESENT_DIAG") != nullptr;
                if (diag)
                {
                    static uint64_t sum = 0, worst = 0, count = 0, since = 0;
                    const uint64_t t1 = armGetSystemTick();
                    const uint64_t took = armTicksToNs(t1 - t0) / 1000u;
                    sum += took, ++count;
                    worst = took > worst ? took : worst;
                    if (!since)
                        since = t1;
                    if (armTicksToNs(t1 - since) >= 5000000000ull)
                    {
                        std::fprintf(stderr, "[present] latches=%llu mean_ms=%.1f worst_ms=%.1f\n", (unsigned long long)count,
                                     sum / 1000.0 / count, worst / 1000.0);
                        const uint64_t rc = s_readyCount.exchange(0), rs = s_readySum.exchange(0), rw = s_readyWorst.exchange(0);
                        if (rc)
                            std::fprintf(stderr, "[present] frames back=%llu latency_mean_ms=%.1f worst_ms=%.1f\n",
                                         (unsigned long long)rc, rs / 1000.0 / rc, rw / 1000.0);
                        sum = worst = count = 0;
                        since = t1;
                    }
                }
            }
            // with GOW_ASYNC_PRESENT=1 the frame arrives later, and gow_switch_present_ready bumps the token then
            if (!s_readyHook.load(std::memory_order_relaxed))
                bumpHostToken();
        }
    }

    struct Start
    {
        Start()
        {
            if (!s_onFlip)
                return;
            static Thread thread;
            startSideThread(thread, [](void *) { run(); });
        }
    } s_start;
}

extern "C" void __wrap__ZN2GS26latchHostPresentationFrameEv(GS *gs)
{
    if (!s_async)
    {
        __real__ZN2GS26latchHostPresentationFrameEv(gs);
        return;
    }
    // the first call gives the presenter its GS and latches once here, so the
    // host has a frame from the start
    if (!s_gs.exchange(gs, std::memory_order_acq_rel))
        __real__ZN2GS26latchHostPresentationFrameEv(gs);
}

// GS::usesSharedPresentation takes the backend's lifetime mutex, which the
// presenter's latch holds across the whole (blocking) Present: asked by the
// host every frame, it put the host back behind the GS's queue. With RAM
// presentation (PS2X_GS_DIRECT_PRESENT=0, the Switch's default) the answer
// never changes: ask once, then answer from the cache.
extern "C" bool __real__ZNK2GS22usesSharedPresentationEv(const GS *gs);
extern "C" bool __wrap__ZNK2GS22usesSharedPresentationEv(const GS *gs)
{
    static std::atomic<int> cached{-1};
    if (!s_async)
        return __real__ZNK2GS22usesSharedPresentationEv(gs);
    int value = cached.load(std::memory_order_relaxed);
    if (value < 0)
    {
        value = __real__ZNK2GS22usesSharedPresentationEv(gs) ? 1 : 0;
        cached.store(value, std::memory_order_relaxed);
    }
    return value != 0;
}

// Called by the GS worker when an asynchronous RAM presentation stored its
// frame (switch/gow/patches/async-ram-present.patch): the host copies it.
extern "C" void gow_switch_present_ready()
{
    s_readyHook.store(true, std::memory_order_relaxed);
    if (const uint64_t at = s_lastLatch.load(std::memory_order_relaxed))
    {
        const uint64_t us = armTicksToNs(armGetSystemTick() - at) / 1000u;
        s_readySum.fetch_add(us, std::memory_order_relaxed);
        s_readyCount.fetch_add(1, std::memory_order_relaxed);
        if (us > s_readyWorst.load(std::memory_order_relaxed))
            s_readyWorst.store(us, std::memory_order_relaxed);
    }
    bumpHostToken();
}

// The host drew the screen at every VBlank, 60 times a second, whether the
// game had a new frame or not: at 30 frames a second half of its GPU work
// (the upscale, FXAA) drew the same picture again, and in scenes that fill
// the GPU (the hydras' water spray) the frames came late to the screen.
// Here it waits for a frame the GPU has finished (gs_readback.cpp) and draws
// once for it; after 50 ms without one it draws anyway. The controller is
// still read every 8 ms. GOW_PRESENT_ONCE=0 turns it off.
extern "C" int gow_gs_frame_ready();
extern "C" GSHostPresentation::View
__real__ZN18GSHostPresentation11renderFrameER2GSmRKSt8functionIFvvEE(GSHostPresentation *self, GS &gs, uint64_t tick,
                                                                     const std::function<void()> &overlay);
extern "C" GSHostPresentation::View
__wrap__ZN18GSHostPresentation11renderFrameER2GSmRKSt8functionIFvvEE(GSHostPresentation *self, GS &gs, uint64_t tick,
                                                                     const std::function<void()> &overlay)
{
    static const bool once = s_async && setting("GOW_PRESENT_ONCE");
    if (once)
    {
        const uint64_t start = armGetSystemTick();
        uint64_t polled = start;
        for (;;)
        {
            const int ready = gow_gs_frame_ready();
            if (ready > 0)
                bumpHostToken(); // so that the host looks: the flip's own bump may have come before the GPU was done
            if (ready != 0)
                break;
            const uint64_t now = armGetSystemTick();
            if (armTicksToNs(now - start) >= 50000000ull)
                break;
            if (armTicksToNs(now - polled) >= 8000000ull)
            {
                PollInputEvents();
                polled = now;
            }
            svcSleepThread(500000);
        }
    }
    return __real__ZN18GSHostPresentation11renderFrameER2GSmRKSt8functionIFvvEE(self, gs, tick, overlay);
}
