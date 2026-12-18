// GLFW's context calls on EGL, for the God of War runtime's GS renderer on the
// Switch (switch/gow/compat/GLFW/glfw3.h says what is covered and why).

#include <GLFW/glfw3.h>

#include <switch.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <mutex>

extern "C" void *gow_gl_wrap(const char *name, void *real);
extern "C" void *gow_gs_readback_hook(void *real); // gs_readback.cpp
extern "C" void *gow_gs_upload_hook(void *real, int host); // gs_upload.cpp
extern "C" void *gow_gl_state_cache(const char *name, void *real); // gl_state_cache.cpp
extern "C" void gow_gl_state_cache_reset(void);

struct GLFWwindow
{
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;
    bool host = false;
};

#include "gs_shader_variants.h"
namespace
{
    // Shader experiments, from env.txt (docs/jogos/god-of-war/renderer.md):
    // GOW_GL_DUMP_SHADERS=1 writes every shader the runtime compiles to
    // shaders/<n>.glsl; GOW_GL_FS_TRIVIAL=1 puts a one-colour fragment shader,
    // with the same outputs, in place of the GS's (the one with oBlend), to
    // tell the shader's own cost from the rest.
    using ShaderSourceFn = void (*)(unsigned, int, const char *const *, const int *);
    ShaderSourceFn s_shaderSource = nullptr;

    void replaceOnce(std::string &text, const char *from, const char *to, int bit)
    {
        const size_t at = text.find(from);
        if (at == std::string::npos)
        {
            std::fprintf(stderr, "[glfw-egl] GS shader patch %d: text not found\n", bit);
            return;
        }
        text.replace(at, std::strlen(from), to);
        std::fprintf(stderr, "[glfw-egl] GS shader patch %d applied\n", bit);
    }

    // Rewrites of the GS's fragment shader for the NV120 (GOW_GL_FS_PATCH,
    // bits; docs/jogos/god-of-war/renderer.md).
    void patchGsShader(std::string &text)
    {
        const char *value = std::getenv("GOW_GL_FS_PATCH");
        const int bits = value ? std::atoi(value) : 0;
        // 1: texture wrap by mask. TW and TH are powers of two on the GS, and the
        // NV120 has no integer divide: each % was a call to a division routine,
        // two per axis and four taps per bilinear sample.
        if (bits & 1)
        {
            replaceOnce(text, "p.x = (uWrap.x == 0) ? ((p.x % size.x) + size.x) % size.x : clamp(p.x, 0, size.x - 1);",
                        "p.x = (uWrap.x == 0) ? (p.x & (size.x - 1)) : clamp(p.x, 0, size.x - 1);", 1);
            replaceOnce(text, "p.y = (uWrap.y == 0) ? ((p.y % size.y) + size.y) % size.y : clamp(p.y, 0, size.y - 1);",
                        "p.y = (uWrap.y == 0) ? (p.y & (size.y - 1)) : clamp(p.y, 0, size.y - 1);", 1);
        }
        // 2: the palettised bilinear sample without the loop when there is one
        // tap (anisotropic filtering off, the default).
        if (bits & 2)
            replaceOnce(text, "                t = vec4(0.0);\n                for (int i = 0; i < anisoTaps; ++i)\n                {\n                    vec2 f = uv +",
                        "                t = vec4(0.0);\n                if (anisoTaps == 1)\n                {\n                    vec2 f = uv - 0.5;\n                    ivec2 i0 = ivec2(floor(f));\n                    vec2 w = f - floor(f);\n                    t = mix(mix(indexedTexel(i0), indexedTexel(i0 + ivec2(1, 0)), w.x),\n                            mix(indexedTexel(i0 + ivec2(0, 1)), indexedTexel(i0 + ivec2(1, 1)), w.x), w.y);\n                }\n                else for (int i = 0; i < anisoTaps; ++i)\n                {\n                    vec2 f = uv +", 2);
        // 64: the four indices of a palettised bilinear sample with one gather
        // instead of four fetches, and no wrap arithmetic: the index texture is
        // TW x TH and its sampler has the draw's own wrap mode. Same texels: the
        // gather is aimed at the corner the four share, half a texel from any
        // other choice. Anisotropic taps keep the loop.
        if (bits & 64)
        {
            replaceOnce(text, "uniform int uTme, uFst, uTfx, uTcc, uIip;",
                        "vec4 indexedBilinear(vec2 uv)\n{\n    vec2 f = uv - 0.5;\n    vec2 i0 = floor(f), w = f - i0;\n"
                        "    ivec4 i = ivec4(textureGather(uTex, (i0 + 1.0) / vec2(textureSize(uTex, 0)), 0) * 255.0 + 0.5);\n"
                        "    return mix(mix(texelFetch(uIdxPalette, ivec2(i.w, 0), 0), texelFetch(uIdxPalette, ivec2(i.z, 0), 0), w.x),\n"
                        "               mix(texelFetch(uIdxPalette, ivec2(i.x, 0), 0), texelFetch(uIdxPalette, ivec2(i.y, 0), 0), w.x), w.y);\n}\n"
                        "uniform int uTme, uFst, uTfx, uTcc, uIip;", 64);
            replaceOnce(text, "            if (uLinear != 0)\n            {\n                t = vec4(0.0);",
                        "            if (uLinear != 0 && anisoTaps == 1)\n                t = indexedBilinear(uv) * 255.0;\n"
                        "            else if (uLinear != 0)\n            {\n                t = vec4(0.0);", 64);
        }
    }

    // Measurement-only rewrites (wrong pictures): GOW_GL_FS_PATCH bits 4, 8, 16.
    void experimentGsShader(std::string &text, int bits)
    {
        if (bits & 4) // palettised bilinear as one tap
            replaceOnce(text, "            if (uLinear != 0)\n            {\n                t = vec4(0.0);", "            if (false)\n            {\n                t = vec4(0.0);", 4);
        if (bits & 8) // no destination read for blending
            replaceOnce(text, "    if (uSwBlend != 0)\n", "    if (false)\n", 8);
        if (bits & 32) // rare paths folded away (the light variant's cost)
        {
            replaceOnce(text, "uniform int uReinterp;", "const int uReinterp = 0;", 32);
            replaceOnce(text, "uniform int uDate, uDatm;", "const int uDate = 0, uDatm = 0;", 32);
            replaceOnce(text, "uniform int uZAlias, uZAliasWrite;", "const int uZAlias = 0, uZAliasWrite = 0;", 32);
            replaceOnce(text, "uniform int uZTex;", "const int uZTex = 0;", 32);
            replaceOnce(text, "uniform int uAniso;", "const int uAniso = 1;", 32);
            replaceOnce(text, "uniform int uFailTint;", "const int uFailTint = 0;", 32);
        }
        if (bits & 16) // no derivatives or anisotropic set-up
            replaceOnce(text, "vec2 stepX = dFdx(uv) * uPxScale, stepY = dFdy(uv) * uPxScale;", "vec2 stepX = vec2(1.0, 0.0), stepY = vec2(0.0, 1.0);", 16);
    }

    void shaderSourceHook(unsigned shader, int count, const char *const *strings, const int *lengths)
    {
        std::string text;
        for (int i = 0; i < count; ++i)
            text.append(strings[i], lengths && lengths[i] >= 0 ? static_cast<size_t>(lengths[i]) : std::strlen(strings[i]));
        static int number = 0;
        if (std::getenv("GOW_GL_DUMP_SHADERS"))
        {
            mkdir("shaders", 0777);
            char path[64];
            std::snprintf(path, sizeof path, "shaders/%03d.glsl", number++);
            if (FILE *file = std::fopen(path, "wb"))
            {
                std::fwrite(text.data(), 1, text.size(), file);
                std::fclose(file);
            }
        }
        if (std::getenv("GOW_GL_FS_TRIVIAL") && text.find("out vec4 oBlend") != std::string::npos)
        {
            static const char *const kTrivial =
                "#version 430 core\nlayout(location = 0, index = 0) out vec4 oColor;\n"
                "layout(location = 0, index = 1) out vec4 oBlend;\n"
                "void main() { oColor = vec4(0.6, 0.3, 0.1, 1.0); oBlend = vec4(1.0); }\n";
            std::fprintf(stderr, "[glfw-egl] GS fragment shader replaced by a trivial one\n");
            s_shaderSource(shader, 1, &kTrivial, nullptr);
            return;
        }
        if (text.find("out vec4 oBlend") != std::string::npos)
        {
            patchGsShader(text);
            const char *value = std::getenv("GOW_GL_FS_PATCH");
            experimentGsShader(text, value ? std::atoi(value) : 0);
        }
        gow_gs_variant_source(text);
        const char *all = text.c_str();
        s_shaderSource(shader, 1, &all, nullptr);
    }

    // GOW_GL_SYNC_DIAG=1: counts glClientWaitSync results (status codes 0x911A
    // already signaled, 0x911B timeout, 0x911C satisfied, 0x911D failed) and
    // prints them every 5 s, to see whether fences from the GS's context ever
    // signal in the host's.
    using ClientWaitSyncFn = unsigned (*)(void *, unsigned, uint64_t);
    ClientWaitSyncFn s_clientWaitSync = nullptr;
    unsigned clientWaitSyncHook(void *sync, unsigned flags, uint64_t timeout)
    {
        unsigned status = s_clientWaitSync(sync, flags, timeout);
        // GOW_GL_SYNC_ASSUME=1: a fence another context made counts as
        // signaled. The contexts submit through one pushbuffer, in order,
        // under the GL lock: what the GS queued before its fence runs before
        // anything the host queues after seeing it.
        static const bool assume = std::getenv("GOW_GL_SYNC_ASSUME") != nullptr;
        if (assume && status == 0x911D)
            status = 0x911A;
        static const bool diag = std::getenv("GOW_GL_SYNC_DIAG") != nullptr;
        if (!diag)
            return status;
        static std::mutex lock;
        static unsigned long counts[4];
        static uint64_t since = armGetSystemTick();
        std::lock_guard<std::mutex> guard(lock);
        if (status >= 0x911A && status <= 0x911D)
            ++counts[status - 0x911A];
        static int reported;
        if (status == 0x911D && reported < 4)
        {
            ++reported;
            std::fprintf(stderr, "[gl-sync] failed: sync=%p context=%p api=0x%x\n", sync, eglGetCurrentContext(), eglQueryAPI());
        }
        static int reportedOk;
        if (status != 0x911D && reportedOk < 4)
        {
            ++reportedOk;
            std::fprintf(stderr, "[gl-sync] ok: sync=%p context=%p\n", sync, eglGetCurrentContext());
        }
        if (armTicksToNs(armGetSystemTick() - since) > 5000000000ull)
        {
            std::fprintf(stderr, "[gl-sync] signaled=%lu timeout=%lu satisfied=%lu failed=%lu\n", counts[0], counts[1], counts[2], counts[3]);
            counts[0] = counts[1] = counts[2] = counts[3] = 0;
            since = armGetSystemTick();
        }
        return status;
    }

    std::mutex s_mutex;
    EGLDisplay s_display = EGL_NO_DISPLAY;
    EGLConfig s_config = nullptr;
    GLFWwindow *s_host = nullptr;
    int s_minor = 3;
    thread_local GLFWwindow *t_current = nullptr;

    // One config for every context, so any two can share. switch-mesa has
    // no pbuffer config (asking for EGL_PBUFFER_BIT finds none), so the GS
    // contexts have no surface at all (EGL_KHR_surfaceless_context): they
    // draw into framebuffer objects only.
    bool initDisplay()
    {
        if (s_display != EGL_NO_DISPLAY)
            return true;
        EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (!display || !eglInitialize(display, nullptr, nullptr))
        {
            std::fprintf(stderr, "[glfw-egl] eglInitialize failed: 0x%x\n", eglGetError());
            return false;
        }
        eglBindAPI(EGL_OPENGL_API);
        const EGLint attributes[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                                     EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8,
                                     EGL_NONE};
        EGLint count = 0;
        if (!eglChooseConfig(display, attributes, &s_config, 1, &count) || count == 0)
        {
            std::fprintf(stderr, "[glfw-egl] eglChooseConfig failed: 0x%x\n", eglGetError());
            eglTerminate(display);
            return false;
        }
        s_display = display;
        const char *extensions = eglQueryString(display, EGL_EXTENSIONS);
        std::fprintf(stderr, "[glfw-egl] surfaceless contexts: %s\n",
                     extensions && std::strstr(extensions, "EGL_KHR_surfaceless_context") ? "yes" : "no");
        return true;
    }

    // switch-mesa offers core contexts up to 4.3 (docs/guia/07-renderer.md):
    // a request above that is refused, so the runtime's own loop steps down.
    // The bound API is per thread in EGL, and a thread starts on OpenGL ES:
    // the GS makes its contexts on threads of its own, where a desktop
    // OpenGL request would otherwise be refused (EGL_BAD_MATCH).
    EGLContext makeContext(EGLContext share, int minor)
    {
        eglBindAPI(EGL_OPENGL_API);
        const EGLint attributes[] = {EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR,
                                     EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,
                                     EGL_CONTEXT_MAJOR_VERSION_KHR,
                                     4,
                                     EGL_CONTEXT_MINOR_VERSION_KHR,
                                     minor,
                                     EGL_NONE};
        return eglCreateContext(s_display, s_config, share, attributes);
    }
}

extern "C"
{
    int glfwInit(void)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return initDisplay() ? GLFW_TRUE : GLFW_FALSE;
    }

    void glfwWindowHint(int hint, int value)
    {
        if (hint == GLFW_CONTEXT_VERSION_MINOR)
            s_minor = value;
    }

    GLFWwindow *glfwCreateWindow(int width, int height, const char *, GLFWmonitor *, GLFWwindow *share)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (!initDisplay())
            return nullptr;
        EGLContext context = makeContext(share ? share->context : EGL_NO_CONTEXT, s_minor);
        std::fprintf(stderr, "[glfw-egl] context 4.%d%s: %s %p (share %p)\n", s_minor, share ? " shared" : "",
                     context == EGL_NO_CONTEXT ? "refused" : "made", static_cast<void *>(context), share ? static_cast<void *>(share->context) : nullptr);
        if (context == EGL_NO_CONTEXT)
            return nullptr;
        const EGLint pbuffer[] = {EGL_WIDTH, width > 0 ? width : 16, EGL_HEIGHT, height > 0 ? height : 16, EGL_NONE};
        EGLSurface surface = eglCreatePbufferSurface(s_display, s_config, pbuffer);
        if (surface == EGL_NO_SURFACE)
            eglGetError(); // no pbuffer: the context is made current with no surface
        return new GLFWwindow{context, surface, false};
    }

    void glfwDestroyWindow(GLFWwindow *window)
    {
        if (!window || window->host)
            return;
        if (t_current == window)
            glfwMakeContextCurrent(nullptr);
        if (window->surface != EGL_NO_SURFACE)
            eglDestroySurface(s_display, window->surface);
        eglDestroyContext(s_display, window->context);
        delete window;
    }

    void glfwMakeContextCurrent(GLFWwindow *window)
    {
        if (s_display == EGL_NO_DISPLAY)
            return;
        if (!window)
            eglMakeCurrent(s_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        else if (eglBindAPI(EGL_OPENGL_API), !eglMakeCurrent(s_display, window->surface, window->surface, window->context))
            std::fprintf(stderr, "[glfw-egl] eglMakeCurrent failed: 0x%x\n", eglGetError());
        if (t_current != window)
            gow_gl_state_cache_reset();
        t_current = window;
    }

    // The host window is raylib's, made by SDL3 on EGL: a context this shim
    // never created is current on the main thread when the renderer asks
    // (GSSharedPresent::CaptureHostContext). It is wrapped once, as the
    // host, so the GS contexts share with it and present directly instead
    // of through RAM.
    GLFWwindow *glfwGetCurrentContext(void)
    {
        if (t_current)
            return t_current;
        const EGLContext context = eglGetCurrentContext();
        if (context == EGL_NO_CONTEXT)
            return nullptr;
        std::lock_guard<std::mutex> lock(s_mutex);
        if (!s_host || s_host->context != context)
        {
            if (!initDisplay())
                return nullptr;
            if (eglGetCurrentDisplay() != s_display)
                std::fprintf(stderr, "[glfw-egl] the host's EGL display is not the shim's\n");
            s_host = new GLFWwindow{context, eglGetCurrentSurface(EGL_DRAW), true};
            std::fprintf(stderr, "[glfw-egl] host context taken from SDL: %p\n", static_cast<void *>(context));
        }
        t_current = s_host;
        return s_host;
    }

    GLFWglproc glfwGetProcAddress(const char *name)
    {
        if (std::strcmp(name, "glTexSubImage2D") == 0)
            return reinterpret_cast<GLFWglproc>(gow_gs_upload_hook(gow_gl_wrap(name, reinterpret_cast<void *>(eglGetProcAddress(name))), 0));
        if (std::strcmp(name, "glReadPixels") == 0)
            return reinterpret_cast<GLFWglproc>(gow_gs_readback_hook(gow_gl_wrap(name, reinterpret_cast<void *>(eglGetProcAddress(name)))));
        if (std::strcmp(name, "glClientWaitSync") == 0 && (std::getenv("GOW_GL_SYNC_DIAG") || std::getenv("GOW_GL_SYNC_ASSUME")))
        {
            s_clientWaitSync = reinterpret_cast<ClientWaitSyncFn>(gow_gl_wrap(name, reinterpret_cast<void *>(eglGetProcAddress(name))));
            return reinterpret_cast<GLFWglproc>(&clientWaitSyncHook);
        }
        if (std::strcmp(name, "glShaderSource") == 0 && (std::getenv("GOW_GL_DUMP_SHADERS") || std::getenv("GOW_GL_FS_TRIVIAL") || std::getenv("GOW_GL_FS_PATCH")))
        {
            s_shaderSource = reinterpret_cast<ShaderSourceFn>(gow_gl_wrap(name, reinterpret_cast<void *>(eglGetProcAddress(name))));
            return reinterpret_cast<GLFWglproc>(&shaderSourceHook);
        }
        // Through the lock of gl_lock.cpp: one GL call at a time across threads,
        // behind a cache that skips calls setting what is set (gl_state_cache.cpp).
        return reinterpret_cast<GLFWglproc>(
            gow_gl_state_cache(name, gow_gl_wrap(name, reinterpret_cast<void *>(eglGetProcAddress(name)))));
    }

    GLFWwindow *gow_nx_glfw_host(void)
    {
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            if (s_host)
                return s_host;
            if (!initDisplay())
                return nullptr;
            EGLContext context = makeContext(EGL_NO_CONTEXT, 3);
            if (context == EGL_NO_CONTEXT)
            {
                std::fprintf(stderr, "[glfw-egl] host context failed: 0x%x\n", eglGetError());
                return nullptr;
            }
            EGLSurface surface = eglCreateWindowSurface(s_display, s_config, nwindowGetDefault(), nullptr);
            if (surface == EGL_NO_SURFACE)
            {
                std::fprintf(stderr, "[glfw-egl] window surface failed: 0x%x\n", eglGetError());
                eglDestroyContext(s_display, context);
                return nullptr;
            }
            s_host = new GLFWwindow{context, surface, true};
        }
        glfwMakeContextCurrent(s_host);
        return s_host;
    }

    void gow_nx_glfw_swap(GLFWwindow *window)
    {
        if (window)
            eglSwapBuffers(s_display, window->surface);
    }

    // Keyboard and window calls the runtime makes outside gs_gl.cpp
    // (gow_iconos.cpp names keys for on-screen prompts, gow_integracion.cpp
    // keeps a desktop window from minimising). No keyboard and no desktop
    // window here: no name, nothing to change.
    const char *glfwGetKeyName(int, int)
    {
        return nullptr;
    }

    void glfwSetWindowAttrib(void *, int, int)
    {
    }
}
