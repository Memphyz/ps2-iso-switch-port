// Phase 0 probe: does what the port leans on work on the console, and how
// fast. Writes everything to the screen, to stdout (nxlink, when launched
// through it) and to sdmc:/switch/ghclassic/probe.log.

#include <switch.h>

#include "runtime/ps2_memory.h"

#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <thread>
#include <vector>

namespace
{
    FILE *s_log = nullptr;

    void say(const char *format, ...)
    {
        char line[512];
        va_list args;
        va_start(args, format);
        std::vsnprintf(line, sizeof(line), format, args);
        va_end(args);
        std::printf("%s\n", line);
        if (s_log)
        {
            std::fprintf(s_log, "%s\n", line);
            std::fflush(s_log);
        }
        consoleUpdate(nullptr);
    }

    double millisSince(std::chrono::steady_clock::time_point start)
    {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }

    struct Transfer
    {
    };

    // Kept out of line so the throw is not folded away.
    [[gnu::noinline]] void throwTransfer(int depth)
    {
        if (depth == 0)
            throw Transfer{};
        throwTransfer(depth - 1);
    }

    void reportMemory()
    {
        u64 total = 0;
        u64 used = 0;
        svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
        svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
        say("memory: %.0f MB total, %.0f MB used", total / 1048576.0, used / 1048576.0);
    }

    void reportClocks()
    {
        if (R_FAILED(clkrstInitialize()))
        {
            say("clocks: clkrst unavailable");
            return;
        }
        ClkrstSession session;
        u32 cpu = 0;
        u32 gpu = 0;
        u32 mem = 0;
        if (R_SUCCEEDED(clkrstOpenSession(&session, PcvModuleId_CpuBus, 3)))
        {
            clkrstGetClockRate(&session, &cpu);
            clkrstCloseSession(&session);
        }
        if (R_SUCCEEDED(clkrstOpenSession(&session, PcvModuleId_GPU, 3)))
        {
            clkrstGetClockRate(&session, &gpu);
            clkrstCloseSession(&session);
        }
        if (R_SUCCEEDED(clkrstOpenSession(&session, PcvModuleId_EMC, 3)))
        {
            clkrstGetClockRate(&session, &mem);
            clkrstCloseSession(&session);
        }
        clkrstExit();
        say("clocks: cpu %u MHz, gpu %u MHz, mem %u MHz", cpu / 1000000, gpu / 1000000, mem / 1000000);
    }

    void probeRuntimeMemory()
    {
        auto start = std::chrono::steady_clock::now();
        auto *memory = new PS2Memory();
        const bool ok = memory->initialize(static_cast<size_t>(PS2X_EE_RAM_MB) * 1024 * 1024);
        say("PS2Memory::initialize(%d MB): %s in %.1f ms", PS2X_EE_RAM_MB, ok ? "ok" : "FAILED", millisSince(start));
        if (ok)
        {
            uint8_t *rdram = memory->getRDRAM();
            start = std::chrono::steady_clock::now();
            uint32_t sum = 0;
            for (int pass = 0; pass < 4; ++pass)
                for (size_t i = 0; i < 32u * 1024 * 1024; i += 64)
                    sum += rdram[i]++;
            say("rdram sweep 4x32 MB (cache-line stride): %.1f ms (%u)", millisSince(start), sum);
        }
        reportMemory();
        delete memory;
    }

    void probeCpu()
    {
        // An integer loop of the kind the recompiled code is made of: loads,
        // adds, shifts, a branch.
        std::vector<uint32_t> words(1u << 20);
        for (size_t i = 0; i < words.size(); ++i)
            words[i] = static_cast<uint32_t>(i * 2654435761u);
        auto start = std::chrono::steady_clock::now();
        uint64_t acc = 0;
        for (int pass = 0; pass < 50; ++pass)
            for (uint32_t w : words)
                acc += (w >> 3) ^ (acc << 1) ^ ((w & 1u) ? w : ~w);
        const double ms = millisSince(start);
        say("cpu: 50M ops loop %.1f ms (%.0f Mops/s) [%llu]", ms, 50.0 * words.size() / ms / 1000.0,
            static_cast<unsigned long long>(acc & 0xff));

        std::vector<uint8_t> a(16u << 20), b(16u << 20);
        start = std::chrono::steady_clock::now();
        for (int pass = 0; pass < 8; ++pass)
            std::memcpy(b.data(), a.data(), a.size());
        say("memcpy: %.0f MB/s", 8 * 16.0 / (millisSince(start) / 1000.0));
    }

    void probeExceptions()
    {
        // The EE scheduler hands a switch of guest thread back to its
        // dispatcher by throwing; this is what one costs.
        constexpr int kThrows = 20000;
        auto start = std::chrono::steady_clock::now();
        int caught = 0;
        for (int i = 0; i < kThrows; ++i)
        {
            try
            {
                throwTransfer(8);
            }
            catch (const Transfer &)
            {
                ++caught;
            }
        }
        say("exceptions: %d throws through 8 frames, %.2f us each", caught, millisSince(start) * 1000.0 / kThrows);
    }

    void probeThreads()
    {
        // The game thread is a plain std::thread (ps2_runtime.cpp); upstream
        // runs on macOS, whose secondary threads get 512 KB.
        say("stack: main thread %zu KB", threadGetSelf()->stack_sz / 1024);
        std::thread([] { say("stack: std::thread default %zu KB", threadGetSelf()->stack_sz / 1024); }).join();

        const unsigned cores = std::thread::hardware_concurrency();
        std::atomic<uint64_t> total{0};
        auto start = std::chrono::steady_clock::now();
        std::vector<std::thread> threads;
        for (int t = 0; t < 3; ++t)
            threads.emplace_back([&total, t]
            {
                uint64_t acc = static_cast<uint64_t>(t);
                for (uint32_t i = 0; i < 100000000u; ++i)
                    acc = acc * 6364136223846793005ull + 1442695040888963407ull;
                total += acc & 1u;
            });
        for (std::thread &thread : threads)
            thread.join();
        say("threads: hardware_concurrency %u, 3 x 100M on separate threads %.1f ms", cores, millisSince(start));

        start = std::chrono::steady_clock::now();
        uint64_t acc = 0;
        for (uint32_t i = 0; i < 100000000u; ++i)
            acc = acc * 6364136223846793005ull + 1442695040888963407ull;
        say("threads: 1 x 100M on this thread %.1f ms [%llu]", millisSince(start),
            static_cast<unsigned long long>((acc + total) & 1u));
    }

    void probeFiles()
    {
        namespace fs = std::filesystem;
        std::error_code error;
        const fs::path temp = fs::temp_directory_path(error);
        say("filesystem: temp_directory_path %s", error ? ("fails: " + error.message()).c_str() : temp.c_str());
        const fs::path dir = "sdmc:/switch/ghclassic";
        say("filesystem: %s exists %d", dir.c_str(), static_cast<int>(fs::exists(dir)));

        // Reading speed off the SD, which the disc image will come from.
        const fs::path file = dir / "probe.bin";
        std::vector<uint8_t> block(4u << 20, 0x5a);
        auto start = std::chrono::steady_clock::now();
        if (FILE *out = std::fopen(file.c_str(), "wb"))
        {
            for (int i = 0; i < 16; ++i)
                std::fwrite(block.data(), 1, block.size(), out);
            std::fclose(out);
            say("sd: write 64 MB %.0f MB/s", 64.0 / (millisSince(start) / 1000.0));
            start = std::chrono::steady_clock::now();
            if (FILE *in = std::fopen(file.c_str(), "rb"))
            {
                while (std::fread(block.data(), 1, block.size(), in) == block.size())
                {
                }
                std::fclose(in);
                say("sd: read 64 MB %.0f MB/s (just written, may be cached)", 64.0 / (millisSince(start) / 1000.0));
            }
            fs::remove(file, error);
        }
        else
            say("sd: could not write %s", file.c_str());
    }
}

int main(int, char **)
{
    consoleInit(nullptr);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);

    // stdout over the network when nxlink launched us; harmless otherwise.
    socketInitializeDefault();
    const int nxlink = nxlinkStdio();

    std::filesystem::create_directories("sdmc:/switch/ghclassic");
    s_log = std::fopen("sdmc:/switch/ghclassic/probe.log", "w");

    say("GH Classic NX - phase 0 probe");
    say("applet type: %d (%s), nxlink %s", static_cast<int>(appletGetAppletType()),
        appletGetAppletType() == AppletType_Application ? "application, full memory" : "applet, limited memory",
        nxlink >= 0 ? "on" : "off");
    reportClocks();
    reportMemory();
    probeCpu();
    probeExceptions();
    probeThreads();
    probeRuntimeMemory();
    probeFiles();
    say("done. log: sdmc:/switch/ghclassic/probe.log - press + to exit");

    if (s_log)
        std::fclose(s_log);

    while (appletMainLoop())
    {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus)
            break;
        consoleUpdate(nullptr);
    }
    socketExit();
    consoleExit(nullptr);
    return 0;
}
