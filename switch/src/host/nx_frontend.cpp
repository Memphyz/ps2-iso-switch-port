// gh2::VulkanFrontend on the Switch: upstream's main.cpp makes one
// (host/vulkan_frontend.h, unchanged), and this file is its implementation
// here. It does what upstream's does: takes the game's frames and draws them
// (deko3d, nx_scene_renderer.cpp), shows a playing movie's pictures, polls
// input, plays the sound, paces the game at 60 Hz. SDL is kept for input and
// sound; the picture goes to the screen through a deko3d swapchain.

#include "host/vulkan_frontend.h"

#include "host/audio.h"
#include "host/input.h"
#include "host/nx_gpu.h"
#include "host/nx_scene_renderer.h"
#include "host/nx_loading.h"
#include "movie/screen.h"
#include "milo/layout.h"
#include "render/frame.h"
#include "settings/settings.h"
#include "runtime/ee_scheduler.h"
#include "nx_trace.h"
#include "nx_threads.h"
#include "nx_diag.h"

#include <atomic>
#include <cstdint>

namespace nx_profile
{
    void start(); // switch/src/nx_profile.cpp
    extern std::atomic<uint64_t> hostFrames;
}

#include <SDL3/SDL.h>
#include <switch.h>

#include <algorithm>
#include <unistd.h>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <sys/stat.h>

namespace gh2
{
    namespace
    {
        std::mutex s_shotMutex;
        std::string s_shotRequest;

        // PS2 GH2 runs its game at the NTSC field rate.
        constexpr std::chrono::nanoseconds kGamePeriod{16683350};

        // The game's frame: settings.ini's frame_rate_cap, at most the panel's 60.
        // The game times its play by guest cycles (frame_step.cpp), so a longer
        // vblank only makes fewer frames of the same game: at 30 its thread
        // does half the drawing work, and in the heavy venues it is the
        // bottleneck (93% of its core for 31 to 45 frames). At 30 each present
        // also holds two refreshes (swap interval 2), so the pace stays even.
        std::chrono::nanoseconds s_gamePeriod = kGamePeriod;
        uint32_t s_swapInterval = 1;

        void readFrameCap()
        {
            int cap = settings::get(settings::kFrameRateCap);
            if (cap <= 0 || cap > 60)
                cap = 60;
            cap = std::max(cap, 15);
            s_gamePeriod = cap == 60   ? kGamePeriod
                           : cap == 30 ? kGamePeriod * 2
                                       : std::chrono::nanoseconds(1000000000ll / cap);
            s_swapInterval = cap <= 30 ? 2u : 1u;
            std::fprintf(stderr, "[nx] game frame rate %d (vblank %lld us, swap interval %u)\n", cap,
                         static_cast<long long>(s_gamePeriod.count() / 1000), s_swapInterval);
        }

        // The screen's size: the console's own panel, which the dock scales.
        constexpr uint32_t kScreenWidth = 1280;
        constexpr uint32_t kScreenHeight = 720;
        constexpr uint32_t kSwapImages = 3;
        // Frames recorded ahead of the GPU; the scene renderer frees what
        // the frame kRetireAfter (3) before used, which none of these reads.
        constexpr uint32_t kSlots = 3;
        constexpr uint32_t kCommandBytes = 8u << 20;

        uint32_t clockMhz(PcvModuleId module)
        {
            uint32_t hz = 0;
            if (R_SUCCEEDED(clkrstInitialize()))
            {
                ClkrstSession session;
                if (R_SUCCEEDED(clkrstOpenSession(&session, module, 3)))
                {
                    clkrstGetClockRate(&session, &hz);
                    clkrstCloseSession(&session);
                }
                clkrstExit();
            }
            return hz / 1000000u;
        }

        uint32_t cpuMhz()
        {
            const uint32_t cpu = clockMhz(PcvModuleId_CpuBus);
            std::cerr << "[nx] clocks: cpu " << cpu << " MHz, gpu " << clockMhz(PcvModuleId_GPU) << " MHz, memory "
                      << clockMhz(PcvModuleId_EMC) << " MHz" << std::endl;
            return cpu;
        }

        // The largest rect of `aspect` in the screen, centred, even-sized.
        struct Rect
        {
            uint32_t x, y, width, height;
        };
        Rect pictureRect(float aspect)
        {
            if (!(aspect > 0.1f && aspect < 10.0f))
                aspect = 16.0f / 9.0f;
            uint32_t w = kScreenWidth;
            uint32_t h = static_cast<uint32_t>(std::lround(kScreenWidth / aspect / 2.0f)) * 2u;
            if (h > kScreenHeight)
            {
                h = kScreenHeight;
                w = static_cast<uint32_t>(std::lround(kScreenHeight * aspect / 2.0f)) * 2u;
            }
            return {(kScreenWidth - w) / 2u, (kScreenHeight - h) / 2u, w, h};
        }
    }

    void requestShot(const std::string &name)
    {
        std::lock_guard<std::mutex> lock(s_shotMutex);
        s_shotRequest = name;
    }

    bool shotPending()
    {
        std::lock_guard<std::mutex> lock(s_shotMutex);
        return !s_shotRequest.empty();
    }

    struct VulkanFrontend::State
    {
        nx::Gpu gpu;
        nx::SceneRenderer scene;
        bool sceneReady = false;
        nx::LoadingScreen loading;
        nx::GpuImage framebuffers[kSwapImages];
        DkSwapchain swapchain = nullptr;

        // One command buffer a frame in flight, with its memory and the
        // fence its frame signals when the GPU is done with it.
        struct Slot
        {
            DkCmdBuf cmd = nullptr;
            DkMemBlock memory = nullptr;
            uint32_t bytes = 0;
            std::vector<DkMemBlock> extra; // added when the frame ran out
            DkFence fence{};
            bool pending = false;
            nx::Allocation staging; // a movie picture's upload
            // A shot of the picture this slot's frame drew, read back once
            // its fence passes.
            bool shot = false;
            uint32_t shotWidth = 0;
            uint32_t shotHeight = 0;
            std::string shotName;
        };
        Slot slots[kSlots];

        // The picture the scene is drawn into, then scaled to the screen.
        nx::GpuImage target;
        // A movie's picture.
        nx::GpuImage movie;
        uint64_t serial = 0;

        // Shots: the scene's picture copied to a CPU-cached block, then
        // written as a BMP by a thread of their own, so a test run shows on
        // the PC what the screen showed (shots/ in the data directory).
        DkMemBlock readback = nullptr;
        uint32_t readbackBytes = 0;
        std::chrono::steady_clock::time_point nextShot = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        // A shot every 5 s only with shots.on in the data directory:
        // each stalled the frame 60 to 250 ms (the SD write starves the host
        // thread), which a song cannot take. sys-botbase's pixelPeek shows the
        // screen without it (docs/guia/04-console.md).
        bool periodicShots = false;
        uint32_t shotCount = 0;
        std::mutex shotLock;
        std::condition_variable shotWake;
        struct PendingShot
        {
            std::string path;
            uint32_t width, height;
            std::vector<uint8_t> rgba;
        };
        std::vector<PendingShot> shotQueue;
        std::thread shotThread;
        bool shotQuit = false;

        // main returns early when the disc cannot be opened, without the
        // runtime's shutdown: a joinable thread left here would terminate
        // the process and lose the log that says why.
        ~State() { stopShots(); }

        void startShots()
        {
            periodicShots = access("shots.on", F_OK) == 0;
            std::fprintf(stderr, "[shot] every 5 s: %s\n", periodicShots ? "on (shots.on)" : "off");
            mkdir("shots", 0777);
            shotThread = std::thread([this] {
                for (;;)
                {
                    PendingShot shot;
                    {
                        std::unique_lock lock(shotLock);
                        shotWake.wait(lock, [this] { return shotQuit || !shotQueue.empty(); });
                        if (shotQueue.empty())
                            return;
                        shot = std::move(shotQueue.front());
                        shotQueue.erase(shotQueue.begin());
                    }
                    writeBmp(shot);
                }
            });
        }

        void stopShots()
        {
            {
                std::lock_guard lock(shotLock);
                shotQuit = true;
            }
            shotWake.notify_all();
            if (shotThread.joinable())
                shotThread.join();
        }

        static void writeBmp(const PendingShot &shot)
        {
            const uint32_t row = (shot.width * 3u + 3u) & ~3u;
            const uint32_t imageBytes = row * shot.height;
            uint8_t header[54] = {'B', 'M'};
            const auto put32 = [&](size_t at, uint32_t v) {
                for (int i = 0; i < 4; ++i)
                    header[at + i] = static_cast<uint8_t>(v >> (8 * i));
            };
            put32(2, 54u + imageBytes);
            put32(10, 54u);
            put32(14, 40u);
            put32(18, shot.width);
            put32(22, shot.height); // bottom-up
            header[26] = 1;
            header[28] = 24;
            put32(34, imageBytes);
            // The whole file in memory and one write: row by row, the SD card's
            // file system held its lock so long (seconds a shot) that the log
            // and the game's own reads stalled behind it.
            std::vector<uint8_t> bytes(sizeof header + imageBytes, 0);
            std::memcpy(bytes.data(), header, sizeof header);
            uint8_t *out = bytes.data() + sizeof header;
            for (uint32_t y = shot.height; y-- > 0; out += row)
            {
                const uint8_t *in = shot.rgba.data() + static_cast<size_t>(y) * shot.width * 4u;
                for (uint32_t x = 0; x < shot.width; ++x)
                {
                    out[x * 3u + 0u] = in[x * 4u + 2u];
                    out[x * 3u + 1u] = in[x * 4u + 1u];
                    out[x * 3u + 2u] = in[x * 4u + 0u];
                }
            }
            const auto started = std::chrono::steady_clock::now();
            FILE *file = std::fopen(shot.path.c_str(), "wb");
            if (!file)
                return;
            std::fwrite(bytes.data(), 1, bytes.size(), file);
            std::fclose(file);
            const double ms =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            std::fprintf(stderr, "[shot] %s written in %.0f ms\n", shot.path.c_str(), ms);
        }

        // The slot's shot, its frame done: out of the readback block and to
        // the writer.
        void takeShot(Slot &slot)
        {
            if (!slot.shot)
                return;
            slot.shot = false;
            const uint32_t bytes = slot.shotWidth * slot.shotHeight * 4u;
            PendingShot shot{slot.shotName, slot.shotWidth, slot.shotHeight, {}};
            const auto *pixels = static_cast<const uint8_t *>(dkMemBlockGetCpuAddr(readback));
            shot.rgba.assign(pixels, pixels + bytes);
            // What the picture holds, in the log at once: the centre pixel
            // and how much of it is not black.
            uint32_t lit = 0;
            uint32_t brightest = 0;
            for (uint32_t i = 0; i + 3u < bytes; i += 4u)
            {
                const uint32_t sum = pixels[i] + pixels[i + 1u] + pixels[i + 2u];
                lit += sum != 0u;
                brightest = std::max(brightest, sum);
            }
            const uint8_t *centre = pixels + (static_cast<size_t>(slot.shotHeight / 2u) * slot.shotWidth + slot.shotWidth / 2u) * 4u;
            std::fprintf(stderr, "[shot] %s: centre %u %u %u %u, %.1f%% not black, brightest %u\n",
                         slot.shotName.c_str(), centre[0], centre[1], centre[2], centre[3],
                         100.0 * lit / std::max(1u, bytes / 4u), brightest);
            {
                std::lock_guard lock(shotLock);
                if (shotQueue.size() < 4u)
                    shotQueue.push_back(std::move(shot));
            }
            shotWake.notify_one();
        }

        // Whether this frame is shot: every five seconds, or when the game
        // (a dev scenario) asks. Only one in flight, as there is one block.
        bool wantShot(std::string &name)
        {
            std::string requested;
            {
                std::lock_guard<std::mutex> lock(s_shotMutex);
                requested.swap(s_shotRequest);
            }
            for (const Slot &slot : slots)
                if (slot.shot)
                    return false;
            const auto now = std::chrono::steady_clock::now();
            if (requested.empty() && (!periodicShots || now < nextShot))
                return false;
            nextShot = now + std::chrono::seconds(5);
            char path[96];
            if (requested.empty())
                std::snprintf(path, sizeof path, "shots/%04u.bmp", shotCount++ % 100u);
            else
                std::snprintf(path, sizeof path, "shots/%s.bmp", requested.c_str());
            name = path;
            return true;
        }

        // A copy of the picture into the readback block, recorded after the
        // frame's draws.
        bool recordShot(DkCmdBuf cmd, Slot &slot, const nx::GpuImage &image, const std::string &name)
        {
            const uint32_t bytes = image.width * image.height * 4u;
            if (bytes > readbackBytes)
            {
                if (readback)
                {
                    dkQueueWaitIdle(gpu.queue);
                    dkMemBlockDestroy(readback);
                }
                readbackBytes = (bytes + DK_MEMBLOCK_ALIGNMENT - 1u) & ~(DK_MEMBLOCK_ALIGNMENT - 1u);
                DkMemBlockMaker maker;
                dkMemBlockMakerDefaults(&maker, gpu.device, readbackBytes);
                maker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
                readback = dkMemBlockCreate(&maker);
                if (!readback)
                {
                    readbackBytes = 0;
                    return false;
                }
            }
            dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
            DkImageView view;
            dkImageViewDefaults(&view, &image.image);
            const DkImageRect rect{0, 0, 0, image.width, image.height, 1};
            const DkCopyBuf dst{dkMemBlockGetGpuAddr(readback), 0, 0};
            dkCmdBufCopyImageToBuffer(cmd, &view, &rect, &dst, 0);
            slot.shot = true;
            slot.shotWidth = image.width;
            slot.shotHeight = image.height;
            slot.shotName = name;
            std::cerr << "[shot] " << name << " (" << image.width << "x" << image.height << ")" << std::endl;
            return true;
        }

        Frame shown;
        movie::Picture moviePicture;
        uint64_t movieSerial = 0;

        // Each second's tally, for the log.
        std::chrono::steady_clock::time_point second = std::chrono::steady_clock::now();
        uint32_t newFrames = 0;
        uint32_t loops = 0;
        size_t draws = 0;
        uint64_t droppedAtSecond = 0;
        uint32_t mhz = 0;

        // Dynamic resolution: the scene drawn at a share of the picture's
        // size, the blit to the screen scaling it up, when the GPU cannot
        // keep up with the game's frame. Judged once a second from the
        // [pace] numbers: down a step when the worst frame passed 90% of the
        // game's period or the mean 75%; up a step after kCalmSeconds in a
        // row with the worst under 55%. Each step remakes the scene's
        // images at the new size (a wait for the GPU, once), so it moves
        // slowly. settings.ini's render_scale is the most it goes to (100
        // and above: the panel's own 1280x720).
        static constexpr uint32_t kScalePercents[] = {100, 88, 78, 69, 60};
        static constexpr uint32_t kScaleSteps = sizeof kScalePercents / sizeof kScalePercents[0];
        static constexpr uint32_t kCalmSeconds = 4;
        uint32_t scaleStep = 0;
        uint32_t calmSeconds = 0;

        uint32_t topScaleStep() const
        {
            const int setting = settings::get(settings::kRenderScale);
            uint32_t step = 0;
            while (step + 1u < kScaleSteps && static_cast<int>(kScalePercents[step]) > setting)
                ++step;
            return step;
        }

        void adaptScale(double meanMs, double worstMs)
        {
            if (gpuFrames == 0)
                return;
            const double periodMs = std::chrono::duration<double, std::milli>(s_gamePeriod).count();
            const uint32_t top = topScaleStep();
            uint32_t step = std::max(scaleStep, top);
            if (worstMs > periodMs * 0.90 || meanMs > periodMs * 0.75)
            {
                calmSeconds = 0;
                if (step + 1u < kScaleSteps)
                    ++step;
            }
            else if (worstMs < periodMs * 0.55)
            {
                if (++calmSeconds >= kCalmSeconds && step > top)
                {
                    --step;
                    calmSeconds = 0;
                }
            }
            else
                calmSeconds = 0;
            if (step != scaleStep)
            {
                std::fprintf(stderr, "[nx] render scale %u%% (gpu mean %.1f ms, worst %.1f, game frame %.1f)\n",
                             kScalePercents[step], meanMs, worstMs, periodMs);
                scaleStep = step;
            }
        }

        // The size the scene is drawn at for a picture of `rect`, even-sized.
        void scaledSize(const Rect &rect, uint32_t &w, uint32_t &h) const
        {
            const uint32_t percent = kScalePercents[scaleStep];
            w = std::max(2u, (rect.width * percent / 100u) & ~1u);
            h = std::max(2u, (rect.height * percent / 100u) & ~1u);
        }

        double recordMs = 0.0;
        double worstRecordMs = 0.0;
        double waitMs = 0.0;
        SceneStats sceneTally;

        // Per host frame, for [hitch] lines and the per-second [pace] one:
        // where the loop went, the GPU's own time (timestamps written by
        // the frame's commands, read once its fence passes), and how the
        // game's frames met the presents (shown again, or skipped).
        static constexpr double kHitchMs = 45.0;
        std::chrono::steady_clock::time_point lastLoopEnd{};
        uint64_t lastPublished = 0;
        uint32_t repeats = 0, skipped = 0, hitches = 0;
        double gpuMsSum = 0.0, gpuMsWorst = 0.0, sceneGpuWorst = 0.0;
        uint32_t gpuFrames = 0;
        double lastGpuMs = 0.0, lastSceneGpuMs = 0.0;
        double lastShadowMs = 0.0, lastMainMs = 0.0, lastPostMs = 0.0;
        double shadowWorst = 0.0, mainWorst = 0.0, postWorst = 0.0;
        nx::Allocation gpuTimes[kSlots];
        bool gpuTimed[kSlots] = {};
        static constexpr uint32_t kStampBytes = 16u;

        // The slot's last frame's GPU times, now its fence has passed.
        void readGpuTimes(uint32_t index)
        {
            if (!gpuTimed[index] || !gpuTimes[index])
                return;
            const uint64_t *stamps = static_cast<const uint64_t *>(gpuTimes[index].cpu());
            // Each report: the counter, then the GPU's timestamp in GPU ticks
            // (dkTimestampToNs converts: ts * 625 / 384).
            const uint64_t start = stamps[1], scene = stamps[3], end = stamps[5];
            // The scene's own (SceneRenderer::setStamps), 0 when not reached.
            const uint64_t shadows = stamps[7], postStart = stamps[9], postEnd = stamps[11];
            const auto ms = [](uint64_t ticks) { return dkTimestampToNs(ticks) / 1.0e6; };
            const auto span = [&ms](uint64_t from, uint64_t to) { return from && to > from ? ms(to - from) : 0.0; };
            lastShadowMs = span(start, shadows);
            lastPostMs = span(postStart, postEnd);
            lastMainMs = span(shadows, scene) - lastPostMs;
            shadowWorst = std::max(shadowWorst, lastShadowMs);
            postWorst = std::max(postWorst, lastPostMs);
            mainWorst = std::max(mainWorst, lastMainMs);
            if (end > start && dkTimestampToNs(end - start) < 1000000000ull)
            {
                lastGpuMs = ms(end - start);
                lastSceneGpuMs = scene > start ? ms(scene - start) : 0.0;
                gpuMsSum += lastGpuMs;
                ++gpuFrames;
                gpuMsWorst = std::max(gpuMsWorst, lastGpuMs);
                sceneGpuWorst = std::max(sceneGpuWorst, lastSceneGpuMs);
            }
            gpuTimed[index] = false;
        }

        void stamp(DkCmdBuf cmd, uint32_t index, int which)
        {
            if (!gpuTimes[index])
                gpuTimes[index] = gpu.data.alloc(6u * kStampBytes, 32u);
            if (gpuTimes[index])
                dkCmdBufReportCounter(cmd, DkCounter_Timestamp, gpuTimes[index].gpu() + which * kStampBytes);
        }


        static void addMemory(void *user, DkCmdBuf cmd, size_t minimum)
        {
            Slot &slot = *static_cast<Slot *>(user);
            State *state = s_current;
            const uint32_t bytes =
                static_cast<uint32_t>(std::max<size_t>(kCommandBytes, (minimum + 0xFFFFu) & ~size_t{0xFFFFu}));
            DkMemBlockMaker maker;
            dkMemBlockMakerDefaults(&maker, state->gpu.device, bytes);
            maker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
            DkMemBlock block = dkMemBlockCreate(&maker);
            std::cerr << "[gpu] command buffer grew by " << bytes << " bytes" << std::endl;
            if (!block)
                return;
            slot.extra.push_back(block);
            dkCmdBufAddMemory(cmd, block, 0, bytes);
        }
        static State *s_current;

        bool createGpu()
        {
            if (!gpu.create())
            {
                std::cerr << "[gpu] deko3d device: failed" << std::endl;
                return false;
            }
            const nx::GpuImage *images[kSwapImages];
            DkImage const *swapImages[kSwapImages];
            for (uint32_t i = 0; i < kSwapImages; ++i)
            {
                if (!nx::createImage(gpu, framebuffers[i], DkImageFormat_RGBA8_Unorm, kScreenWidth, kScreenHeight, 1,
                                     DkImageFlags_UsageRender | DkImageFlags_UsagePresent |
                                         DkImageFlags_Usage2DEngine))
                    return false;
                images[i] = &framebuffers[i];
                swapImages[i] = &images[i]->image;
            }
            DkSwapchainMaker swapMaker;
            dkSwapchainMakerDefaults(&swapMaker, gpu.device, nwindowGetDefault(), swapImages, kSwapImages);
            swapchain = dkSwapchainCreate(&swapMaker);
            if (swapchain)
                dkSwapchainSetSwapInterval(swapchain, s_swapInterval);
            if (!swapchain)
            {
                std::cerr << "[gpu] swapchain: failed" << std::endl;
                return false;
            }
            for (Slot &slot : slots)
            {
                DkMemBlockMaker maker;
                dkMemBlockMakerDefaults(&maker, gpu.device, kCommandBytes);
                maker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
                slot.memory = dkMemBlockCreate(&maker);
                slot.bytes = kCommandBytes;
                DkCmdBufMaker cmdMaker;
                dkCmdBufMakerDefaults(&cmdMaker, gpu.device);
                cmdMaker.userData = &slot;
                cmdMaker.cbAddMem = addMemory;
                slot.cmd = dkCmdBufCreate(&cmdMaker);
                if (!slot.memory || !slot.cmd)
                    return false;
            }
            sceneReady = scene.initialize(gpu);
            if (!loading.initialize(gpu))
                std::cerr << "[loading] could not start" << std::endl;
            std::cerr << "[nx] video: deko3d, swapchain " << kScreenWidth << "x" << kScreenHeight << ", scene renderer "
                      << (sceneReady ? "ready" : "FAILED") << std::endl;
            return true;
        }

        void destroyGpu()
        {
            if (!gpu.device)
                return;
            dkQueueWaitIdle(gpu.queue);
            loading.shutdown();
            scene.shutdown();
            if (readback)
                dkMemBlockDestroy(readback);
            readback = nullptr;
            for (Slot &slot : slots)
            {
                gpu.data.free(slot.staging);
                if (slot.cmd)
                    dkCmdBufDestroy(slot.cmd);
                if (slot.memory)
                    dkMemBlockDestroy(slot.memory);
                for (DkMemBlock block : slot.extra)
                    dkMemBlockDestroy(block);
                slot = Slot{};
            }
            if (swapchain)
                dkSwapchainDestroy(swapchain);
            swapchain = nullptr;
            nx::destroyImage(gpu, target);
            nx::destroyImage(gpu, movie);
            for (nx::GpuImage &image : framebuffers)
                nx::destroyImage(gpu, image);
            gpu.destroy();
        }

        // The slot's last frame done, its command memory taken back.
        void begin(Slot &slot)
        {
            if (slot.pending)
                dkFenceWait(&slot.fence, -1);
            slot.pending = false;
            takeShot(slot);
            dkCmdBufClear(slot.cmd);
            if (!slot.extra.empty())
            {
                // It ran out: one block as large as all it took, from now on.
                uint32_t bytes = slot.bytes;
                for (DkMemBlock block : slot.extra)
                {
                    bytes += dkMemBlockGetSize(block);
                    dkMemBlockDestroy(block);
                }
                slot.extra.clear();
                dkMemBlockDestroy(slot.memory);
                DkMemBlockMaker maker;
                dkMemBlockMakerDefaults(&maker, gpu.device, bytes);
                maker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
                slot.memory = dkMemBlockCreate(&maker);
                slot.bytes = bytes;
            }
            dkCmdBufAddMemory(slot.cmd, slot.memory, 0, slot.bytes);
        }

        bool ensureImage(nx::GpuImage &image, uint32_t w, uint32_t h, uint32_t flags)
        {
            if (image && image.width == w && image.height == h)
                return true;
            if (image)
            {
                dkQueueWaitIdle(gpu.queue);
                nx::destroyImage(gpu, image);
            }
            return nx::createImage(gpu, image, DkImageFormat_RGBA8_Unorm, w, h, 1, flags);
        }

        // `from` scaled into `rect` of the framebuffer, black around it.
        void present(DkCmdBuf cmd, const nx::GpuImage &from, const nx::GpuImage &into, const Rect &rect)
        {
            DkImageView dst;
            dkImageViewDefaults(&dst, &into.image);
            if (rect.width != kScreenWidth || rect.height != kScreenHeight)
            {
                dkCmdBufBindRenderTarget(cmd, &dst, nullptr);
                const DkScissor all{0, 0, kScreenWidth, kScreenHeight};
                dkCmdBufSetScissors(cmd, 0, &all, 1);
                dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 1.0f);
            }
            dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
            DkImageView src;
            dkImageViewDefaults(&src, &from.image);
            const DkImageRect srcRect{0, 0, 0, from.width, from.height, 1};
            const DkImageRect dstRect{rect.x, rect.y, 0, rect.width, rect.height, 1};
            dkCmdBufBlitImage(cmd, &src, &srcRect, &dst, &dstRect, DkBlitFlag_FilterLinear, 0);
        }

        void tally(PS2Runtime &runtime, bool moviePlaying)
        {
            const auto now = std::chrono::steady_clock::now();
            const double elapsed = std::chrono::duration<double>(now - second).count();
            if (elapsed < 1.0)
                return;
            const uint64_t dropped = runtime.eeScheduler().droppedVBlanks();
            char line[400];
            std::snprintf(line, sizeof line,
                          "[nx] game: %.1f fps   host loop: %.0f/s   cpu %u MHz | draws in last frame: %zu   vblanks "
                          "dropped: %llu (+%llu)%s | record %.2f ms (worst %.2f), gpu wait %.2f ms | new meshes %u "
                          "textures %u (%.1f MB) evicted %u | gpu heaps: images %.0f/%.0f MB, data %.0f/%.0f MB",
                          newFrames / elapsed, loops / elapsed, mhz, draws, static_cast<unsigned long long>(dropped),
                          static_cast<unsigned long long>(dropped - droppedAtSecond), moviePlaying ? "   [movie]" : "",
                          loops ? recordMs / loops : 0.0, worstRecordMs, loops ? waitMs / loops : 0.0,
                          sceneTally.meshesCreated, sceneTally.texturesCreated, sceneTally.uploadBytes / 1048576.0,
                          sceneTally.evicted, gpu.images.used() / 1048576.0, gpu.images.reserved() / 1048576.0,
                          gpu.data.used() / 1048576.0, gpu.data.reserved() / 1048576.0);
            std::cerr << line << std::endl;
            std::fprintf(stderr,
                         "[pace] presents %u: new %u, shown again %u, game frames skipped %u, hitches %u | gpu %.1f ms "
                         "(worst %.1f, scene worst %.1f: shadows %.1f, main %.1f, post %.1f)\n",
                         loops, newFrames, repeats, skipped, hitches, gpuFrames ? gpuMsSum / gpuFrames : 0.0,
                         gpuMsWorst, sceneGpuWorst, shadowWorst, mainWorst, postWorst);
            if (!moviePlaying)
                adaptScale(gpuFrames ? gpuMsSum / gpuFrames : 0.0, gpuMsWorst);
            shadowWorst = mainWorst = postWorst = 0.0;
            repeats = skipped = hitches = gpuFrames = 0;
            gpuMsSum = gpuMsWorst = sceneGpuWorst = 0.0;

            droppedAtSecond = dropped;
            newFrames = 0;
            loops = 0;
            recordMs = worstRecordMs = waitMs = 0.0;
            sceneTally = {};
            second = now;
        }
    };

    VulkanFrontend::State *VulkanFrontend::State::s_current = nullptr;

    VulkanFrontend::VulkanFrontend(RenderSize renderSize) : m_renderSize(renderSize) {}
    VulkanFrontend::~VulkanFrontend() = default;

    bool VulkanFrontend::initialize(PS2Runtime &runtime, const char *)
    {
        m_state = std::make_unique<State>();
        State &s = *m_state;
        State::s_current = &s;
        s.mhz = cpuMhz();
        // No SDL video: the screen is deko3d's. Events for input and quit.
        if (!SDL_Init(SDL_INIT_EVENTS))
        {
            std::cerr << "[sdl] init: " << SDL_GetError() << std::endl;
            return false;
        }
        readFrameCap();
        if (!s.createGpu())
            return false;
        nx_threads::watchMain();
        nx_profile::start();
        nx_diag::start();
        s.startShots();

        const PS2Runtime::HostOptions &options = runtime.hostOptions();
        openInput();
        // Upstream asks for 512-frame periods (10.7 ms); on the Switch the
        // synth's pull then misses the device and the sound breaks up. An
        // override outranks upstream's SDL_SetHint. The period it gets is
        // measured, and the note chart is timed against that.
        SDL_SetHintWithPriority(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "1024", SDL_HINT_OVERRIDE);
        openAudio(options.mute);
        runtime.eeScheduler().setVBlankPeriod(s_gamePeriod);
        return true;
    }

    bool VulkanFrontend::frame(PS2Runtime &runtime)
    {
        nx_profile::hostFrames.fetch_add(1, std::memory_order_relaxed);
        State &s = *m_state;
        if (!appletMainLoop())
            return false;
        SDL_Event event;
        bool devicesChanged = false;
        while (SDL_PollEvent(&event))
        {
            if (event.type == SDL_EVENT_QUIT)
                return false;
            if (event.type == SDL_EVENT_JOYSTICK_ADDED || event.type == SDL_EVENT_JOYSTICK_REMOVED)
                devicesChanged = true;
        }
        pollInput(devicesChanged);


        // A playing movie's picture stands in for the game's frames, which
        // stop while PlayMovie blocks the game thread. Shown at 4:3.
        const bool moviePlaying = movie::latestPicture(s.moviePicture);

        using clock = std::chrono::steady_clock;
        const auto waitStart = clock::now();
        const uint32_t slotIndex = static_cast<uint32_t>(s.serial % kSlots);
        State::Slot &slot = s.slots[slotIndex];
        s.begin(slot);
        s.readGpuTimes(slotIndex);
        const auto fenced = clock::now();
        const int image = dkQueueAcquireImage(s.gpu.queue, s.swapchain);
        const auto acquired = clock::now();
        s.waitMs += std::chrono::duration<double, std::milli>(acquired - waitStart).count();

        // The game's newest frame, waiting up to two game frames for one, so
        // a present follows each publish and the game sets the pace.
        bool isNew = false;
        if (!moviePlaying)
            // While the loading screen animates, the loop goes at the screen's
            // pace rather than waiting on the game's first frames.
            isNew = frames().latest(s.shown, s.loading.active()
                                                 ? std::chrono::microseconds(1000)
                                                 : std::chrono::duration_cast<std::chrono::microseconds>(s_gamePeriod * 2));
        if (isNew || moviePlaying)
            s.loading.gameFrame(moviePlaying);
        if (isNew)
        {
            ++s.newFrames;
            s.draws = s.shown.draws.size();
            const uint64_t published = frames().published();
            if (s.lastPublished && published > s.lastPublished + 1u)
                s.skipped += static_cast<uint32_t>(published - s.lastPublished - 1u);
            s.lastPublished = published;
        }
        else if (!moviePlaying)
            ++s.repeats;
        ++s.loops;

        const auto recordStart = clock::now();
        DkCmdBuf cmd = slot.cmd;
        s.gpu.bindTables(cmd);
        s.stamp(cmd, slotIndex, 0);
        if (s.gpuTimes[slotIndex])
        {
            std::memset(static_cast<uint8_t *>(s.gpuTimes[slotIndex].cpu()) + 3u * State::kStampBytes, 0,
                        3u * State::kStampBytes);
            s.scene.setStamps(s.gpuTimes[slotIndex].gpu() + 3u * State::kStampBytes);
        }
        const nx::GpuImage &fb = s.framebuffers[image];
        bool drawn = false;
        if (moviePlaying && s.moviePicture.width && s.moviePicture.height &&
            s.moviePicture.rgba.size() >= static_cast<size_t>(s.moviePicture.width) * s.moviePicture.height * 4u)
        {
            const uint32_t w = s.moviePicture.width, h = s.moviePicture.height;
            const uint32_t bytes = w * h * 4u;
            if (slot.staging.size < bytes)
            {
                s.gpu.data.free(slot.staging);
                slot.staging = s.gpu.data.alloc(bytes, 256u);
            }
            if (slot.staging && s.ensureImage(s.movie, w, h, DkImageFlags_Usage2DEngine))
            {
                std::memcpy(slot.staging.cpu(), s.moviePicture.rgba.data(), bytes);
                DkImageView view;
                dkImageViewDefaults(&view, &s.movie.image);
                const DkCopyBuf src{slot.staging.gpu(), 0, 0};
                const DkImageRect rect{0, 0, 0, w, h, 1};
                dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
                dkCmdBufCopyBufferToImage(cmd, &src, &view, &rect, 0);
                s.present(cmd, s.movie, fb, pictureRect(4.0f / 3.0f));
                drawn = true;
            }
        }
        else if (s.sceneReady)
        {
            const Rect rect = pictureRect(s.shown.displayAspect);
            uint32_t drawWidth = rect.width, drawHeight = rect.height;
            s.scaledSize(rect, drawWidth, drawHeight);
            if (s.ensureImage(s.target, drawWidth, drawHeight,
                              DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine) &&
                s.scene.record(cmd, s.shown, s.target.image, drawWidth, drawHeight, s.serial + 1u))
            {
                s.stamp(cmd, slotIndex, 1);
                std::string shotName;
                if (s.wantShot(shotName) && s.recordShot(cmd, slot, s.target, shotName))
                {
                    std::fprintf(stderr, "[shot] frame: %zu draws, clear %.2f %.2f %.2f %.2f, %s lighting\n",
                                 s.shown.draws.size(), s.shown.clear[0], s.shown.clear[1], s.shown.clear[2],
                                 s.shown.clear[3], s.shown.hdLighting ? "360" : "PS2");
                }
                s.present(cmd, s.target, fb, rect);
                drawn = true;
            }
            const SceneStats stats = s.scene.stats();
            s.sceneTally.meshesCreated += stats.meshesCreated;
            s.sceneTally.texturesCreated += stats.texturesCreated;
            s.sceneTally.uploadBytes += stats.uploadBytes;
            s.sceneTally.evicted += stats.evicted;
        }
        if (!drawn)
        {
            DkImageView dst;
            dkImageViewDefaults(&dst, &fb.image);
            dkCmdBufBindRenderTarget(cmd, &dst, nullptr);
            const DkScissor all{0, 0, kScreenWidth, kScreenHeight};
            dkCmdBufSetScissors(cmd, 0, &all, 1);
            dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 1.0f);
        }
        s.loading.draw(cmd, fb);
        s.stamp(cmd, slotIndex, 2);
        s.gpuTimed[slotIndex] = true;
        dkCmdBufSignalFence(cmd, &slot.fence, true);
        const DkCmdList list = dkCmdBufFinishList(cmd);
        dkQueueSubmitCommands(s.gpu.queue, list);
        dkQueuePresentImage(s.gpu.queue, s.swapchain, image);
        slot.pending = true;
        ++s.serial;
        const double recorded = std::chrono::duration<double, std::milli>(clock::now() - recordStart).count();
        s.recordMs += recorded;
        s.worstRecordMs = std::max(s.worstRecordMs, recorded);
        // A loop far past a game frame: where it went, and the frame's
        // own I/O and lock waits (switch/src/nx_diag.cpp).
        {
            const auto loopEnd = clock::now();
            const nx_diag::FrameWaits waits = nx_diag::take(false);
            const auto ms = [](auto from, auto to) { return std::chrono::duration<double, std::milli>(to - from).count(); };
            if (s.lastLoopEnd != clock::time_point{})
            {
                const double loopMs = ms(s.lastLoopEnd, loopEnd);
                if (loopMs >= State::kHitchMs)
                {
                    ++s.hitches;
                    std::fprintf(stderr,
                                 "[hitch] host %.1f ms: before %.1f, fence %.1f, acquire %.1f, game frame wait %.1f, "
                                 "record %.1f (%zu draws%s), submit %.1f | io %.1f ms (%llu), locks %.1f ms | gpu "
                                 "last %.1f ms (scene %.1f: shadows %.1f, main %.1f, post %.1f)\n",
                                 loopMs, ms(s.lastLoopEnd, waitStart), ms(waitStart, fenced), ms(fenced, acquired),
                                 ms(acquired, recordStart), recorded, s.shown.draws.size(), isNew ? ", new" : "",
                                 ms(recordStart, loopEnd) - recorded, waits.ioUs / 1000.0,
                                 static_cast<unsigned long long>(waits.ioOps), waits.lockUs / 1000.0, s.lastGpuMs,
                                 s.lastSceneGpuMs, s.lastShadowMs, s.lastMainMs, s.lastPostMs);
                }
            }
            s.lastLoopEnd = loopEnd;
        }
        if (dkQueueIsInErrorState(s.gpu.queue))
        {
            std::cerr << "[gpu] queue in error state after frame " << s.serial << " (" << s.shown.draws.size()
                      << " draws)" << std::endl;
            return false;
        }
        s.tally(runtime, moviePlaying);
        return true;
    }

    void VulkanFrontend::shutdown(PS2Runtime &)
    {
        if (!m_state)
            return;
        State &s = *m_state;
        closeAudio();
        closeInput();
        s.stopShots();
        s.destroyGpu();
        SDL_Quit();
        State::s_current = nullptr;
        m_state.reset();
    }
}
