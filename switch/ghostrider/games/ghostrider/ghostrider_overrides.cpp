// Ghost Rider overrides (SLUS-21306 v1.01, SHA-1 727134733512c3c03c7a3f87a7094082330a90c5). The addresses are only valid
// for that ELF. Pad script and diagnostics follow upstream/GoW2-nativo-PS2/overrides/gow2_overrides.cpp (GPL-3.0).
#include "game_overrides.h"
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "ps2_stubs.h"
#include "runtime/ee_scheduler.h"
#include "runtime/gs/gs_display.h"
#include <ps2_recompiled_functions.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{
    // ---- Scripted pad: GR_PAD_SCRIPT, seconds since the first pad read ----
    //   "T:button" press at T (0.3 s); "T1-T2/P:button" press every P seconds; "T1-T2:button" hold
    // Buttons: start select x o sq tri up down left right l1 r1 l2 r2; left stick lup ldown lleft lright; right stick
    // rup rdown rleft rright.
    struct PadPress
    {
        double from = 0.0, to = 0.0, period = 0.0;
        uint32_t mask = 0u;
    };

    constexpr std::pair<const char *, uint32_t> kButtons[] = {
        {"select", 0x0001}, {"start", 0x0008}, {"up", 0x0010}, {"right", 0x0020}, {"down", 0x0040}, {"left", 0x0080},
        {"l2", 0x0100}, {"r2", 0x0200}, {"l1", 0x0400}, {"r1", 0x0800}, {"tri", 0x1000}, {"o", 0x2000}, {"x", 0x4000},
        {"sq", 0x8000}, {"lup", 0x10000}, {"ldown", 0x20000}, {"lleft", 0x40000}, {"lright", 0x80000},
        {"rup", 0x100000}, {"rdown", 0x200000}, {"rleft", 0x400000}, {"rright", 0x800000}};

    std::vector<PadPress> parsePadScript(const char *text)
    {
        std::vector<PadPress> presses;
        std::string item;
        for (const char *c = text;; ++c)
        {
            if (*c != ',' && *c != '\0')
            {
                item.push_back(*c);
                continue;
            }
            if (const size_t colon = item.find(':'); colon != std::string::npos)
            {
                PadPress press;
                char *end = nullptr;
                press.from = press.to = std::strtod(item.c_str(), &end);
                if (end && *end == '-')
                    press.to = std::strtod(end + 1, &end);
                if (end && *end == '/')
                    press.period = std::strtod(end + 1, &end);
                for (const auto &[button, mask] : kButtons)
                    if (item.compare(colon + 1u, std::string::npos, button) == 0)
                        press.mask = mask;
                if (press.mask != 0u)
                    presses.push_back(press);
            }
            item.clear();
            if (*c == '\0')
                return presses;
        }
    }

    uint32_t scriptedButtons()
    {
        static const char *text = std::getenv("GR_PAD_SCRIPT");
        if (!text)
            return 0u;
        static const std::vector<PadPress> presses = parsePadScript(text);
        static const auto start = std::chrono::steady_clock::now();
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        constexpr double kHold = 0.3;
        uint32_t pressed = 0u;
        for (const PadPress &press : presses)
        {
            if (now < press.from || now > press.to + kHold)
                continue;
            const double into = now - press.from;
            const bool held = press.period <= 0.0 && press.to > press.from;
            const double phase = press.period > 0.0 ? into - press.period * static_cast<long>(into / press.period) : into;
            if (held || phase < kHold)
                pressed |= press.mask;
        }
        static uint32_t last = 0u;
        if (pressed != last)
            std::fprintf(stderr, "[gr-pad] t=%.1f s buttons=%06x\n", now, pressed);
        last = pressed;
        return pressed;
    }

    // 0x316F90 int scePadRead(port, slot, u8 *data): data[2..3] buttons (active low), [4..7] RX RY LX LY
    void padRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t port = GPR_U32(ctx, 4), address = GPR_U32(ctx, 6) & 0x01FFFFFFu, ra = GPR_U32(ctx, 31);
        ps2_stubs::scePadRead(rdram, ctx, runtime);
        ctx->pc = ra;
        const uint32_t scripted = port == 0u ? scriptedButtons() : 0u;
        if (scripted == 0u || address + 32u > 0x02000000u)
            return;
        uint8_t *data = rdram + address;
        data[2] &= static_cast<uint8_t>(~scripted);
        data[3] &= static_cast<uint8_t>(~(scripted >> 8));
        const auto axis = [&](uint8_t &value, uint32_t low, uint32_t high)
        {
            if (scripted & low) value = 0;
            if (scripted & high) value = 255;
        };
        axis(data[7], 0x10000u, 0x20000u);
        axis(data[6], 0x40000u, 0x80000u);
        axis(data[5], 0x100000u, 0x200000u);
        axis(data[4], 0x400000u, 0x800000u);
    }

    // 0x39CD78 isceSifSendCmd: the same arguments as sceSifSendCmd, which the runtime handles natively
    void isifSendCmd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t ra = GPR_U32(ctx, 31);
        ps2_stubs::sceSifSendCmd(rdram, ctx, runtime);
        ctx->pc = ra;
    }

    // 0x399FC0 EndOfHeap(): the game's malloc grows with sbrk up to here. The runtime answers with the limit of its own
    // private heap; on the console it is the base of the main stack (crt0 asks for the top 256 KB of RAM).
    void endOfHeap(uint8_t *, R5900Context *ctx, PS2Runtime *)
    {
        SET_GPR_U32(ctx, 2, 0x02000000u - 0x00040000u);
        ctx->pc = GPR_U32(ctx, 31);
    }

    // ---- The frame ----

    PS2Runtime::RecompiledFunction g_frame, g_vblank;
    uint64_t g_nextFrame = 0;

    uint64_t framePeriod()
    {
        static const uint64_t cycles = [] {
            const char *v = std::getenv("GOW_FRAME_CAP");
            const long fps = v ? std::strtol(v, nullptr, 10) : 0;
            return fps > 0 ? EeScheduler::kEeClockHz / static_cast<uint64_t>(fps) : 0ull;
        }();
        return cycles;
    }

    // ---- Reaching any part of the game for a test ----

    // 0x2441D0 reads "<zone> <start point>" from start.cfg, which is not on the disc: the game then opens the menu.
    // GR_START=<zone>[ <start point>] answers for it. The zones are the names without extension in GR.ARC: 1_1 to 1_7,
    // 1B_1 (bike), 1_Boss, ... 5_Boss.
    void startConfig(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        static const std::string text = std::getenv("GR_START");
        constexpr uint32_t kText = 0x000FF100u; // free RAM over the private heap
        const size_t space = text.find(' ');
        const std::string zone = text.substr(0, space), point = space == std::string::npos ? "" : text.substr(space + 1u);
        std::memcpy(rdram + kText, zone.c_str(), zone.size() + 1u);
        std::memcpy(rdram + kText + 0x80u, point.c_str(), point.size() + 1u);
        const uint32_t zoneAt = kText, pointAt = point.empty() ? 0u : kText + 0x80u;
        std::memcpy(rdram + (GPR_U32(ctx, 4) & 0x01FFFFFFu), &zoneAt, 4u);
        std::memcpy(rdram + (GPR_U32(ctx, 5) & 0x01FFFFFFu), &pointAt, 4u);
        std::fprintf(stderr, "[gr-start] zone %s, point '%s'\n", zone.c_str(), point.c_str());
        ctx->pc = GPR_U32(ctx, 31);
    }

    // GR_CHEATS=<n>,<n>: switches of the game's own cheat table at 0x3A63C0 (24 bytes each, on/off at +8), which it applies
    // when a zone loads. 0 one hit kill, 1 invincibility, 2 double speed, 5 enemy poison, 7 infinite link, 9 infinite penance.
    void applyCheats(uint8_t *rdram)
    {
        static const char *const list = std::getenv("GR_CHEATS");
        for (const char *cursor = list; cursor && *cursor;)
        {
            char *end = nullptr;
            const uint32_t index = static_cast<uint32_t>(std::strtoul(cursor, &end, 10)), on = 1u;
            if (index < 19u)
                std::memcpy(rdram + 0x003A63C0u + index * 24u + 8u, &on, 4u);
            cursor = (end && *end == ',') ? end + 1 : nullptr;
        }
    }

    // 0x244788, once per frame. GOW_CLOCK_CATCHUP=1 brings the guest clock level with the host's: on a host slower than
    // the counted cycles the game ran in slow motion and the sound starved. GOW_FRAME_CAP=<fps> paces the frames.
    // delayCurrent does not return: the thread resumes at ctx->pc, this same entry.
    void frame(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        applyCheats(rdram);
        static const bool catchUp = [] { const char *v = std::getenv("GOW_CLOCK_CATCHUP"); return v && v[0] == '1'; }();
        if (ctx->pc == 0x00244788u && (ctx->cop0_status & 0x10000u) != 0u)
        {
            EeScheduler &scheduler = runtime->eeScheduler();
            if (catchUp && scheduler.catchUpToHost(EeScheduler::kEeClockHz / 60u) != 0u)
                scheduler.delayCurrent(1u);
            if (const uint64_t step = framePeriod())
            {
                const uint64_t now = scheduler.currentEeCycle();
                if (g_nextFrame != 0 && now < g_nextFrame)
                    scheduler.delayCurrent(g_nextFrame - now);
                g_nextFrame = (g_nextFrame != 0 && now < g_nextFrame + step) ? g_nextFrame + step : now + step;
            }
            runtime->memory().gsDisplayStore(0u, 0u); // patches/zz-gr-pipelined.patch: waits for the frame before
        }
        g_frame(rdram, ctx, runtime);
    }

    // 0x2F3C28, RenderWare's VBlank handler: shows the frame when [gp-0x6C51] asks for it, and clears the request
    void vblank(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        constexpr uint32_t kFlipWanted = 0x005B7E70u - 0x6C51u;
        constexpr uint64_t kField = 1ull << 13; // CSR
        const bool wanted = rdram[kFlipWanted] != 0u;
        // The handler asks CSR which field comes next and moves the picture by a line (DISPFB) and the next frame by half
        // a pixel (XYOFFSET) for it. Both fields are whole pictures here, and the screen shook: it always gets the same one.
        auto &csr = runtime->memory().gs().csr;
        const uint64_t field = csr.fetch_or(kField) & kField;
        g_vblank(rdram, ctx, runtime);
        if (field == 0u)
            csr.fetch_and(~kField);
        if (wanted && rdram[kFlipWanted] == 0u)
        {
            // Circuit 2 shows the same buffer one line lower, blended by the picture's alpha: an interlace flicker filter
            GSDisplayState state = ps2_gs_display::display(runtime->memory());
            state.dispfb2 = state.dispfb1;
            state.display2 = state.display1;
            ps2_gs_display::setDisplay(runtime->memory(), state);
            runtime->memory().gsDisplayStore(8u, 0u); // patches/zz-gr-pipelined.patch: noteFlip, in the queue's order
        }
    }

    // 0x317B90, sceGsPutDispEnv: circuit 2, through the display queue. The runtime's own writes the registers at once, and
    // the next queued write (DISPFB1) put the old values back: circuit 2 stayed on one buffer, and what has alpha in the
    // picture (the HUD, the floor) showed the frame before every second frame.
    void putDispEnv(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint64_t env[5]; // PMODE, SMODE2, DISPFB, DISPLAY, BGCOLOR
        std::memcpy(env, rdram + (GPR_U32(ctx, 4) & 0x01FFFFFFu), sizeof(env));
        GSDisplayState state = ps2_gs_display::display(runtime->memory());
        state.pmode = env[0];
        state.smode2 = env[1];
        state.dispfb2 = env[2];
        state.display2 = env[3];
        state.bgcolor = env[4];
        ps2_gs_display::setDisplay(runtime->memory(), state);
        SET_GPR_U32(ctx, 2, 0u);
        ctx->pc = GPR_U32(ctx, 31);
    }

    // 0x286C98, BinkOpen: says in the log which movie opened, and if it did (the game goes on in silence when it does not)
    PS2Runtime::RecompiledFunction g_binkOpen;
    void binkOpen(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        char name[96] = {};
        std::memcpy(name, rdram + (GPR_U32(ctx, 4) & 0x01FFFFFFu), sizeof(name) - 1u);
        if (ctx->pc == 0x00286C98u)
            std::fprintf(stderr, "[gr-movie] %s\n", name);
        g_binkOpen(rdram, ctx, runtime);
    }

    // 0x2456E0, a sceGsSyncPath: nothing to wait for with GOW_GS_PIPELINED & 64 (the transfers copy their data and run in
    // order; what reads their result back waits by itself)
    void syncPath(uint8_t *, R5900Context *ctx, PS2Runtime *)
    {
        SET_GPR_U32(ctx, 2, 0u);
        ctx->pc = GPR_U32(ctx, 31);
    }

    // ---- Diagnostics ----

    // Return addresses on the guest stack: words that point just past a jal/jalr.
    void printGuestStack(uint8_t *rdram, R5900Context *ctx)
    {
        std::fprintf(stderr, "[gr-stack] ra=%08x", GPR_U32(ctx, 31));
        const uint32_t sp = GPR_U32(ctx, 29) & 0x01FFFFF0u;
        for (uint32_t address = sp, found = 0; address + 4u < std::min(sp + 0x1000u, 0x02000000u) && found < 24u; address += 8u)
        {
            uint32_t value = 0, call = 0;
            std::memcpy(&value, rdram + address, 4u);
            if (value < 0x00100008u || value >= 0x003A27E4u || (value & 3u) != 0u)
                continue;
            std::memcpy(&call, rdram + value - 8u, 4u);
            if ((call >> 26) == 3u || ((call >> 26) == 0u && (call & 0x3Fu) == 9u))
            {
                std::fprintf(stderr, " %08x", value);
                ++found;
            }
        }
        std::fprintf(stderr, "\n");
    }

    // 0x25BA10 exit(code): says who asked before the runtime stops
    void gameExit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        std::fprintf(stderr, "[gr-exit] exit(%d)\n", static_cast<int>(GPR_U32(ctx, 4)));
        printGuestStack(rdram, ctx);
        ps2_stubs::exit(rdram, ctx, runtime);
    }

    // The rest only runs with its environment variable.

    // GR_RAM_DUMP=<s>,<s>: the 32 MB of EE memory to gr_ram_<s>.bin at those seconds, to compare two moments.
    void startRamDump(PS2Runtime &runtime, std::string times)
    {
        std::thread([&runtime, times]
        {
            double passed = 0.0;
            for (const char *cursor = times.c_str(); *cursor;)
            {
                char *end = nullptr;
                const double at = std::strtod(cursor, &end);
                if (end == cursor)
                    return;
                std::this_thread::sleep_for(std::chrono::duration<double>(at > passed ? at - passed : 0.0));
                passed = at;
                char name[64];
                std::snprintf(name, sizeof(name), "gr_ram_%g.bin", at);
                if (std::FILE *file = std::fopen(name, "wb"))
                {
                    std::fwrite(runtime.memory().getRDRAM(), 1, 32u << 20, file);
                    std::fclose(file);
                    std::fprintf(stderr, "[gr-ram] %s\n", name);
                }
                cursor = *end == ',' ? end + 1 : end;
            }
        }).detach();
    }

    // GR_THREAD_WATCH=<s>: the EE threads every <s> seconds, and GR_PEEK=<hex>,<hex>: words of EE memory.
    void startWatch(PS2Runtime &runtime, double period)
    {
        std::thread([&runtime, period]
        {
            for (;;)
            {
                std::this_thread::sleep_for(std::chrono::duration<double>(period));
                const EeKernelSnapshot snapshot = runtime.eeScheduler().snapshot();
                std::fprintf(stderr, "[gr-watch] running=%d cycle=%llu\n", snapshot.runningThreadId,
                             static_cast<unsigned long long>(snapshot.eeCycle));
                for (const EeThreadSnapshot &t : snapshot.threads)
                    std::fprintf(stderr, "[gr-watch]   thread id=%d prio=%d status=%d wait=%d/%d pc=%08x ra=%08x sp=%08x\n", t.id,
                                 t.currentPriority, int(t.status), int(t.waitReason), t.waitId, t.pc, t.ra, t.sp);
                const char *cursor = std::getenv("GR_PEEK");
                while (cursor && *cursor)
                {
                    char *end = nullptr;
                    const uint32_t address = static_cast<uint32_t>(std::strtoul(cursor, &end, 16)) & 0x01FFFFFCu;
                    uint32_t value = 0;
                    std::memcpy(&value, runtime.memory().getRDRAM() + address, sizeof(value));
                    std::fprintf(stderr, "[gr-watch]   [%06x]=%08x\n", address, value);
                    cursor = (end && *end == ',') ? end + 1 : nullptr;
                }
            }
        }).detach();
    }

    // GR_CALL_PROFILE=<s>: wraps every game function and prints the 25 most called in each interval.
    constexpr uint32_t kTextBase = 0x00100000u, kTextEnd = 0x003A27E4u;
    constexpr size_t kTextSlots = (kTextEnd - kTextBase) / 4u;
    PS2Runtime::RecompiledFunction g_profileOriginals[kTextSlots];
    std::atomic<uint32_t> g_profileCounts[kTextSlots];

    void profileWrapper(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const size_t slot = (ctx->pc - kTextBase) / 4u;
        g_profileCounts[slot].fetch_add(1u, std::memory_order_relaxed);
        g_profileOriginals[slot](rdram, ctx, runtime);
    }

    void startCallProfile(PS2Runtime &runtime, double period)
    {
        for (uint32_t address = kTextBase; address < kTextEnd; address += 4u)
            if (runtime.hasFunction(address))
                if (const PS2Runtime::RecompiledFunction original = runtime.lookupFunction(address))
                {
                    g_profileOriginals[(address - kTextBase) / 4u] = original;
                    runtime.replaceFunction(address, profileWrapper);
                }
        std::thread([period]
        {
            static uint32_t previous[kTextSlots];
            for (;;)
            {
                std::this_thread::sleep_for(std::chrono::duration<double>(period));
                std::pair<uint32_t, uint32_t> top[25]{};
                for (size_t slot = 0; slot < kTextSlots; ++slot)
                {
                    const uint32_t now = g_profileCounts[slot].load(std::memory_order_relaxed);
                    const uint32_t delta = now - previous[slot];
                    previous[slot] = now;
                    if (delta > top[24].first)
                    {
                        top[24] = {delta, kTextBase + static_cast<uint32_t>(slot) * 4u};
                        std::sort(std::begin(top), std::end(top), [](const auto &a, const auto &b) { return a.first > b.first; });
                    }
                }
                std::fprintf(stderr, "[gr-prof]");
                for (const auto &[calls, address] : top)
                    if (calls != 0u)
                        std::fprintf(stderr, " %06x:%u", address, calls);
                std::fprintf(stderr, "\n");
            }
        }).detach();
    }

    void applyGhostRiderOverrides(PS2Runtime &runtime)
    {
        // The game's allocator grows up from the end of .bss (0x604F70), where the runtime's own heap would also start:
        // ZarathosRecomp saw sceGsResetGraph's buffer overwrite the game's lists. The free RAM under the ELF is used.
        runtime.setPrivateGuestHeap(0x000A0000u, 0x000FF000u);

        const bool pad = runtime.replaceFunction(0x00316F90u, padRead);
        const bool sif = runtime.replaceFunction(0x0039CD78u, isifSendCmd);
        runtime.replaceFunction(0x00399FC0u, endOfHeap);
        runtime.replaceFunction(0x0025BA10u, gameExit);
        g_frame = runtime.lookupFunction(0x00244788u);
        g_vblank = runtime.lookupFunction(0x002F3C28u);
        const bool paced = runtime.replaceFunction(0x00244788u, frame), flips = runtime.replaceFunction(0x002F3C28u, vblank);
        runtime.replaceFunction(0x00317B90u, putDispEnv);
        g_binkOpen = runtime.lookupFunction(0x00286C98u);
        runtime.replaceFunction(0x00286C98u, binkOpen);
        if (std::getenv("GR_START"))
            runtime.replaceFunction(0x002441D0u, startConfig);
        const char *pipelined = std::getenv("GOW_GS_PIPELINED");
        if (pipelined && (std::atoi(pipelined) & 64) != 0)
            runtime.replaceFunction(0x002456E0u, syncPath);
        std::fprintf(stderr, "[gr-override] scePadRead=%d isceSifSendCmd=%d frame=%d vblank=%d\n", pad, sif, paced, flips);

        if (const char *times = std::getenv("GR_RAM_DUMP"))
            startRamDump(runtime, times);
        if (const char *watch = std::getenv("GR_THREAD_WATCH"))
            startWatch(runtime, std::max(1.0, std::atof(watch)));
        if (const char *profile = std::getenv("GR_CALL_PROFILE"))
            startCallProfile(runtime, std::max(1.0, std::atof(profile)));
    }
}

PS2_REGISTER_GAME_OVERRIDE("Ghost Rider (SLUS-21306)", "SLUS_213.06", 0x0025B718u, 0u, applyGhostRiderOverrides)
