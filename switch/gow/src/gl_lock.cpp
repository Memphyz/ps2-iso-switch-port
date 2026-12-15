// One OpenGL call at a time across threads, on the Switch's Mesa (switch-mesa
// 20.1, nouveau). The GS renderer draws on threads of its own, with contexts
// shared with the host's, while the main thread presents with raylib's: two
// contexts submitting at once. Mesa's nouveau driver of that age does not
// guard what the contexts of one screen share (its pushbuffer and buffer
// cache; the per-screen lock came in Mesa 22.3), and the GPU faults: the
// system closes the game with 2520-0000 and a GpuErrorType in the error
// report, without a crash report (docs/jogos/god-of-war/renderer.md).
//
// Every GL function either side gets is a thunk (gl_lock_thunks.S) that holds
// one process-wide lock around the real call: glfwGetProcAddress
// (glfw_egl.cpp) for the runtime, SDL_GL_GetProcAddress (linked with
// -Wl,--wrap) for raylib. eglMakeCurrent and eglSwapBuffers, which flush,
// take it too (-Wl,--wrap). The lock is recursive: a thread may take it
// again inside a call that already holds it.
//
// Waits for the GPU let it go. Mesa waits for a fence inside a GL call: for
// a free screen buffer (nwindowDequeueBuffer, from the EGL winsys) and for
// its own fences (nvFenceWait, from libdrm_nouveau), both -Wl,--wrap. Held
// across those, the lock kept the GS's thread out for the whole wait (98.9%
// of its time in the profile, the host waiting for a screen buffer) and the
// game ran at half a frame a second. The waiting thread touches nothing the
// contexts share until the wait ends, and takes the lock back before going on.

#include <EGL/egl.h>
#include <SDL3/SDL_video.h>
#include <switch.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <string>
#include <unordered_map>

extern "C"
{
    extern void *gow_gl_real[];
    extern const char gow_gl_thunks[];
}

namespace
{
    constexpr int kThunks = 1024;
    constexpr int kThunkSize = 16;

    // Recursive, and "sticky": when a thread's last GL call returns it keeps
    // the lock (parked) instead of giving it back, so the next call costs no
    // hand-over. Each hand-over makes nouveau switch contexts on the one
    // pushbuffer they share, which sends the incoming context's whole state
    // again: with the GS and the host taking turns call by call the game ran
    // at two frames a second. A waiting thread takes a parked lock once the
    // holder has had it for a slice (GOW_GL_SLICE_US, 2000 by default) or
    // has made no GL call for a while (GOW_GL_IDLE_US, 200 by default). Taking it while the holder is parked is
    // safe: parked means outside every GL call.
    class GlLock
    {
        std::mutex m_guard;
        std::condition_variable m_changed;
        std::thread::id m_owner{};
        int m_depth = 0;
        bool m_parked = false;
        uint64_t m_heldSince = 0, m_parkedSince = 0;
        int m_waiting = 0;

        static uint64_t now()
        {
            return armTicksToNs(armGetSystemTick());
        }
        static uint64_t slice()
        {
            static const uint64_t ns = [] {
                const char *v = std::getenv("GOW_GL_SLICE_US");
                return (v ? std::strtoull(v, nullptr, 10) : 2000ull) * 1000ull;
            }();
            return ns;
        }
        static uint64_t idle()
        {
            static const uint64_t ns = [] {
                const char *v = std::getenv("GOW_GL_IDLE_US");
                return (v ? std::strtoull(v, nullptr, 10) : 200ull) * 1000ull;
            }();
            return ns;
        }
        bool takeable(uint64_t at) const
        {
            if (m_owner == std::thread::id())
                return true;
            return m_parked && (at - m_heldSince >= slice() || at - m_parkedSince >= idle());
        }
        void take(std::thread::id self, int depth, uint64_t at)
        {
            m_owner = self;
            m_depth = depth;
            m_parked = false;
            m_heldSince = at;
        }

    public:
        void lock()
        {
            takeAt(1);
        }
        void takeAt(int depth)
        {
            const std::thread::id self = std::this_thread::get_id();
            std::unique_lock<std::mutex> guard(m_guard);
            if (m_owner == self)
            {
                m_depth += depth;
                m_parked = false;
                return;
            }
            ++m_waiting;
            for (;;)
            {
                const uint64_t at = now();
                if (takeable(at))
                    break;
                m_changed.wait_for(guard, std::chrono::microseconds(100));
            }
            --m_waiting;
            take(self, depth, now());
        }
        void unlock()
        {
            std::lock_guard<std::mutex> guard(m_guard);
            if (--m_depth > 0)
                return;
            const uint64_t at = now();
            if (m_waiting && at - m_heldSince >= slice())
            {
                m_owner = std::thread::id();
                m_changed.notify_all();
                return;
            }
            m_parked = true;
            m_parkedSince = at;
            if (m_waiting)
                m_changed.notify_all();
        }
        // For a GPU wait: gives the lock up entirely; returns the depth to take back.
        int releaseAll()
        {
            std::lock_guard<std::mutex> guard(m_guard);
            if (m_owner != std::this_thread::get_id())
                return 0;
            const int depth = m_depth;
            m_owner = std::thread::id();
            m_depth = 0;
            m_parked = false;
            m_changed.notify_all();
            return depth;
        }
        void retake(int depth)
        {
            if (depth)
                takeAt(depth);
        }
    };

    GlLock &glLock()
    {
        static GlLock lock;
        return lock;
    }

    std::mutex s_tableMutex;
    std::unordered_map<std::string, void *> *s_table;
    int s_used = 0;
}

extern "C" void gow_gl_lock(void)
{
    glLock().lock();
}

extern "C" void gow_gl_unlock(void)
{
    glLock().unlock();
}

// For a wait outside GL (polling a fence and sleeping): gives the lock up
// entirely; gow_gl_retake takes it back at the returned depth.
extern "C" int gow_gl_release_all(void)
{
    return glLock().releaseAll();
}

extern "C" void gow_gl_retake(int depth)
{
    glLock().retake(depth);
}

// The thunk for a GL function, made once per name; the function itself if
// the thunks run out (logged) or there is none.
extern "C" void *gow_gl_wrap(const char *name, void *real)
{
    if (!real || !name)
        return real;
    std::lock_guard<std::mutex> lock(s_tableMutex);
    if (!s_table)
        s_table = new std::unordered_map<std::string, void *>();
    auto found = s_table->find(name);
    if (found != s_table->end())
        return found->second;
    if (s_used == kThunks)
    {
        std::fprintf(stderr, "[gl-lock] out of thunks: %s unguarded\n", name);
        return real;
    }
    gow_gl_real[s_used] = real;
    void *thunk = const_cast<char *>(gow_gl_thunks + s_used * kThunkSize);
    ++s_used;
    (*s_table)[name] = thunk;
    return thunk;
}

extern "C"
{
    SDL_FunctionPointer __real_SDL_GL_GetProcAddress(const char *proc);
    void *gow_gs_upload_hook(void *real, int host); // gs_upload.cpp
    void *gow_gs_readback_host_hook(void *next);     // gs_readback.cpp

    SDL_FunctionPointer __wrap_SDL_GL_GetProcAddress(const char *proc)
    {
        // raylib's texture uploads (the frame the GS read back, every frame)
        // go through the compute path too: in the driver they wait for the
        // GPU while holding the GL lock, and the GS stops with them. A frame
        // the GS left in its readback buffer (a ticket, GOW_GL_HOST_COPY) is
        // collected from there (gs_readback.cpp).
        if (std::strcmp(proc, "glTexSubImage2D") == 0)
        {
            void *upload = gow_gs_upload_hook(gow_gl_wrap(proc, reinterpret_cast<void *>(__real_SDL_GL_GetProcAddress(proc))), 1);
            return reinterpret_cast<SDL_FunctionPointer>(gow_gs_readback_host_hook(upload));
        }
        return reinterpret_cast<SDL_FunctionPointer>(
            gow_gl_wrap(proc, reinterpret_cast<void *>(__real_SDL_GL_GetProcAddress(proc))));
    }

    EGLBoolean __real_eglMakeCurrent(EGLDisplay display, EGLSurface draw, EGLSurface read, EGLContext context);
    EGLBoolean __wrap_eglMakeCurrent(EGLDisplay display, EGLSurface draw, EGLSurface read, EGLContext context)
    {
        std::lock_guard<GlLock> lock(glLock());
        return __real_eglMakeCurrent(display, draw, read, context);
    }

    EGLBoolean __real_eglSwapBuffers(EGLDisplay display, EGLSurface surface);
    EGLBoolean __wrap_eglSwapBuffers(EGLDisplay display, EGLSurface surface)
    {
        std::lock_guard<GlLock> lock(glLock());
        return __real_eglSwapBuffers(display, surface);
    }

    // GOW_HOST_SWAP_INTERVAL=<n>: the host's swap interval when it asks for
    // vsync (TOBIICHI_VSYNC=1): 2 presents at 30 Hz, asleep in the swap,
    // leaving GPU and GL lock time to the GS.
    EGLBoolean __real_eglSwapInterval(EGLDisplay display, EGLint interval);
    EGLBoolean __wrap_eglSwapInterval(EGLDisplay display, EGLint interval)
    {
        static const int forced = [] {
            const char *v = std::getenv("GOW_HOST_SWAP_INTERVAL");
            return v ? std::atoi(v) : 0;
        }();
        if (interval > 0 && forced > 0)
            interval = forced;
        std::lock_guard<GlLock> lock(glLock());
        return __real_eglSwapInterval(display, interval);
    }
}

// Making and dropping contexts touches what they share too.
extern "C"
{
    EGLContext __real_eglCreateContext(EGLDisplay display, EGLConfig config, EGLContext share, const EGLint *attributes);
    EGLContext __wrap_eglCreateContext(EGLDisplay display, EGLConfig config, EGLContext share, const EGLint *attributes)
    {
        std::lock_guard<GlLock> lock(glLock());
        return __real_eglCreateContext(display, config, share, attributes);
    }

    EGLBoolean __real_eglDestroyContext(EGLDisplay display, EGLContext context);
    EGLBoolean __wrap_eglDestroyContext(EGLDisplay display, EGLContext context)
    {
        std::lock_guard<GlLock> lock(glLock());
        return __real_eglDestroyContext(display, context);
    }
}

// GPU waits with the lock let go (see the top of the file), as
// GOW_GL_UNLOCKED_WAITS says: 1 the screen buffer, 2 the fences, 3 both.
namespace
{
    int unlockedWaits()
    {
        static const int value = [] {
            const char *v = std::getenv("GOW_GL_UNLOCKED_WAITS");
            return v ? std::atoi(v) : 1;
        }();
        return value;
    }
}

extern "C"
{
    Result __real_nvFenceWait(NvFence *fence, s32 timeout_us);
    Result __wrap_nvFenceWait(NvFence *fence, s32 timeout_us)
    {
        const int depth = (unlockedWaits() & 2) ? glLock().releaseAll() : 0;
        const Result result = __real_nvFenceWait(fence, timeout_us);
        glLock().retake(depth);
        return result;
    }

    Result __real_nwindowDequeueBuffer(NWindow *window, s32 *slot, NvMultiFence *fence);
    Result __wrap_nwindowDequeueBuffer(NWindow *window, s32 *slot, NvMultiFence *fence)
    {
        const int depth = (unlockedWaits() & 1) ? glLock().releaseAll() : 0;
        const Result result = __real_nwindowDequeueBuffer(window, slot, fence);
        glLock().retake(depth);
        return result;
    }
}
