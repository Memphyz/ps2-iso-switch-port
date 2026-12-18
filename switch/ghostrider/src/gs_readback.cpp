// Asynchronous readback of the GS's presented frame.
//
// In switch-mesa the GS's contexts do not really share objects with the
// host's (docs/jogos/god-of-war/renderer.md), so each frame goes through RAM:
// GSHwBackend::Present ends in a glReadPixels into client memory. That call
// waits until the GPU has finished the whole frame, and while it waits the GS
// thread queues nothing: CPU and GPU take turns. A pixel buffer object does
// not help: this nouveau has no blit-based readback, and Mesa maps the
// renderbuffer through the CPU, waiting all the same.
//
// This hook has a compute shader copy the frame (the texture attached to the
// read framebuffer) into a persistently mapped buffer, fences it, and hands
// back the previous frame's copy. The frame on screen is one frame late, and
// the GS thread queues the next frame while the GPU draws the current one.
// Only the call from GSHwBackend::Present is changed (its return address lies
// inside that function); every other glReadPixels stays as it was.
// GOW_GL_ASYNC_READBACK=0 turns it off.

#include <EGL/egl.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#include <switch.h>

extern "C" void *gow_gl_wrap(const char *name, void *real);
extern "C" int gow_gl_release_all(void);
extern "C" void gow_gl_retake(int depth);
// GSHwBackend::Present(GSPresentationRequest const&)
extern "C" char _ZN11GSHwBackend7PresentERK21GSPresentationRequest[];

namespace
{
    constexpr unsigned kRgba = 0x1908, kUnsignedByte = 0x1401, kTexture2D = 0x0DE1, kTexture0 = 0x84C0, kTextureKind = 0x1702;
    constexpr unsigned kReadFramebuffer = 0x8CA8, kColorAttachment0 = 0x8CE0, kAttachmentObjectType = 0x8CD0,
                       kAttachmentObjectName = 0x8CD1, kAttachmentTextureLevel = 0x8CD2;
    constexpr unsigned kReadBuffer = 0x0C02, kPixelPackBufferBinding = 0x88ED, kActiveTexture = 0x84E0,
                       kCurrentProgram = 0x8B8D, kArrayBuffer = 0x8892, kArrayBufferBinding = 0x8894;
    constexpr unsigned kShaderStorageBuffer = 0x90D2;
    constexpr unsigned kMapReadBit = 0x0001, kMapPersistentBit = 0x0040, kMapCoherentBit = 0x0080;
    constexpr unsigned kSyncGpuCommandsComplete = 0x9117, kSyncFlushCommandsBit = 0x00000001;
    constexpr unsigned kComputeShader = 0x91B9, kCompileStatus = 0x8B81, kLinkStatus = 0x8B82, kAllBarrierBits = 0xFFFFFFFFu;
    constexpr uint64_t kWaitForever = 0xFFFFFFFFFFFFFFFFull;
    // GSHwBackend::Present is 0x1fe0 bytes in the current build; a little
    // margin is harmless, the next functions do not read RGBA frames at 0,0.
    constexpr uintptr_t kPresentSize = 0x2400;
    // Texture unit and storage buffer binding the hook uses; the GS's shaders
    // use neither.
    constexpr unsigned kUnit = 15, kStorageBinding = 15;

    using ReadPixelsFn = void (*)(int, int, int, int, unsigned, unsigned, void *);
    struct Api
    {
        ReadPixelsFn readPixels;
        void (*genBuffers)(int, unsigned *);
        void (*deleteBuffers)(int, const unsigned *);
        void (*bindBuffer)(unsigned, unsigned);
        void (*bindBufferBase)(unsigned, unsigned, unsigned);
        void (*bufferStorage)(unsigned, intptr_t, const void *, unsigned);
        void *(*mapBufferRange)(unsigned, intptr_t, intptr_t, unsigned);
        void *(*fenceSync)(unsigned, unsigned);
        unsigned (*clientWaitSync)(void *, unsigned, uint64_t);
        void (*deleteSync)(void *);
        void (*getIntegerv)(unsigned, int *);
        void (*getFramebufferAttachmentParameteriv)(unsigned, unsigned, unsigned, int *);
        unsigned (*createShader)(unsigned);
        void (*shaderSource)(unsigned, int, const char *const *, const int *);
        void (*compileShader)(unsigned);
        void (*getShaderiv)(unsigned, unsigned, int *);
        void (*getShaderInfoLog)(unsigned, int, int *, char *);
        unsigned (*createProgram)();
        void (*attachShader)(unsigned, unsigned);
        void (*linkProgram)(unsigned);
        void (*getProgramiv)(unsigned, unsigned, int *);
        int (*getUniformLocation)(unsigned, const char *);
        void (*programUniform4i)(unsigned, int, int, int, int, int);
        void (*programUniform2i)(unsigned, int, int, int);
        void (*useProgram)(unsigned);
        void (*activeTexture)(unsigned);
        void (*bindTexture)(unsigned, unsigned);
        void (*dispatchCompute)(unsigned, unsigned, unsigned);
        void (*memoryBarrier)(unsigned);
        void (*flush)();
    } s_gl;

    template <typename Fn>
    void load(Fn &fn, const char *name)
    {
        fn = reinterpret_cast<Fn>(gow_gl_wrap(name, reinterpret_cast<void *>(eglGetProcAddress(name))));
    }

    struct Slot
    {
        unsigned buffer = 0;
        const uint8_t *map = nullptr;
        void *fence = nullptr;
        int width = 0, height = 0;
    };
    constexpr int kSlots = 4;
    // Only the GS worker thread presents. With GOW_GL_HOST_COPY the host's
    // hook reads a slot's map/width/height while s_share.reading names it.
    struct State
    {
        EGLContext context = EGL_NO_CONTEXT;
        Slot slots[kSlots];
        unsigned next = 0;
        unsigned program = 0, markerProgram = 0;
        int size = -1, markerArgs = -1;
        bool failed = false;
    } s_state;

    // GOW_GL_HOST_COPY=1: the GS does not wait for its frame nor copy it out.
    // It leaves the compute copy in a slot, has the GPU write the frame's
    // sequence number after it (a marker past the pixels), and hands back a
    // 16-byte ticket instead of the pixels. The frame goes through the
    // runtime's RAM path as it is (only row 0's first bytes are read) to the
    // host's glTexSubImage2D, whose hook (gow_gs_readback_host_hook) waits for
    // the marker and uploads straight from the slot: the wait and the 1.3 MB
    // copy move from the GS worker, the bottleneck, to the host, mostly idle.
    bool hostCopy()
    {
        static const bool on = [] {
            const char *v = std::getenv("GOW_GL_HOST_COPY");
            return v && v[0] == '1';
        }();
        return on;
    }
    constexpr uint32_t kMagic = 0x47574843u;
    struct Ticket
    {
        uint32_t magic, slot, sequence, check;
    };
    // Which slots the GS may write: never the latest published (the host may
    // still take it) nor the one the host is reading. slotSequence[i] == 0
    // while slot i is being rewritten.
    std::mutex s_shareMutex;
    struct Share
    {
        uint32_t sequence = 0;
        int latest = -1, reading = -1;
        uint32_t slotSequence[kSlots] = {};
    } s_share;

    bool enabled()
    {
        static const bool on = [] {
            const char *v = std::getenv("GOW_GL_ASYNC_READBACK");
            return !v || v[0] != '0';
        }();
        return on;
    }

    unsigned buildProgram()
    {
        char source[1024];
        std::snprintf(source, sizeof source,
                      "#version 430 core\n"
                      "layout(local_size_x = 8, local_size_y = 8) in;\n"
                      "uniform ivec4 uSize; // width, height, level\n"
                      "layout(binding = %u) uniform sampler2D uFrame;\n"
                      "layout(std430, binding = %u) writeonly buffer Out { uint pixels[]; };\n"
                      "void main()\n"
                      "{\n"
                      "    ivec2 p = ivec2(gl_GlobalInvocationID.xy);\n"
                      "    if (p.x >= uSize.x || p.y >= uSize.y) return;\n"
                      "    pixels[p.y * uSize.x + p.x] = packUnorm4x8(texelFetch(uFrame, p, uSize.z));\n"
                      "}\n",
                      kUnit, kStorageBinding);
        const char *text = source;
        const unsigned shader = s_gl.createShader(kComputeShader);
        s_gl.shaderSource(shader, 1, &text, nullptr);
        s_gl.compileShader(shader);
        int ok = 0;
        s_gl.getShaderiv(shader, kCompileStatus, &ok);
        if (!ok)
        {
            char log[512] = {};
            s_gl.getShaderInfoLog(shader, sizeof log, nullptr, log);
            std::fprintf(stderr, "[gs-readback] readback shader does not compile: %s\n", log);
            return 0;
        }
        const unsigned program = s_gl.createProgram();
        s_gl.attachShader(program, shader);
        s_gl.linkProgram(program);
        s_gl.getProgramiv(program, kLinkStatus, &ok);
        return ok ? program : 0;
    }

    // One invocation: writes the frame's sequence number past its pixels.
    unsigned buildMarkerProgram()
    {
        char source[512];
        std::snprintf(source, sizeof source,
                      "#version 430 core\n"
                      "layout(local_size_x = 1) in;\n"
                      "uniform ivec2 uArgs; // index, sequence\n"
                      "layout(std430, binding = %u) writeonly buffer Out { uint words[]; };\n"
                      "void main() { words[uArgs.x] = uint(uArgs.y); }\n",
                      kStorageBinding);
        const char *text = source;
        const unsigned shader = s_gl.createShader(kComputeShader);
        s_gl.shaderSource(shader, 1, &text, nullptr);
        s_gl.compileShader(shader);
        int ok = 0;
        s_gl.getShaderiv(shader, kCompileStatus, &ok);
        if (!ok)
            return 0;
        const unsigned program = s_gl.createProgram();
        s_gl.attachShader(program, shader);
        s_gl.linkProgram(program);
        s_gl.getProgramiv(program, kLinkStatus, &ok);
        return ok ? program : 0;
    }

    bool setUp(State &state)
    {
        const EGLContext context = eglGetCurrentContext();
        if (state.context == context)
            return !state.failed;
        state = State{};
        state.context = context;
        state.program = buildProgram();
        if (state.program)
            state.size = s_gl.getUniformLocation(state.program, "uSize");
        if (hostCopy())
        {
            state.markerProgram = buildMarkerProgram();
            if (state.markerProgram)
                state.markerArgs = s_gl.getUniformLocation(state.markerProgram, "uArgs");
        }
        state.failed = state.program == 0 || (hostCopy() && state.markerProgram == 0);
        std::fprintf(stderr, "[gs-readback] asynchronous presentation readback by compute shader: %s\n",
                     state.failed ? "off (setup failed)" : "on");
        return !state.failed;
    }

    // (Re)creates slot's buffer for a width x height frame.
    bool shape(Slot &slot, int width, int height)
    {
        if (slot.buffer && slot.width == width && slot.height == height)
            return slot.map != nullptr;
        if (slot.fence)
        {
            s_gl.clientWaitSync(slot.fence, kSyncFlushCommandsBit, kWaitForever);
            s_gl.deleteSync(slot.fence);
            slot.fence = nullptr;
        }
        if (slot.buffer)
            s_gl.deleteBuffers(1, &slot.buffer);
        int previous = 0;
        s_gl.getIntegerv(kArrayBufferBinding, &previous);
        s_gl.genBuffers(1, &slot.buffer);
        s_gl.bindBuffer(kArrayBuffer, slot.buffer);
        // a word past the pixels for GOW_GL_HOST_COPY's marker
        const intptr_t bytes = static_cast<intptr_t>(width) * height * 4 + 64;
        // GOW_GL_READBACK_COHERENT=1 maps the buffer coherent. Without it the
        // dispatch's memoryBarrier(ALL), which includes the client mapped
        // buffer bit, makes the writes visible before the fence.
        static const bool coherent = [] {
            const char *v = std::getenv("GOW_GL_READBACK_COHERENT");
            return v && v[0] == '1';
        }();
        const unsigned flags = kMapReadBit | kMapPersistentBit | (coherent ? kMapCoherentBit : 0u);
        s_gl.bufferStorage(kArrayBuffer, bytes, nullptr, flags);
        slot.map = static_cast<const uint8_t *>(s_gl.mapBufferRange(kArrayBuffer, 0, bytes, flags));
        s_gl.bindBuffer(kArrayBuffer, static_cast<unsigned>(previous));
        slot.width = width;
        slot.height = height;
        return slot.map != nullptr;
    }

    // GOW_GL_READBACK_DIAG=1: every 5 s, the time spent waiting and copying.
    struct Diag
    {
        bool on = std::getenv("GOW_GL_READBACK_DIAG") != nullptr;
        uint64_t waitTicks = 0, copyTicks = 0, frames = 0, last = 0;
        void report()
        {
            const uint64_t now = armGetSystemTick();
            if (!last)
                last = now;
            if (armTicksToNs(now - last) < 5000000000ull)
                return;
            std::fprintf(stderr, "[gs-readback] frames=%llu wait_ms=%.1f copy_ms=%.1f\n", (unsigned long long)frames,
                         armTicksToNs(waitTicks) / 1e6, armTicksToNs(copyTicks) / 1e6);
            waitTicks = copyTicks = frames = 0;
            last = now;
        }
    } s_diag;

    void copyOut(Slot &slot, void *pixels)
    {
        const uint64_t t0 = armGetSystemTick();
        // Mesa's nouveau spins on the fence (nvc0_screen_fence_update), with
        // the GL lock held: poll it instead, and sleep without the lock, so
        // the host and the other threads' cores get the time.
        constexpr unsigned kAlreadySignaled = 0x911A, kConditionSatisfied = 0x911C;
        unsigned status = s_gl.clientWaitSync(slot.fence, kSyncFlushCommandsBit, 0);
        for (int spins = 0; status != kAlreadySignaled && status != kConditionSatisfied; ++spins)
        {
            if (spins > 20000) // 2 s or more: give up polling
            {
                s_gl.clientWaitSync(slot.fence, kSyncFlushCommandsBit, kWaitForever);
                break;
            }
            const int depth = gow_gl_release_all();
            svcSleepThread(100000);
            gow_gl_retake(depth);
            status = s_gl.clientWaitSync(slot.fence, 0, 0);
        }
        s_gl.deleteSync(slot.fence);
        slot.fence = nullptr;
        const uint64_t t1 = armGetSystemTick();
        std::memcpy(pixels, slot.map, static_cast<size_t>(slot.width) * slot.height * 4u);
        if (s_diag.on)
        {
            const uint64_t t2 = armGetSystemTick();
            s_diag.waitTicks += t1 - t0;
            s_diag.copyTicks += t2 - t1;
            ++s_diag.frames;
            s_diag.report();
        }
    }

    // The compute copy of one dispatch (the caller restores nothing else).
    void dispatchCopy(const State &state, unsigned texture, int level, int width, int height, unsigned buffer)
    {
        int program = 0, active = 0;
        s_gl.getIntegerv(kCurrentProgram, &program);
        s_gl.getIntegerv(kActiveTexture, &active);
        s_gl.activeTexture(kTexture0 + kUnit);
        s_gl.bindTexture(kTexture2D, texture);
        s_gl.bindBufferBase(kShaderStorageBuffer, kStorageBinding, buffer);
        s_gl.programUniform4i(state.program, state.size, width, height, level, 0);
        s_gl.memoryBarrier(kAllBarrierBits);
        s_gl.useProgram(state.program);
        s_gl.dispatchCompute((static_cast<unsigned>(width) + 7u) / 8u, (static_cast<unsigned>(height) + 7u) / 8u, 1u);
        s_gl.memoryBarrier(kAllBarrierBits);
        s_gl.useProgram(static_cast<unsigned>(program));
        s_gl.bindBufferBase(kShaderStorageBuffer, kStorageBinding, 0);
        s_gl.bindTexture(kTexture2D, 0);
        s_gl.activeTexture(static_cast<unsigned>(active));
    }

    // GOW_GL_MAX_BACKLOG=<n> (2 by default, 0: no limit): the GS goes on only
    // when the GPU has finished the frame n before this one. Without a limit, a
    // GPU slower than the game falls further behind with every frame, and the
    // host, which waits for the newest, showed under two frames a second while
    // the GPU drew some twenty (scales 1.6 and 2, 2026-12-14). The wait is
    // outside the GL lock, as copyOut's.
    void limitBacklog(const State &state, uint32_t sequence)
    {
        static const uint32_t limit = [] {
            const char *v = std::getenv("GOW_GL_MAX_BACKLOG");
            const long n = v ? std::strtol(v, nullptr, 10) : 2;
            return static_cast<uint32_t>(n < 0 ? 0 : n > kSlots - 2 ? kSlots - 2 : n);
        }();
        if (!limit || sequence <= limit)
            return;
        const uint32_t wanted = sequence - limit;
        const volatile uint32_t *marker = nullptr;
        {
            std::lock_guard<std::mutex> guard(s_shareMutex);
            for (int i = 0; i < kSlots; ++i)
                if (s_share.slotSequence[i] == wanted && state.slots[i].map)
                    marker = reinterpret_cast<const volatile uint32_t *>(
                        state.slots[i].map + static_cast<size_t>(state.slots[i].width) * state.slots[i].height * 4u);
        }
        if (!marker || *marker == wanted) // only this thread rewrites the slots
            return;
        const int depth = gow_gl_release_all();
        for (int spins = 0; *marker != wanted && spins < 5000; ++spins) // half a second at most
            svcSleepThread(100000);
        gow_gl_retake(depth);
    }

    // dynamic_scale.cpp, on the GS thread: has the GPU finished the newest frame
    // it was given? True when there is none to ask about.
    bool newestFrameDone(const State &state)
    {
        std::lock_guard<std::mutex> guard(s_shareMutex);
        const int i = s_share.latest;
        if (i < 0 || !state.slots[i].map || !s_share.slotSequence[i])
            return true;
        const Slot &slot = state.slots[i];
        const volatile uint32_t *marker =
            reinterpret_cast<const volatile uint32_t *>(slot.map + static_cast<size_t>(slot.width) * slot.height * 4u);
        return *marker == s_share.slotSequence[i];
    }

    // GOW_GL_HOST_COPY: queue the copy and the marker, hand back a ticket.
    void publishToHost(State &state, unsigned texture, int level, int width, int height, void *pixels)
    {
        int index = -1;
        uint32_t sequence = 0;
        {
            std::lock_guard<std::mutex> guard(s_shareMutex);
            for (int i = 0; i < kSlots && index < 0; ++i)
            {
                const int k = static_cast<int>((state.next + static_cast<unsigned>(i)) % kSlots);
                if (k != s_share.latest && k != s_share.reading)
                    index = k;
            }
            if (index >= 0)
            {
                s_share.slotSequence[index] = 0;
                sequence = ++s_share.sequence;
            }
        }
        Slot &slot = state.slots[index >= 0 ? index : 0];
        if (index < 0 || !shape(slot, width, height))
        {
            s_gl.readPixels(0, 0, width, height, kRgba, kUnsignedByte, pixels);
            return;
        }
        state.next = static_cast<unsigned>(index + 1) % kSlots;
        dispatchCopy(state, texture, level, width, height, slot.buffer);
        int program = 0;
        s_gl.getIntegerv(kCurrentProgram, &program);
        s_gl.bindBufferBase(kShaderStorageBuffer, kStorageBinding, slot.buffer);
        s_gl.programUniform2i(state.markerProgram, state.markerArgs, width * height, static_cast<int>(sequence));
        s_gl.useProgram(state.markerProgram);
        s_gl.dispatchCompute(1u, 1u, 1u);
        s_gl.memoryBarrier(kAllBarrierBits);
        s_gl.useProgram(static_cast<unsigned>(program));
        s_gl.bindBufferBase(kShaderStorageBuffer, kStorageBinding, 0);
        s_gl.flush();
        {
            std::lock_guard<std::mutex> guard(s_shareMutex);
            s_share.slotSequence[index] = sequence;
            s_share.latest = index;
        }
        const Ticket ticket{kMagic, static_cast<uint32_t>(index), sequence, kMagic ^ sequence ^ static_cast<uint32_t>(index)};
        std::memcpy(pixels, &ticket, sizeof ticket);
        limitBacklog(state, sequence);
    }

    // Host side of GOW_GL_HOST_COPY: raylib's glTexSubImage2D of a ticket.
    using TexSubImage2DFn = void (*)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
    TexSubImage2DFn s_hostNext = nullptr;
    struct HostDiag
    {
        bool on = std::getenv("GOW_GL_READBACK_DIAG") != nullptr;
        uint64_t waitTicks = 0, uploadTicks = 0, frames = 0, dropped = 0, repeated = 0, last = 0;
    } s_hostDiag;
    void (*s_hostGetIntegerv)(unsigned, int *) = nullptr;
    void (*s_hostTexParameteri)(unsigned, unsigned, int) = nullptr;
    unsigned s_clampedTexture = ~0u;
    uint32_t s_lastSequence = 0; // the frame the host uploaded last (the host's thread only)
    constexpr unsigned kTextureWrapS = 0x2802, kTextureWrapT = 0x2803;
    constexpr int kClampToEdge = 0x812F;
    constexpr unsigned kTextureBinding2D = 0x8069;

    void hostTexSubImage2D(unsigned target, int level, int x, int y, int width, int height, unsigned format, unsigned type,
                           const void *pixels)
    {
        Ticket ticket{};
        if (pixels)
            std::memcpy(&ticket, pixels, sizeof ticket);
        if (!pixels || ticket.magic != kMagic || ticket.check != (kMagic ^ ticket.sequence ^ ticket.slot) ||
            ticket.slot >= static_cast<uint32_t>(kSlots) || ticket.sequence == 0)
        {
            // The runtime's "no frame yet" picture is magenta, to be noticed while
            // developing; on the console it is black, and noted in the log.
            constexpr uint32_t kMagenta = 0xFFFF00FFu;
            if (pixels && format == kRgba && type == kUnsignedByte && width >= 256 && height >= 256)
            {
                const uint32_t *px = static_cast<const uint32_t *>(pixels);
                const size_t count = static_cast<size_t>(width) * height;
                if (px[0] == kMagenta && px[count / 2] == kMagenta && px[count - 1] == kMagenta)
                {
                    std::fprintf(stderr, "[gs-readback] no frame to show: black instead of the magenta placeholder\n");
                    const std::vector<uint32_t> black(count, 0xFF000000u);
                    s_hostNext(target, level, x, y, width, height, format, type, black.data());
                    return;
                }
            }
            s_hostNext(target, level, x, y, width, height, format, type, pixels);
            return;
        }
        // the host asks for the same frame again (one upload per host present):
        // its texture already holds it
        static unsigned s_lastTexture = ~0u;
        int bound = 0;
        if (s_hostGetIntegerv)
            s_hostGetIntegerv(kTextureBinding2D, &bound);
        if (ticket.sequence == s_lastSequence && static_cast<unsigned>(bound) == s_lastTexture)
        {
            ++s_hostDiag.repeated;
            return;
        }
        // The newest frame the GPU has finished, not always the newest queued:
        // with the GPU near its limit, waiting for the ticket's own frame cost
        // the host every second one. A frame about to be done is waited for
        // (GOW_GL_HOST_WAIT_US, 8 ms by default).
        static const uint64_t patience = [] {
            const char *v = std::getenv("GOW_GL_HOST_WAIT_US");
            return (v ? std::strtoull(v, nullptr, 10) : 8000ull) * 1000ull;
        }();
        const bool sameTexture = static_cast<unsigned>(bound) == s_lastTexture;
        const uint64_t t0 = armGetSystemTick();
        int index = -1;
        uint32_t sequence = 0;
        for (;;)
        {
            const uint64_t waited = armTicksToNs(armGetSystemTick() - t0);
            {
                std::lock_guard<std::mutex> guard(s_shareMutex);
                index = -1;
                sequence = sameTexture ? s_lastSequence : 0u;
                uint32_t newest = 0;
                for (int i = 0; i < kSlots; ++i)
                {
                    const uint32_t candidate = s_share.slotSequence[i];
                    newest = candidate > newest ? candidate : newest;
                    const Slot &at = s_state.slots[i];
                    if (candidate <= sequence || !at.map)
                        continue;
                    if (*reinterpret_cast<const volatile uint32_t *>(at.map + static_cast<size_t>(at.width) * at.height * 4u) !=
                        candidate)
                        continue;
                    index = i;
                    sequence = candidate;
                }
                // done when it is the newest of all, or the patience is over
                if (index >= 0 && (sequence == newest || waited >= patience))
                {
                    s_share.reading = index;
                    break;
                }
            }
            // nothing new is ready: the picture on screen stays (a new texture has none, so it waits on)
            if (waited >= (sameTexture ? patience : 2000000000ull))
            {
                ++s_hostDiag.dropped;
                return;
            }
            svcSleepThread(100000);
        }
        const Slot &slot = s_state.slots[index];
        const uint64_t t1 = armGetSystemTick();
        const int w = slot.width < width ? slot.width : width, h = slot.height < height ? slot.height : height;
        static bool s_logged = false;
        if (!s_logged)
        {
            s_logged = true;
            std::fprintf(stderr, "[gs-readback] host upload %dx%d, frame %ux%u\n", width, height, slot.width, slot.height);
        }
        s_hostNext(target, level, x, y, w, h, format, type, slot.map);
        // The last column and row of the GS frame come out with stray colours
        // (a one-pixel purple or green line on the right and at the bottom),
        // and a texture larger than the frame holds nothing past it for a
        // clamped sample: the column and row before them go over them and one
        // past, if the texture has room (the buffer is mapped read-only)
        if (w > 2 && h > 2)
        {
            const int cols = width > w ? 2 : 1, rows = height > h ? 2 : 1;
            const uint8_t *before = slot.map + (static_cast<size_t>(h) - 2) * slot.width * 4u;
            for (int r = 0; r < rows; ++r)
                s_hostNext(target, level, x, y + h - 1 + r, w, 1, format, type, before);
            // after the rows, so the corner gets the column's colour too
            const int tall = h - 1 + rows;
            thread_local std::vector<uint32_t> column;
            column.resize(static_cast<size_t>(tall) * cols);
            const uint32_t *px = reinterpret_cast<const uint32_t *>(slot.map);
            for (int row = 0; row < tall; ++row)
                for (int c = 0; c < cols; ++c)
                    column[static_cast<size_t>(row) * cols + c] =
                        px[(row < h - 2 ? row : h - 2) * static_cast<size_t>(slot.width) + (w - 2)];
            s_hostNext(target, level, x + w - 1, y, cols, tall, format, type, column.data());
        }
        // the host's scaler (bicubic + sharpen, gs_host_present.cpp) reads texels
        // around each one: with the default repeat wrap, the frame's edges blend
        // in the opposite edge, a one-pixel coloured line around the picture
        if (s_hostTexParameteri && static_cast<unsigned>(bound) != s_clampedTexture)
        {
            s_hostTexParameteri(target, kTextureWrapS, kClampToEdge);
            s_hostTexParameteri(target, kTextureWrapT, kClampToEdge);
            s_clampedTexture = static_cast<unsigned>(bound);
        }
        s_lastSequence = sequence;
        s_lastTexture = static_cast<unsigned>(bound);
        {
            std::lock_guard<std::mutex> guard(s_shareMutex);
            s_share.reading = -1;
        }
        if (s_hostDiag.on)
        {
            const uint64_t t2 = armGetSystemTick();
            s_hostDiag.waitTicks += t1 - t0;
            s_hostDiag.uploadTicks += t2 - t1;
            ++s_hostDiag.frames;
            if (!s_hostDiag.last)
                s_hostDiag.last = t2;
            if (armTicksToNs(t2 - s_hostDiag.last) >= 5000000000ull)
            {
                std::fprintf(stderr, "[gs-readback] host frames=%llu repeated=%llu dropped=%llu wait_ms=%.1f upload_ms=%.1f\n",
                             (unsigned long long)s_hostDiag.frames, (unsigned long long)s_hostDiag.repeated,
                             (unsigned long long)s_hostDiag.dropped,
                             armTicksToNs(s_hostDiag.waitTicks) / 1e6, armTicksToNs(s_hostDiag.uploadTicks) / 1e6);
                s_hostDiag.waitTicks = s_hostDiag.uploadTicks = s_hostDiag.frames = s_hostDiag.dropped = s_hostDiag.repeated = 0;
                s_hostDiag.last = t2;
            }
        }
    }

    void readPixelsHook(int x, int y, int width, int height, unsigned format, unsigned type, void *pixels)
    {
        const auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
        const auto present = reinterpret_cast<uintptr_t>(_ZN11GSHwBackend7PresentERK21GSPresentationRequest);
        int packBinding = 0, readBuffer = 0, kind = 0, texture = 0, level = 0;
        if (!enabled() || caller < present || caller >= present + kPresentSize || x != 0 || y != 0 || format != kRgba ||
            type != kUnsignedByte || width <= 0 || height <= 0 || !pixels ||
            (s_gl.getIntegerv(kPixelPackBufferBinding, &packBinding), packBinding != 0) ||
            (s_gl.getIntegerv(kReadBuffer, &readBuffer), static_cast<unsigned>(readBuffer) != kColorAttachment0) ||
            (s_gl.getFramebufferAttachmentParameteriv(kReadFramebuffer, kColorAttachment0, kAttachmentObjectType, &kind),
             static_cast<unsigned>(kind) != kTextureKind) ||
            !setUp(s_state))
        {
            s_gl.readPixels(x, y, width, height, format, type, pixels);
            return;
        }
        s_gl.getFramebufferAttachmentParameteriv(kReadFramebuffer, kColorAttachment0, kAttachmentObjectName, &texture);
        s_gl.getFramebufferAttachmentParameteriv(kReadFramebuffer, kColorAttachment0, kAttachmentTextureLevel, &level);
        State &state = s_state;
        if (hostCopy())
        {
            publishToHost(state, static_cast<unsigned>(texture), level, width, height, pixels);
            return;
        }
        Slot &slot = state.slots[state.next];
        Slot &previous = state.slots[state.next ^ 1u];
        if (slot.fence)
        {
            // never collected (the size changed in between): drop it
            s_gl.clientWaitSync(slot.fence, kSyncFlushCommandsBit, kWaitForever);
            s_gl.deleteSync(slot.fence);
            slot.fence = nullptr;
        }
        if (!shape(slot, width, height))
        {
            s_gl.readPixels(x, y, width, height, format, type, pixels);
            return;
        }
        state.next ^= 1u;

        int program = 0, active = 0;
        s_gl.getIntegerv(kCurrentProgram, &program);
        s_gl.getIntegerv(kActiveTexture, &active);
        s_gl.activeTexture(kTexture0 + kUnit);
        s_gl.bindTexture(kTexture2D, static_cast<unsigned>(texture));
        s_gl.bindBufferBase(kShaderStorageBuffer, kStorageBinding, slot.buffer);
        s_gl.programUniform4i(state.program, state.size, width, height, level, 0);
        s_gl.memoryBarrier(kAllBarrierBits);
        s_gl.useProgram(state.program);
        s_gl.dispatchCompute((static_cast<unsigned>(width) + 7u) / 8u, (static_cast<unsigned>(height) + 7u) / 8u, 1u);
        s_gl.memoryBarrier(kAllBarrierBits);
        s_gl.useProgram(static_cast<unsigned>(program));
        s_gl.bindBufferBase(kShaderStorageBuffer, kStorageBinding, 0);
        s_gl.bindTexture(kTexture2D, 0);
        s_gl.activeTexture(static_cast<unsigned>(active));
        slot.fence = s_gl.fenceSync(kSyncGpuCommandsComplete, 0);
        // send the copy and its fence now: otherwise they wait in the pushbuffer
        // behind the whole next frame, and collecting this one waits for that frame
        // too. GOW_GL_READBACK_FLUSH=0 leaves them.
        static const bool flush = [] {
            const char *v = std::getenv("GOW_GL_READBACK_FLUSH");
            return !v || v[0] != '0';
        }();
        if (flush)
            s_gl.flush();

        // the previous frame, if it had the same size; otherwise this one, waited for
        static const bool late = [] {
            const char *v = std::getenv("GOW_GL_READBACK_SYNC");
            return !(v && v[0] == '1');
        }();
        if (late && previous.fence && previous.width == width && previous.height == height)
            copyOut(previous, pixels);
        else
            copyOut(slot, pixels);
    }
}

extern "C" void *gow_gs_readback_host_hook(void *next)
{
    if (!next || !hostCopy())
        return next;
    s_hostNext = reinterpret_cast<TexSubImage2DFn>(next);
    s_hostGetIntegerv = reinterpret_cast<void (*)(unsigned, int *)>(
        gow_gl_wrap("glGetIntegerv", reinterpret_cast<void *>(eglGetProcAddress("glGetIntegerv"))));
    s_hostTexParameteri = reinterpret_cast<void (*)(unsigned, unsigned, int)>(
        gow_gl_wrap("glTexParameteri", reinterpret_cast<void *>(eglGetProcAddress("glTexParameteri"))));
    return reinterpret_cast<void *>(&hostTexSubImage2D);
}

extern "C" void *gow_gs_readback_hook(void *real)
{
    s_gl.readPixels = reinterpret_cast<ReadPixelsFn>(real);
    load(s_gl.genBuffers, "glGenBuffers");
    load(s_gl.deleteBuffers, "glDeleteBuffers");
    load(s_gl.bindBuffer, "glBindBuffer");
    load(s_gl.bindBufferBase, "glBindBufferBase");
    load(s_gl.bufferStorage, "glBufferStorage");
    load(s_gl.mapBufferRange, "glMapBufferRange");
    load(s_gl.fenceSync, "glFenceSync");
    load(s_gl.clientWaitSync, "glClientWaitSync");
    load(s_gl.deleteSync, "glDeleteSync");
    load(s_gl.getIntegerv, "glGetIntegerv");
    load(s_gl.getFramebufferAttachmentParameteriv, "glGetFramebufferAttachmentParameteriv");
    load(s_gl.createShader, "glCreateShader");
    load(s_gl.shaderSource, "glShaderSource");
    load(s_gl.compileShader, "glCompileShader");
    load(s_gl.getShaderiv, "glGetShaderiv");
    load(s_gl.getShaderInfoLog, "glGetShaderInfoLog");
    load(s_gl.createProgram, "glCreateProgram");
    load(s_gl.attachShader, "glAttachShader");
    load(s_gl.linkProgram, "glLinkProgram");
    load(s_gl.getProgramiv, "glGetProgramiv");
    load(s_gl.getUniformLocation, "glGetUniformLocation");
    load(s_gl.programUniform4i, "glProgramUniform4i");
    load(s_gl.programUniform2i, "glProgramUniform2i");
    load(s_gl.useProgram, "glUseProgram");
    load(s_gl.activeTexture, "glActiveTexture");
    load(s_gl.bindTexture, "glBindTexture");
    load(s_gl.dispatchCompute, "glDispatchCompute");
    load(s_gl.memoryBarrier, "glMemoryBarrier");
    load(s_gl.flush, "glFlush");
    return reinterpret_cast<void *>(&readPixelsHook);
}

// For the host (present_on_flip.cpp), on its thread: 1 when the GPU has
// finished a frame newer than the one uploaded last, 0 when not yet, -1 when
// frames do not travel this way (GOW_GL_HOST_COPY off, or none so far).
extern "C" int gow_gs_frame_ready()
{
    if (!hostCopy())
        return -1;
    std::lock_guard<std::mutex> guard(s_shareMutex);
    if (s_share.latest < 0)
        return -1;
    for (int i = 0; i < kSlots; ++i)
    {
        const Slot &slot = s_state.slots[i];
        const uint32_t sequence = s_share.slotSequence[i];
        if (sequence > s_lastSequence && slot.map &&
            *reinterpret_cast<const volatile uint32_t *>(slot.map + static_cast<size_t>(slot.width) * slot.height * 4u) == sequence)
            return 1;
    }
    return 0;
}

extern "C" bool gow_gs_newest_frame_done(void)
{
    return newestFrameDone(s_state);
}
