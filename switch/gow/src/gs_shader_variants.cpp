// Light versions of the GS renderer's one fragment shader.
//
// GSHwBackend draws everything with one program that can do all the GS does:
// per pixel it asks which kind of texture, which function, whether to test
// alpha, whether to read the target. The NV120 pays for those questions on
// every layer of a particle effect, and because the program contains
// `discard` the GPU cannot drop hidden pixels before running it.
//
// Here the same source is compiled again with the common answers written in
// as constants: the compiler removes the rest. gl_state_cache.cpp picks one at
// each draw from the uniforms the renderer set; a draw that needs something
// rare keeps the full program. The arithmetic is the same text, so the
// picture is too.

#include <EGL/egl.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "gs_shader_variants.h"

extern "C" void *gow_gl_wrap(const char *name, void *real);

namespace
{
    std::string s_vertex, s_fragment;

    bool fold(std::string &text, const char *from, const std::string &to)
    {
        const size_t at = text.find(from);
        if (at == std::string::npos)
        {
            std::fprintf(stderr, "[gs-variants] not found in the shader: %s\n", from);
            return false;
        }
        text.replace(at, std::strlen(from), to);
        return true;
    }

    template <class F> F load(const char *name)
    {
        return reinterpret_cast<F>(gow_gl_wrap(name, reinterpret_cast<void *>(eglGetProcAddress(name))));
    }

    unsigned compile(unsigned type, const std::string &text)
    {
        static const auto create = load<unsigned (*)(unsigned)>("glCreateShader");
        static const auto source = load<void (*)(unsigned, int, const char *const *, const int *)>("glShaderSource");
        static const auto build = load<void (*)(unsigned)>("glCompileShader");
        static const auto query = load<void (*)(unsigned, unsigned, int *)>("glGetShaderiv");
        static const auto log = load<void (*)(unsigned, int, int *, char *)>("glGetShaderInfoLog");
        const unsigned shader = create(type);
        const char *string = text.c_str();
        source(shader, 1, &string, nullptr);
        build(shader);
        int ok = 0;
        query(shader, 0x8B81 /*COMPILE_STATUS*/, &ok);
        if (!ok)
        {
            char message[1024]{};
            log(shader, sizeof message, nullptr, message);
            std::fprintf(stderr, "[gs-variants] shader error: %s\n", message);
        }
        return shader;
    }
}

void gow_gs_variant_source(const std::string &text)
{
    if (text.find("out vec4 oBlend") != std::string::npos)
        s_fragment = text;
    else if (text.find("uniform float uUvMul;") != std::string::npos)
        s_vertex = text;
}

// index: texture (0 none, 1 indexed bilinear, 2 indexed point, 3 direct
// bilinear, 4 direct point) * 4 + alpha test * 2 + modulate only
unsigned gow_gs_variant_build(int index)
{
    if (s_vertex.empty() || s_fragment.empty() || index < 0 || index >= kGsVariants)
        return 0;
    const int texture = index / 4;
    const bool test = (index & 2) != 0, modulate = (index & 1) != 0;
    std::string text = s_fragment;
    const std::string n = std::string("const int uTme = ") + (texture ? "1" : "0");
    bool ok = fold(text, "uniform int uReinterp;", "const int uReinterp = 0;");
    ok = fold(text, "uniform int uDate, uDatm;", "const int uDate = 0, uDatm = 0;") && ok;
    ok = fold(text, "uniform int uSwBlend, uColClamp;", "const int uSwBlend = 0, uColClamp = 1;") && ok;
    ok = fold(text, "uniform int uZAlias, uZAliasWrite;", "const int uZAlias = 0, uZAliasWrite = 0;") && ok;
    ok = fold(text, "uniform int uZTex;", "const int uZTex = 0;") && ok;
    ok = fold(text, "uniform int uAniso;", "const int uAniso = 1;") && ok;
    ok = fold(text, "uniform int uRtTex24;", "const int uRtTex24 = 0;") && ok;
    ok = fold(text, "uniform int uFailTint;", "const int uFailTint = 0;") && ok;
    ok = fold(text, "uniform int uIndexed, uLinear;",
              std::string("const int uIndexed = ") + (texture == 1 || texture == 2 ? "1" : "0") + ", uLinear = " + (texture == 1 || texture == 3 ? "1;" : "0;")) && ok;
    ok = fold(text, "uniform int uTme, uFst, uTfx, uTcc, uIip;",
              modulate ? "uniform int uFst, uTcc, uIip; " + n + ", uTfx = 0;" : "uniform int uFst, uTfx, uTcc, uIip; " + n + ";") && ok;
    if (!test)
        ok = fold(text, "uniform int uPass;", "const int uPass = 0;") && ok;
    if (!ok)
        return 0;
    static const auto create = load<unsigned (*)()>("glCreateProgram");
    static const auto attach = load<void (*)(unsigned, unsigned)>("glAttachShader");
    static const auto link = load<void (*)(unsigned)>("glLinkProgram");
    static const auto query = load<void (*)(unsigned, unsigned, int *)>("glGetProgramiv");
    static const auto drop = load<void (*)(unsigned)>("glDeleteShader");
    const unsigned v = compile(0x8B31, s_vertex), f = compile(0x8B30, text), program = create();
    attach(program, v);
    attach(program, f);
    link(program);
    int linked = 0;
    query(program, 0x8B82 /*LINK_STATUS*/, &linked);
    drop(v);
    drop(f);
    return linked ? program : 0;
}
