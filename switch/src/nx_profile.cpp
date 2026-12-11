// A sampling profiler, on only with profile.on in the data directory (the
// working directory: /switch/ghclassic, or an edition's own).
// A thread of its own, on core 2 above everyone's priority, wakes every
// millisecond and, for the game's thread (the busiest but the main one) and
// the main thread (the host: renderer, presents), pauses it
// (svcSetThreadActivity), reads where it is (svcGetThreadContext3) and its
// callers off the frame-pointer chain, and lets it go.
//
// Each stack is counted. Each thread's samples are also held per frame (a
// game frame from one publish to the next; a host frame from one frame()
// to the next), and those of a frame of 45 ms or more (30 a second is 33)
// are counted apart: where a hitch went. Every 30 s the counts go to
// profile/<thread>NNN.txt and profile/<thread>-slowNNN.txt as lines of
// "count pc caller caller...", offsets into ghclassic.elf for
// switch/tools/profile_report.sh to name (docs/guia/09-desempenho.md).

#include "nx_diag.h"
#include "nx_threads.h"
#include "render/frame.h"

#include <switch.h>

#include <atomic>
#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace nx_profile
{
    // Host frames begun, counted by the frontend's frame().
    std::atomic<uint64_t> hostFrames{0};
}

namespace
{
    constexpr int kDepth = 8;
    constexpr uint64_t kWindowNs = 30ull * 1000000000ull;
    constexpr uint64_t kSlowNs = 45ull * 1000000ull;

    // An address in the program, for svcQueryMemory to find its text by.
    void textAnchor() {}

    struct Text
    {
        uintptr_t base = 0;
        uintptr_t end = 0;
        bool in(uint64_t at) const { return at >= base && at < end; }
    };

    Text findText()
    {
        Text text;
        MemoryInfo info{};
        u32 page = 0;
        if (R_FAILED(svcQueryMemory(&info, &page, reinterpret_cast<u64>(&textAnchor))))
            return text;
        text.base = info.addr;
        text.end = info.addr + info.size;
        return text;
    }

    using Counts = std::unordered_map<std::string, uint32_t>;

    struct Target
    {
        const char *name;
        Handle (*handle)();
        uint64_t (*frames)();
        Counts all, slow;
        std::vector<std::string> thisFrame;
        uint64_t lastFrames = 0;
        uint64_t frameStart = 0;
        std::string slowFrames;
        uint32_t slowCount = 0, samples = 0, missed = 0;
        // Each slow frame's own samples, under a "# frame" line.
        std::string hitches;
        uint32_t hitchNumber = 0;
    };

    // One sample of `thread`: its stack as offsets, or empty.
    std::string sample(Handle thread, const Text &text)
    {
        if (R_FAILED(svcSetThreadActivity(thread, ThreadActivity_Paused)))
            return {};
        ThreadContext ctx{};
        const Result got = svcGetThreadContext3(&ctx, thread);
        uint32_t chain[kDepth + 1];
        int n = 0;
        if (R_SUCCEEDED(got))
        {
            chain[n++] = static_cast<uint32_t>(ctx.pc.x - text.base);
            if (text.in(ctx.lr))
                chain[n++] = static_cast<uint32_t>(ctx.lr - text.base);
            // Frame records: [fp] = the caller's fp, [fp + 8] = the return.
            // Read while the thread is paused, so its stack holds still.
            uint64_t fp = ctx.fp;
            const uint64_t sp = ctx.sp;
            for (int d = 0; d < kDepth - 1 && fp >= sp && fp < sp + (8u << 20) && (fp & 7u) == 0; ++d)
            {
                const uint64_t *record = reinterpret_cast<const uint64_t *>(fp);
                const uint64_t ret = record[1];
                if (!text.in(ret))
                    break;
                const uint32_t off = static_cast<uint32_t>(ret - text.base);
                if (n < kDepth + 1 && off != chain[n - 1])
                    chain[n++] = off;
                if (record[0] <= fp)
                    break;
                fp = record[0];
            }
        }
        svcSetThreadActivity(thread, ThreadActivity_Runnable);
        // Kept only after letting it go: the map allocates, and the paused
        // thread may hold the allocator's lock.
        return std::string(reinterpret_cast<const char *>(chain), n * sizeof(uint32_t));
    }

    void dump(const Counts &counts, const char *path)
    {
        std::string out;
        out.reserve(counts.size() * 48);
        char line[160];
        for (const auto &[key, count] : counts)
        {
            int len = std::snprintf(line, sizeof line, "%u", count);
            const uint32_t *chain = reinterpret_cast<const uint32_t *>(key.data());
            for (size_t i = 0; i < key.size() / sizeof(uint32_t); ++i)
                len += std::snprintf(line + len, sizeof line - len, " %x", chain[i]);
            out.append(line, len);
            out += '\n';
        }
        if (FILE *f = std::fopen(path, "wb"))
        {
            std::fwrite(out.data(), 1, out.size(), f);
            std::fclose(f);
        }
    }

    void run()
    {
        svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, 1u << 2);
        svcSetThreadPriority(CUR_THREAD_HANDLE, 0x20);
        mkdir("profile", 0777);
        const Text text = findText();
        const Handle self = threadGetCurHandle();
        std::fprintf(stderr, "[prof] on: the game and main threads, a sample each a millisecond\n");
        Target targets[2] = {
            // The game's thread is the busiest one but the main: measured
            // here once a second (nothing else calls busyLine any more, and
            // without it the game's samples were all missing).
            {"game",
             [] {
                 static uint64_t last = 0;
                 const uint64_t now = armTicksToNs(armGetSystemTick());
                 if (now - last >= 1000000000ull)
                 {
                     last = now;
                     nx_threads::busyLine();
                 }
                 return static_cast<Handle>(nx_threads::busiest());
             },
             [] { return gh2::frames().published(); }},
            {"host", [] { return static_cast<Handle>(nx_threads::mainHandle()); },
             [] { return nx_profile::hostFrames.load(std::memory_order_relaxed); }},
        };
        uint64_t windowStart = armTicksToNs(armGetSystemTick());
        int file = 0;
        for (;;)
        {
            svcSleepThread(1000000);
            const uint64_t now = armTicksToNs(armGetSystemTick());
            for (Target &t : targets)
            {
                const Handle thread = t.handle();
                if (!thread || thread == self)
                    continue;
                std::string key = sample(thread, text);
                if (key.empty())
                    ++t.missed;
                else
                {
                    ++t.samples;
                    t.all[key]++;
                    t.thisFrame.push_back(std::move(key));
                }
                const uint64_t frames = t.frames();
                if (frames == t.lastFrames)
                    continue;
                const uint64_t took = now - t.frameStart;
                const bool game = &t == &targets[0];
                const nx_diag::FrameWaits waits = game ? nx_diag::take(true) : nx_diag::FrameWaits{};
                if (t.frameStart && took >= kSlowNs)
                {
                    for (const std::string &k : t.thisFrame)
                        t.slow[k]++;
                    ++t.hitchNumber;
                    if (game)
                        std::fprintf(stderr,
                                     "[hitch] game %.1f ms: io %.1f ms (%llu), locks %.1f ms, %zu samples "
                                     "(%s-hitch%03d.txt #%u)\n",
                                     took / 1.0e6, waits.ioUs / 1000.0, static_cast<unsigned long long>(waits.ioOps),
                                     waits.lockUs / 1000.0, t.thisFrame.size(), t.name, file, t.hitchNumber);
                    {
                        if (t.hitches.size() < (4u << 20))
                        {
                            t.hitches += "# " + std::to_string(t.hitchNumber) + " " + std::to_string(took / 1000000u) + " ms\n";
                            for (const std::string &k : t.thisFrame)
                            {
                                t.hitches += "1";
                                const uint32_t *chain = reinterpret_cast<const uint32_t *>(k.data());
                                char hex[12];
                                for (size_t i = 0; i < k.size() / sizeof(uint32_t); ++i)
                                {
                                    std::snprintf(hex, sizeof hex, " %x", chain[i]);
                                    t.hitches += hex;
                                }
                                t.hitches += "\n";
                            }
                        }
                    }
                    ++t.slowCount;
                    if (t.slowFrames.size() < 400)
                        t.slowFrames += " " + std::to_string(took / 1000000u);
                }
                t.thisFrame.clear();
                t.lastFrames = frames;
                t.frameStart = now;
            }
            if (now - windowStart < kWindowNs)
                continue;
            windowStart = now;
            // The dump at a priority under the audio thread's (0x28, the same
            // core): at the sampling one it held the audio off long enough to
            // restart the device. And a frame it spans is not measured.
            svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2C);
            for (Target &t : targets)
            {
                char path[64];
                std::snprintf(path, sizeof path, "profile/%s%03d.txt", t.name, file);
                dump(t.all, path);
                std::fprintf(stderr, "[prof] %s: %u samples, %u missed\n", path, t.samples, t.missed);
                if (t.slowCount)
                {
                    std::snprintf(path, sizeof path, "profile/%s-slow%03d.txt", t.name, file);
                    dump(t.slow, path);
                    std::fprintf(stderr, "[prof] %s: %u frames of 45 ms or more, ms:%s\n", path, t.slowCount,
                                 t.slowFrames.c_str());
                }
                if (!t.hitches.empty())
                {
                    std::snprintf(path, sizeof path, "profile/%s-hitch%03d.txt", t.name, file);
                    if (FILE *out = std::fopen(path, "wb"))
                    {
                        std::fwrite(t.hitches.data(), 1, t.hitches.size(), out);
                        std::fclose(out);
                    }
                    t.hitches.clear();
                }
                t.all.clear();
                t.slow.clear();
                t.slowFrames.clear();
                t.slowCount = t.samples = t.missed = 0;
            }
            svcSetThreadPriority(CUR_THREAD_HANDLE, 0x20);
            for (Target &t : targets)
            {
                t.thisFrame.clear();
                t.frameStart = 0;
            }
            ++file;
        }
    }
}

namespace nx_profile
{
    void start()
    {
        if (access("profile.on", F_OK) != 0)
            return;
        std::thread(run).detach();
    }
}
