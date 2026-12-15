// GL probe: what desktop OpenGL the Switch's mesa (nouveau) gives a homebrew
// app, and whether it is enough for a GS renderer written for desktop GL 4.3
// (God of War's, from PS2Recomp/Tobiichi-Port): compute shaders, SSBOs,
// buffer storage, copy image, texture barrier, program binaries, timer
// queries. Writes to the screen and to sdmc:/switch/glprobe/gl.log.

#include <switch.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <glad/glad.h>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace
{
    FILE *s_log = nullptr;

    void say(const char *format, ...)
    {
        char line[1024];
        va_list args;
        va_start(args, format);
        std::vsnprintf(line, sizeof(line), format, args);
        va_end(args);
        if (s_log)
        {
            std::fprintf(s_log, "%s\n", line);
            std::fflush(s_log);
        }
    }

    EGLDisplay s_display = EGL_NO_DISPLAY;
    EGLSurface s_surface = EGL_NO_SURFACE;
    EGLContext s_context = EGL_NO_CONTEXT;

    // Tries one core-profile version; returns false (and cleans up) when the
    // driver refuses it, so the caller can step down.
    bool makeContext(EGLConfig config, int major, int minor)
    {
        const EGLint attributes[] = {EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR,
                                     EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,
                                     EGL_CONTEXT_MAJOR_VERSION_KHR,
                                     major,
                                     EGL_CONTEXT_MINOR_VERSION_KHR,
                                     minor,
                                     EGL_NONE};
        s_context = eglCreateContext(s_display, config, EGL_NO_CONTEXT, attributes);
        if (s_context == EGL_NO_CONTEXT)
        {
            say("context %d.%d core: refused (egl 0x%x)", major, minor, eglGetError());
            return false;
        }
        say("context %d.%d core: created", major, minor);
        return true;
    }

    bool initEgl()
    {
        s_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (!s_display || !eglInitialize(s_display, nullptr, nullptr))
        {
            say("eglInitialize failed: 0x%x", eglGetError());
            return false;
        }
        say("EGL %s / %s", eglQueryString(s_display, EGL_VERSION), eglQueryString(s_display, EGL_VENDOR));
        if (!eglBindAPI(EGL_OPENGL_API))
        {
            say("eglBindAPI(OPENGL) failed: 0x%x", eglGetError());
            return false;
        }
        const EGLint configAttributes[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                                           EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE,
                                           8, EGL_NONE};
        EGLConfig config;
        EGLint count = 0;
        if (!eglChooseConfig(s_display, configAttributes, &config, 1, &count) || count == 0)
        {
            say("eglChooseConfig failed: 0x%x", eglGetError());
            return false;
        }
        s_surface = eglCreateWindowSurface(s_display, config, nwindowGetDefault(), nullptr);
        if (!s_surface)
        {
            say("eglCreateWindowSurface failed: 0x%x", eglGetError());
            return false;
        }
        // Highest first: the answer we want is the best the driver offers.
        static const int versions[][2] = {{4, 6}, {4, 5}, {4, 4}, {4, 3}, {3, 3}};
        bool made = false;
        for (const auto &version : versions)
            if ((made = makeContext(config, version[0], version[1])))
                break;
        if (!made)
            return false;
        eglMakeCurrent(s_display, s_surface, s_surface, s_context);
        return true;
    }

    bool hasExtension(const char *name)
    {
        GLint count = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &count);
        for (GLint i = 0; i < count; ++i)
            if (std::strcmp(reinterpret_cast<const char *>(glGetStringi(GL_EXTENSIONS, i)), name) == 0)
                return true;
        return false;
    }

    void reportStrings()
    {
        say("GL_VENDOR   %s", glGetString(GL_VENDOR));
        say("GL_RENDERER %s", glGetString(GL_RENDERER));
        say("GL_VERSION  %s", glGetString(GL_VERSION));
        say("GLSL        %s", glGetString(GL_SHADING_LANGUAGE_VERSION));
        GLint count = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &count);
        say("extensions: %d (full list at the end of the log)", count);
    }

    // What the GoW GS renderer calls or declares, and the extension that
    // gives each to a context below the core version that has it.
    void reportFeatures()
    {
        struct Need
        {
            const char *function;
            const char *extension;
        };
        static const Need needs[] = {
            {"glDispatchCompute", "GL_ARB_compute_shader"},
            {"glBindBufferBase", "GL_ARB_shader_storage_buffer_object"},
            {"glBufferStorage", "GL_ARB_buffer_storage"},
            {"glCopyImageSubData", "GL_ARB_copy_image"},
            {"glTextureBarrier", "GL_ARB_texture_barrier"},
            {"glTextureBarrierNV", "GL_NV_texture_barrier"},
            {"glClearBufferData", "GL_ARB_clear_buffer_object"},
            {"glGetProgramBinary", "GL_ARB_get_program_binary"},
            {"glMaxShaderCompilerThreadsKHR", "GL_KHR_parallel_shader_compile"},
            {"glMaxShaderCompilerThreadsARB", "GL_ARB_parallel_shader_compile"},
            {"glQueryCounter", "GL_ARB_timer_query"},
            {"glFramebufferParameteri", "GL_ARB_framebuffer_no_attachments"},
            {"glMemoryBarrier", "GL_ARB_shader_image_load_store"},
            {"glFenceSync", "GL_ARB_sync"},
        };
        say("-- functions / extensions the GS renderer uses --");
        for (const Need &need : needs)
            say("  %-32s %-4s  %-38s %s", need.function, eglGetProcAddress(need.function) ? "ptr" : "NULL",
                need.extension, hasExtension(need.extension) ? "yes" : "no");

        GLint value[3] = {};
        glGetIntegerv(GL_MAX_SHADER_STORAGE_BLOCK_SIZE, value);
        say("  max SSBO size           %d", value[0]);
        glGetIntegerv(GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS, value);
        say("  max compute SSBOs       %d", value[0]);
        glGetIntegerv(GL_MAX_COMPUTE_SHARED_MEMORY_SIZE, value);
        say("  max compute shared mem  %d", value[0]);
        glGetIntegerv(GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS, value);
        say("  max work group invoc.   %d", value[0]);
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, value);
        say("  max texture size        %d", value[0]);
        GLint formats = 0;
        glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
        say("  program binary formats  %d", formats);
        while (glGetError() != GL_NO_ERROR)
        {
        }
    }

    GLuint compile(GLenum type, const char *source)
    {
        GLuint shader = glCreateShader(type);
        glShaderSource(shader, 1, &source, nullptr);
        glCompileShader(shader);
        GLint ok = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok)
        {
            char info[2048];
            glGetShaderInfoLog(shader, sizeof(info), nullptr, info);
            say("  compile failed: %s", info);
            glDeleteShader(shader);
            return 0;
        }
        return shader;
    }

    // A 430 core compute shader that writes an SSBO, read back on the CPU: the
    // path the GS renderer depends on, end to end, with its cost.
    void testCompute()
    {
        say("-- compute + SSBO round trip --");
        static const char *source = "#version 430 core\n"
                                    "layout(local_size_x = 64) in;\n"
                                    "layout(std430, binding = 0) buffer Data { uint v[]; };\n"
                                    "void main() { uint i = gl_GlobalInvocationID.x; v[i] = i * 3u + 1u; }\n";
        auto start = std::chrono::steady_clock::now();
        GLuint shader = compile(GL_COMPUTE_SHADER, source);
        if (!shader)
            return;
        GLuint program = glCreateProgram();
        glAttachShader(program, shader);
        glLinkProgram(program);
        GLint ok = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        double compileMs =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        say("  compile + link: %s, %.2f ms", ok ? "ok" : "FAILED", compileMs);
        if (!ok)
            return;

        constexpr GLuint kCount = 1 << 20;
        GLuint buffer = 0;
        glGenBuffers(1, &buffer);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, buffer);
        glBufferData(GL_SHADER_STORAGE_BUFFER, kCount * sizeof(GLuint), nullptr, GL_DYNAMIC_COPY);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buffer);
        glUseProgram(program);

        start = std::chrono::steady_clock::now();
        glDispatchCompute(kCount / 64, 1, 1);
        glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
        std::vector<GLuint> result(kCount);
        glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, kCount * sizeof(GLuint), result.data());
        double runMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

        GLuint bad = 0;
        for (GLuint i = 0; i < kCount; ++i)
            if (result[i] != i * 3u + 1u)
                ++bad;
        say("  dispatch %u invocations + readback: %.2f ms, %u wrong values, gl error 0x%x", kCount, runMs, bad,
            glGetError());
        glDeleteBuffers(1, &buffer);
        glDeleteProgram(program);
        glDeleteShader(shader);
    }

    // glBufferStorage with a persistent mapping: the GS renderer's upload
    // rings rely on it.
    void testBufferStorage()
    {
        say("-- persistent mapped buffer storage --");
        using BufferStorage = void (*)(GLenum, GLsizeiptr, const void *, GLbitfield);
        auto bufferStorage = reinterpret_cast<BufferStorage>(eglGetProcAddress("glBufferStorage"));
        if (!bufferStorage)
        {
            say("  glBufferStorage missing");
            return;
        }
        constexpr GLbitfield kMapPersistent = 0x0040; // GL_MAP_PERSISTENT_BIT
        constexpr GLbitfield kMapCoherent = 0x0080;   // GL_MAP_COHERENT_BIT
        GLuint buffer = 0;
        glGenBuffers(1, &buffer);
        glBindBuffer(GL_ARRAY_BUFFER, buffer);
        const GLbitfield flags = GL_MAP_WRITE_BIT | kMapPersistent | kMapCoherent;
        bufferStorage(GL_ARRAY_BUFFER, 4 << 20, nullptr, flags);
        void *mapped = glMapBufferRange(GL_ARRAY_BUFFER, 0, 4 << 20, flags);
        say("  storage + persistent map: %s, gl error 0x%x", mapped ? "ok" : "FAILED", glGetError());
        if (mapped)
            glUnmapBuffer(GL_ARRAY_BUFFER);
        glDeleteBuffers(1, &buffer);
    }

    void listExtensions()
    {
        GLint count = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &count);
        if (!s_log)
            return;
        std::fprintf(s_log, "-- all extensions --\n");
        for (GLint i = 0; i < count; ++i)
            std::fprintf(s_log, "%s\n", glGetStringi(GL_EXTENSIONS, i));
        std::fflush(s_log);
    }

    void shutdownEgl()
    {
        if (s_display == EGL_NO_DISPLAY)
            return;
        eglMakeCurrent(s_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (s_context)
            eglDestroyContext(s_display, s_context);
        if (s_surface)
            eglDestroySurface(s_display, s_surface);
        eglTerminate(s_display);
    }
}

int main(int, char **)
{
    mkdir("sdmc:/switch/glprobe", 0777);
    s_log = std::fopen("sdmc:/switch/glprobe/gl.log", "w");
    say("GL probe");

    bool ready = initEgl() && gladLoadGL();
    if (ready)
    {
        reportStrings();
        reportFeatures();
        testCompute();
        testBufferStorage();
        listExtensions();
    }
    else
    {
        say("no GL context; stopping");
    }
    say("done; press + to exit");
    if (s_log)
        std::fclose(s_log);
    s_log = nullptr;

    // The GL context owns the window, so the report goes to the log only, and
    // the screen is cleared green (works) or red (no context) as a signal.
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    while (appletMainLoop())
    {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus)
            break;
        if (ready)
        {
            glClearColor(0.1f, 0.6f, 0.2f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            eglSwapBuffers(s_display, s_surface);
        }
        else
        {
            svcSleepThread(16'000'000);
        }
    }
    shutdownEgl();
    return 0;
}
