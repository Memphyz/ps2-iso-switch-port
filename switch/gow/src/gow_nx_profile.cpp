// A sampling profiler for God of War on the Switch, on with GOW_NX_PROFILE=1
// (sdmc:/switch/gow/env.txt). The GH build's switch/src/nx_profile.cpp, made
// plain: a thread on core 0 above everyone's priority wakes every 2 ms and,
// for each thread nx_threads watches (the main one included), pauses it
// (svcSetThreadActivity), reads where it is (svcGetThreadContext3) and its
// callers off the frame-pointer chain, and lets it go. Every 20 s the counts
// go to profile/t<N>-<window>.txt in the working directory
// (sdmc:/switch/gow), as lines of "count pc caller caller...": offsets into
// gow.elf, for addr2line (docs/jogos/god-of-war/desempenho.md).

#include "gow_nx_io.h"
#include "nx_threads.h"
#include "runtime/ps2_perf.h"

#include <switch.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <sys/stat.h>
#include <thread>

#include "side_thread.h"
#include <unordered_map>

namespace
{
    constexpr int kDepth = 12;
    constexpr uint64_t kWindowNs = 20ull * 1000000000ull;

    void textAnchor() {}

    struct Text
    {
        uintptr_t base = 0, end = 0;
        bool in(uint64_t at) const { return at >= base && at < end; }
    };

    Text findText()
    {
        Text text;
        MemoryInfo info{};
        u32 page = 0;
        if (R_SUCCEEDED(svcQueryMemory(&info, &page, reinterpret_cast<u64>(&textAnchor))))
        {
            text.base = info.addr;
            text.end = info.addr + info.size;
        }
        return text;
    }

    std::string sample(Handle thread, const Text &text)
    {
        if (R_FAILED(svcSetThreadActivity(thread, ThreadActivity_Paused)))
            return {};
        ThreadContext ctx{};
        uint32_t chain[kDepth + 1];
        int n = 0;
        if (R_SUCCEEDED(svcGetThreadContext3(&ctx, thread)))
        {
            chain[n++] = text.in(ctx.pc.x) ? static_cast<uint32_t>(ctx.pc.x - text.base) : 0xffffffffu;
            if (text.in(ctx.lr))
                chain[n++] = static_cast<uint32_t>(ctx.lr - text.base);
            uint64_t fp = ctx.fp;
            const uint64_t sp = ctx.sp;
            for (int d = 0; d < kDepth - 1 && n < kDepth + 1 && fp >= sp && fp < sp + (8u << 20) && (fp & 7u) == 0; ++d)
            {
                const uint64_t *record = reinterpret_cast<const uint64_t *>(fp);
                const uint64_t ret = record[1];
                if (!text.in(ret))
                    break;
                const uint32_t off = static_cast<uint32_t>(ret - text.base);
                if (off != chain[n - 1])
                    chain[n++] = off;
                if (record[0] <= fp)
                    break;
                fp = record[0];
            }
        }
        svcSetThreadActivity(thread, ThreadActivity_Runnable);
        return std::string(reinterpret_cast<const char *>(chain), n * sizeof(uint32_t));
    }

    void dump(const std::unordered_map<std::string, uint32_t> &counts, const char *path)
    {
        std::string out;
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
        svcSetThreadCoreMask(CUR_THREAD_HANDLE, 0, 1u << 0);
        svcSetThreadPriority(CUR_THREAD_HANDLE, 0x20);
        mkdir("profile", 0777);
        const Text text = findText();
        const Handle self = threadGetCurHandle();
        std::fprintf(stderr, "[prof] on: every watched thread, a sample each 2 ms, written every 20 s\n");
        std::map<int, std::unordered_map<std::string, uint32_t>> counts;
        uint64_t windowStart = armTicksToNs(armGetSystemTick());
        int window = 0;
        for (;;)
        {
            svcSleepThread(2000000);
            unsigned handles[64];
            int numbers[64];
            const int count = nx_threads::watched(handles, numbers, 64);
            for (int i = 0; i < count; ++i)
            {
                if (!handles[i] || handles[i] == self)
                    continue;
                std::string key = sample(handles[i], text);
                if (!key.empty())
                    counts[numbers[i]][std::move(key)]++;
            }
            const uint64_t now = armTicksToNs(armGetSystemTick());
            if (now - windowStart < kWindowNs)
                continue;
            windowStart = now;
            for (const auto &[number, stacks] : counts)
            {
                char path[64];
                std::snprintf(path, sizeof path, "profile/t%d-%d.txt", number, window);
                dump(stacks, path);
            }
            std::fprintf(stderr, "[prof] window %d written\n", window);
            counts.clear();
            ++window;
        }
    }
}

// GOW_NX_HITCH=1 (with GOW_PERF_DIAG=1, which counts the game's flips): a trap
// for late frames. It only watches the flip count; once a frame is 45 ms old it
// samples every watched thread each 3 ms until the flip, and prints where they
// were, with the disc and card reads of that frame. Movies and loading screens
// (over 400 ms without a flip) are left out.
namespace
{
    void trap()
    {
        svcSetThreadCoreMask(CUR_THREAD_HANDLE, 0, 1u << 0);
        svcSetThreadPriority(CUR_THREAD_HANDLE, 0x20);
        const Text text = findText();
        const Handle self = threadGetCurHandle();
        const auto flips = [] { return ps2_perf::guestFlips.load(std::memory_order_relaxed); };
        uint64_t seen = flips(), at = armGetSystemTick(), reads = 0, bytes = 0, ns = 0;
        std::map<int, std::map<std::string, int>> stacks;
        std::fprintf(stderr, "[hitch] trap on: frames over 45 ms\n");
        for (;;)
        {
            svcSleepThread(stacks.empty() ? 1000000 : 3000000);
            const uint64_t now = armGetSystemTick(), ms = armTicksToNs(now - at) / 1000000u, count = flips();
            if (count != seen)
            {
                if (!stacks.empty() && ms < 400)
                {
                    std::string out;
                    char line[200];
                    std::snprintf(line, sizeof line, "[hitch] frame %llu took %llu ms; reads %llu, %llu KB, %.1f ms, worst %.1f ms (ahead so far %llu of %llu)\n",
                                  static_cast<unsigned long long>(count), static_cast<unsigned long long>(ms),
                                  static_cast<unsigned long long>(g_gowIo.reads - reads), static_cast<unsigned long long>((g_gowIo.bytes - bytes) >> 10),
                                  (g_gowIo.ns - ns) / 1e6, g_gowIo.worstNs.load() / 1e6,
                                  static_cast<unsigned long long>(g_gowIo.ahead), static_cast<unsigned long long>(g_gowIo.reads));
                    out += line;
                    for (const auto &[number, seenAt] : stacks)
                        for (const auto &[key, times] : seenAt)
                        {
                            int len = std::snprintf(line, sizeof line, "[hitch] t%d x%d", number, times);
                            const uint32_t *chain = reinterpret_cast<const uint32_t *>(key.data());
                            for (size_t i = 0; i < key.size() / sizeof(uint32_t) && i < 10; ++i)
                                len += std::snprintf(line + len, sizeof line - len, " %x", chain[i]);
                            out += line;
                            out += '\n';
                        }
                    std::fwrite(out.data(), 1, out.size(), stderr);
                }
                stacks.clear();
                seen = count;
                at = now;
                reads = g_gowIo.reads, bytes = g_gowIo.bytes, ns = g_gowIo.ns;
                g_gowIo.worstNs = 0;
                continue;
            }
            if (ms < 45 || ms >= 400)
                continue;
            unsigned handles[64];
            int numbers[64];
            const int threads = nx_threads::watched(handles, numbers, 64);
            for (int i = 0; i < threads; ++i)
                if (handles[i] && handles[i] != self)
                    if (std::string key = sample(handles[i], text); !key.empty())
                        ++stacks[numbers[i]][key];
        }
    }
}

// Before main, on its thread: the main thread counts in nx_threads' list
// (as t0) and, with GOW_NX_PROFILE=1, the sampler starts.
namespace
{
    struct Start
    {
        Start()
        {
            nx_threads::watchMain();
            const char *on = std::getenv("GOW_NX_PROFILE");
            if (on && on[0] == '1')
            {
                static Thread thread;
                startSideThread(thread, [](void *) { run(); });
            }
            const char *hitch = std::getenv("GOW_NX_HITCH");
            if (hitch && hitch[0] == '1')
            {
                static Thread thread;
                startSideThread(thread, [](void *) { trap(); });
            }
        }
    } s_start;
}
