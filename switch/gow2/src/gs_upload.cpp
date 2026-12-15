// Texture uploads of the GS done by the GPU.
//
// The GS uploads textures, palettes and tables with glTexSubImage2D from
// client memory. In the nouveau driver of switch-mesa that call maps the
// texture through a staging buffer: an allocation with two ioctls
// (nvMapCreate, an address space mapping) and a wait for the GPU, since the
// staging memory is recycled from buffers recent draws still use. The GS
// thread spent about 40% of its time there, and the CPU and the GPU took
// turns instead of overlapping. Reading from a pixel buffer object does not
// help: this nouveau has no blit-based upload, so Mesa maps the texture all
// the same.
//
// This hook copies the pixels into a persistently mapped buffer ring and has
// a compute shader write them into the texture (a buffer texture over the
// ring as source, imageStore into the destination): the upload becomes GPU
// work queued behind the draws, and nothing waits. The ring is split in
// chunks with a fence each, so the CPU never overwrites bytes a dispatch has
// yet to read. Formats it does not cover go through the driver as before.
// GOW_GL_GPU_UPLOAD picks which calls take this path (see mode()).

#include <EGL/egl.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" void *gow_gl_wrap(const char *name, void *real);

namespace
{
    constexpr unsigned kTexture2D = 0x0DE1, kTextureBuffer = 0x8C2A, kTexture0 = 0x84C0;
    constexpr unsigned kTextureBinding2D = 0x8069, kActiveTexture = 0x84E0, kCurrentProgram = 0x8B8D,
                       kTextureInternalFormat = 0x1003;
    constexpr unsigned kPixelUnpackBufferBinding = 0x88EF, kUnpackAlignment = 0x0CF5, kUnpackRowLength = 0x0CF2,
                       kUnpackSkipRows = 0x0CF3, kUnpackSkipPixels = 0x0CF4;
    constexpr unsigned kArrayBuffer = 0x8892, kArrayBufferBinding = 0x8894;
    constexpr unsigned kMapWriteBit = 0x0002, kMapPersistentBit = 0x0040, kMapCoherentBit = 0x0080;
    constexpr unsigned kSyncGpuCommandsComplete = 0x9117, kSyncFlushCommandsBit = 0x00000001;
    constexpr unsigned kComputeShader = 0x91B9, kCompileStatus = 0x8B81, kLinkStatus = 0x8B82;
    constexpr unsigned kWriteOnly = 0x88B9, kReadWrite = 0x88BA, kAllBarrierBits = 0xFFFFFFFFu;
    constexpr uint64_t kWaitForever = 0xFFFFFFFFFFFFFFFFull;
    constexpr uintptr_t kRingSize = 32u << 20, kChunks = 8, kChunkSize = kRingSize / kChunks;
    // Texture unit and image unit the hook uses; the GS's shaders use neither.
    constexpr unsigned kUnit = 15, kImageUnit = 0;

    using TexSubImage2DFn = void (*)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
    struct Api
    {
        TexSubImage2DFn texSubImage2D;
        void (*genBuffers)(int, unsigned *);
        void (*bindBuffer)(unsigned, unsigned);
        void (*bufferStorage)(unsigned, intptr_t, const void *, unsigned);
        void *(*mapBufferRange)(unsigned, intptr_t, intptr_t, unsigned);
        void *(*fenceSync)(unsigned, unsigned);
        unsigned (*clientWaitSync)(void *, unsigned, uint64_t);
        void (*deleteSync)(void *);
        void (*getIntegerv)(unsigned, int *);
        void (*getTexLevelParameteriv)(unsigned, int, unsigned, int *);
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
        void (*useProgram)(unsigned);
        void (*activeTexture)(unsigned);
        void (*bindTexture)(unsigned, unsigned);
        void (*genTextures)(int, unsigned *);
        void (*texBufferRange)(unsigned, unsigned, unsigned, intptr_t, intptr_t);
        void (*bindImageTexture)(unsigned, unsigned, int, unsigned char, int, unsigned, unsigned);
        void (*dispatchCompute)(unsigned, unsigned, unsigned);
        void (*memoryBarrier)(unsigned);
    } s_gl;

    template <typename Fn>
    void load(Fn &fn, const char *name)
    {
        fn = reinterpret_cast<Fn>(gow_gl_wrap(name, reinterpret_cast<void *>(eglGetProcAddress(name))));
    }

    // The upload kinds the hook covers: client format and type, the
    // destination's internal format, and how the shader reads and writes it.
    struct Kind
    {
        unsigned format, type, internal, bufferFormat, bytes;
        const char *sampler, *image, *imageFormat;
    };
    constexpr Kind kKinds[] = {
        {0x1908 /*RGBA*/, 0x1401 /*UNSIGNED_BYTE*/, 0x8058 /*RGBA8*/, 0x8058, 4, "samplerBuffer", "image2D", "rgba8"},
        {0x1903 /*RED*/, 0x1401, 0x8229 /*R8*/, 0x8229, 1, "samplerBuffer", "image2D", "r8"},
        {0x8228 /*RG_INTEGER*/, 0x1403 /*UNSIGNED_SHORT*/, 0x823A /*RG16UI*/, 0x823A, 4, "usamplerBuffer", "uimage2D", "rg16ui"},
    };
    constexpr unsigned kKindCount = sizeof kKinds / sizeof kKinds[0];

    struct Ring
    {
        EGLContext context = EGL_NO_CONTEXT;
        unsigned buffer = 0, view = 0;
        uint8_t *map = nullptr;
        uintptr_t head = 0, chunk = 0; // next free byte, and the chunk it lies in
        void *fences[kChunks] = {};
        unsigned programs[kKindCount] = {};
        int rect[kKindCount] = {}, stride[kKindCount] = {};
        bool failed = false;
        bool odd = false; // alternates the image's access, see the dispatch
    };
    // One ring per thread; it is rebuilt if the thread's context changes.
    thread_local Ring t_ring;

    // GOW_GL_GPU_UPLOAD: 0 off, 1 only the host's uploads (the frame read back
    // from the GS, once a frame: the default), 2 the GS's too. In the game the
    // GS uploads many small textures and palettes, and the two memory barriers
    // around each dispatch cost more than the driver's wait (8.0 against 8.5
    // frames a second on the ship).
    int mode()
    {
        static const int value = [] {
            const char *v = std::getenv("GOW_GL_GPU_UPLOAD");
            return v ? std::atoi(v) : 1;
        }();
        return value;
    }
    thread_local bool t_host = false;

    const Kind *kindOf(unsigned format, unsigned type)
    {
        for (const Kind &kind : kKinds)
            if (kind.format == format && kind.type == type)
                return &kind;
        return nullptr;
    }

    unsigned buildProgram(const Kind &kind)
    {
        char source[1024];
        std::snprintf(source, sizeof source,
                      "#version 430 core\n"
                      "layout(local_size_x = 8, local_size_y = 8) in;\n"
                      "uniform ivec4 uRect;   // x, y, width, height of the upload\n"
                      "uniform ivec4 uStride; // elements per source row\n"
                      "layout(binding = %u) uniform %s uSource;\n"
                      "layout(%s, binding = %u) writeonly uniform %s uTarget;\n"
                      "void main()\n"
                      "{\n"
                      "    ivec2 p = ivec2(gl_GlobalInvocationID.xy);\n"
                      "    if (p.x >= uRect.z || p.y >= uRect.w) return;\n"
                      "    imageStore(uTarget, uRect.xy + p, texelFetch(uSource, p.y * uStride.x + p.x));\n"
                      "}\n",
                      kUnit, kind.sampler, kind.imageFormat, kImageUnit, kind.image);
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
            std::fprintf(stderr, "[gs-upload] upload shader for %s does not compile: %s\n", kind.imageFormat, log);
            return 0;
        }
        const unsigned program = s_gl.createProgram();
        s_gl.attachShader(program, shader);
        s_gl.linkProgram(program);
        s_gl.getProgramiv(program, kLinkStatus, &ok);
        return ok ? program : 0;
    }

    bool setUp(Ring &ring)
    {
        const EGLContext context = eglGetCurrentContext();
        if (ring.context == context)
            return !ring.failed;
        // objects of another context's share group are not valid here
        ring = Ring{};
        ring.context = context;
        int previous = 0;
        s_gl.getIntegerv(kArrayBufferBinding, &previous);
        s_gl.genBuffers(1, &ring.buffer);
        s_gl.bindBuffer(kArrayBuffer, ring.buffer);
        const unsigned flags = kMapWriteBit | kMapPersistentBit | kMapCoherentBit;
        s_gl.bufferStorage(kArrayBuffer, static_cast<intptr_t>(kRingSize), nullptr, flags);
        ring.map = static_cast<uint8_t *>(s_gl.mapBufferRange(kArrayBuffer, 0, static_cast<intptr_t>(kRingSize), flags));
        s_gl.bindBuffer(kArrayBuffer, static_cast<unsigned>(previous));
        s_gl.genTextures(1, &ring.view);
        ring.failed = ring.map == nullptr;
        for (unsigned i = 0; i < kKindCount && !ring.failed; ++i)
        {
            ring.programs[i] = buildProgram(kKinds[i]);
            ring.failed = ring.programs[i] == 0;
            if (!ring.failed)
            {
                ring.rect[i] = s_gl.getUniformLocation(ring.programs[i], "uRect");
                ring.stride[i] = s_gl.getUniformLocation(ring.programs[i], "uStride");
            }
        }
        std::fprintf(stderr, "[gs-upload] texture uploads by compute shader through a %u MB ring: %s\n",
                     static_cast<unsigned>(kRingSize >> 20), ring.failed ? "off (setup failed)" : "on");
        return !ring.failed;
    }

    // Room for bytes at the ring's head, waiting for the GPU to have read a
    // chunk before it is written again.
    uintptr_t reserve(Ring &ring, uintptr_t bytes)
    {
        const uintptr_t aligned = (bytes + 255u) & ~uintptr_t(255u);
        if (ring.head + aligned > (ring.chunk + 1) * kChunkSize)
        {
            // leave the chunk: its fence tells when the GPU has read all of it
            if (ring.fences[ring.chunk])
                s_gl.deleteSync(ring.fences[ring.chunk]);
            ring.fences[ring.chunk] = s_gl.fenceSync(kSyncGpuCommandsComplete, 0);
            ring.chunk = (ring.chunk + 1) % kChunks;
            if (void *fence = ring.fences[ring.chunk])
            {
                s_gl.clientWaitSync(fence, kSyncFlushCommandsBit, kWaitForever);
                s_gl.deleteSync(fence);
                ring.fences[ring.chunk] = nullptr;
            }
            ring.head = ring.chunk * kChunkSize;
        }
        const uintptr_t at = ring.head;
        ring.head += aligned;
        return at;
    }

    void texSubImage2DHook(unsigned target, int level, int x, int y, int width, int height, unsigned format, unsigned type,
                           const void *pixels)
    {
        const Kind *kind = kindOf(format, type);
        if (mode() < (t_host ? 1 : 2) || target != kTexture2D || !pixels || !kind || width <= 0 || height <= 0)
        {
            s_gl.texSubImage2D(target, level, x, y, width, height, format, type, pixels);
            return;
        }
        int binding = 0, alignment = 4, rowLength = 0, skipRows = 0, skipPixels = 0, texture = 0, internal = 0;
        s_gl.getIntegerv(kPixelUnpackBufferBinding, &binding);
        s_gl.getIntegerv(kUnpackRowLength, &rowLength);
        s_gl.getIntegerv(kUnpackSkipRows, &skipRows);
        s_gl.getIntegerv(kUnpackSkipPixels, &skipPixels);
        s_gl.getIntegerv(kUnpackAlignment, &alignment);
        s_gl.getIntegerv(kTextureBinding2D, &texture);
        s_gl.getTexLevelParameteriv(kTexture2D, level, kTextureInternalFormat, &internal);
        const uintptr_t stride = (static_cast<uintptr_t>(width) * kind->bytes + alignment - 1) / alignment * alignment;
        const uintptr_t bytes = stride * (height - 1) + static_cast<uintptr_t>(width) * kind->bytes;
        Ring &ring = t_ring;
        if (binding != 0 || rowLength != 0 || skipRows != 0 || skipPixels != 0 || texture == 0 ||
            static_cast<unsigned>(internal) != kind->internal || stride % kind->bytes != 0 || bytes > kChunkSize || !setUp(ring))
        {
            s_gl.texSubImage2D(target, level, x, y, width, height, format, type, pixels);
            return;
        }
        const unsigned index = static_cast<unsigned>(kind - kKinds);
        const uintptr_t at = reserve(ring, bytes);
        std::memcpy(ring.map + at, pixels, bytes);

        int program = 0, active = 0;
        s_gl.getIntegerv(kCurrentProgram, &program);
        s_gl.getIntegerv(kActiveTexture, &active);
        s_gl.activeTexture(kTexture0 + kUnit);
        s_gl.bindTexture(kTextureBuffer, ring.view);
        s_gl.texBufferRange(kTextureBuffer, kind->bufferFormat, ring.buffer, static_cast<intptr_t>(at),
                            static_cast<intptr_t>((bytes + 255u) & ~uintptr_t(255u)));
        // The access alternates on purpose. switch-mesa's nouveau lists the image again in the compute job's
        // resources after every switch between the GL contexts (nvc0_switch_pipe_context marks it dirty,
        // nve4_compute_validate_surfaces adds it) and empties that list only when the binding changes. The host
        // uploads into the same texture every frame: the list grew without end, each dispatch walks all of it, and
        // the main thread went from 16% to 78% of a core in half an hour (30 fps down to 14 in a still scene).
        ring.odd = !ring.odd;
        s_gl.bindImageTexture(kImageUnit, static_cast<unsigned>(texture), level, 0, 0, ring.odd ? kWriteOnly : kReadWrite,
                              kind->internal);
        const unsigned shader = ring.programs[index];
        s_gl.programUniform4i(shader, ring.rect[index], x, y, width, height);
        s_gl.programUniform4i(shader, ring.stride[index], static_cast<int>(stride / kind->bytes), 0, 0, 0);
        // earlier draws may still read the texture: let them finish first
        s_gl.memoryBarrier(kAllBarrierBits);
        s_gl.useProgram(shader);
        s_gl.dispatchCompute((static_cast<unsigned>(width) + 7u) / 8u, (static_cast<unsigned>(height) + 7u) / 8u, 1u);
        s_gl.memoryBarrier(kAllBarrierBits);
        s_gl.useProgram(static_cast<unsigned>(program));
        s_gl.bindTexture(kTextureBuffer, 0);
        s_gl.activeTexture(static_cast<unsigned>(active));
    }
}

void texSubImage2DHostHook(unsigned target, int level, int x, int y, int width, int height, unsigned format, unsigned type,
                           const void *pixels)
{
    t_host = true;
    texSubImage2DHook(target, level, x, y, width, height, format, type, pixels);
}

// host: the hook for raylib's calls (gl_lock.cpp) rather than the runtime's
extern "C" void *gow_gs_upload_hook(void *real, int host)
{
    s_gl.texSubImage2D = reinterpret_cast<TexSubImage2DFn>(real);
    load(s_gl.genBuffers, "glGenBuffers");
    load(s_gl.bindBuffer, "glBindBuffer");
    load(s_gl.bufferStorage, "glBufferStorage");
    load(s_gl.mapBufferRange, "glMapBufferRange");
    load(s_gl.fenceSync, "glFenceSync");
    load(s_gl.clientWaitSync, "glClientWaitSync");
    load(s_gl.deleteSync, "glDeleteSync");
    load(s_gl.getIntegerv, "glGetIntegerv");
    load(s_gl.getTexLevelParameteriv, "glGetTexLevelParameteriv");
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
    load(s_gl.useProgram, "glUseProgram");
    load(s_gl.activeTexture, "glActiveTexture");
    load(s_gl.bindTexture, "glBindTexture");
    load(s_gl.genTextures, "glGenTextures");
    load(s_gl.texBufferRange, "glTexBufferRange");
    load(s_gl.bindImageTexture, "glBindImageTexture");
    load(s_gl.dispatchCompute, "glDispatchCompute");
    load(s_gl.memoryBarrier, "glMemoryBarrier");
    return host ? reinterpret_cast<void *>(&texSubImage2DHostHook) : reinterpret_cast<void *>(&texSubImage2DHook);
}
