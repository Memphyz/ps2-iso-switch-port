// A GL state cache in front of the GS renderer's GL calls, as PCSX2's GLState.
//
// GSHwBackend sets ~43 uniforms, 8 texture parameters, the program, blending,
// depth and the framebuffer for every batch, without looking at what is set
// already (only viewport and scissor are cached upstream). On the Switch each
// call goes through the GL lock (gl_lock.cpp) and makes Mesa's nouveau driver
// validate state again (nvc0_state_validate in the GL worker's profile). Here
// a call that sets what is set already returns at once.
//
// Only the GS contexts' calls come here (glfw_egl.cpp's glfwGetProcAddress);
// each is current on one thread, so the cache is per thread. What is cached:
// - glUniform* by (program, location), cleared for a program when it is
//   linked, loaded from a binary or deleted;
// - glUseProgram, glEnable/glDisable, blending, depth, colour mask and
//   framebuffer bindings, skipped when unchanged;
// - glTexParameteri on the 2D texture bound to the active unit, cleared for
//   a texture when it is deleted.
// glBindTexture and glActiveTexture are followed, never skipped: the port's
// own compute passes (gs_upload.cpp, gs_readback.cpp) bind on a unit of their
// own through their own pointers and leave 0 there. They do restore the
// program and the active unit, so those records stay true.
//
// The renderer's main program is never bound by this file's callers directly:
// its uniforms are only recorded, and each draw picks a light version of it
// (gs_shader_variants.cpp) or the program itself, and sends the values that
// changed since that one was last used. GOW_GL_VARIANTS=0 turns that off;
// GOW_GL_VARIANT_DIAG=1 prints what the draws used every 5 s.
//
// glGetError (once per batch upstream, for a log of at most 8 errors) returns
// GL_NO_ERROR without a call. GOW_GL_STATE_CACHE=0 turns all of it off;
// GOW_GL_GETERROR=1 keeps glGetError real.

#include "gs_shader_variants.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
    using GLenum = unsigned;
    using GLuint = unsigned;
    using GLint = int;

    constexpr GLenum kTexture2D = 0x0DE1, kTexture0 = 0x84C0, kFramebuffer = 0x8D40, kReadFramebuffer = 0x8CA8,
                     kDrawFramebuffer = 0x8CA9;

    bool enabled()
    {
        static const bool on = [] {
            const char *v = std::getenv("GOW_GL_STATE_CACHE");
            return !(v && v[0] == '0');
        }();
        return on;
    }

    struct Value
    {
        std::array<uint32_t, 4> v{};
        bool set = false;
        uint8_t type = 0;   // which glUniform*
        uint64_t stamp = 0; // when it changed (the main program's only)
    };

    struct State
    {
        GLuint program = ~0u;
        GLuint bound = ~0u; // what GL has: differs from `program` while that is the main one
        uint64_t stamp = 0;
        std::array<uint64_t, kGsVariants + 1> sent{}; // per version: the stamp its uniforms are at
        std::unordered_map<GLuint, std::vector<Value>> uniforms; // program -> by location
        std::unordered_map<GLenum, bool> caps;
        std::array<GLenum, 4> blendFunc{~0u, ~0u, ~0u, ~0u};
        std::array<GLenum, 2> blendEq{~0u, ~0u};
        std::array<uint32_t, 4> blendColor{~0u, ~0u, ~0u, ~0u};
        std::array<int, 4> colorMask{-1, -1, -1, -1};
        int depthMask = -1;
        GLenum depthFunc = ~0u;
        GLuint drawFbo = ~0u, readFbo = ~0u;
        GLenum activeUnit = 0;
        std::array<GLuint, 32> tex2D{};
        std::unordered_map<uint64_t, GLint> texParams; // (texture << 32 | pname) -> value
    };
    thread_local State t;

    // Uniforms: the arguments packed as 32-bit words, with a tag for the type.
    // For the main program, always true: the draw sends the value.
    GLuint s_main = 0;
    bool sameUniform(GLint location, const std::array<uint32_t, 4> &v, uint8_t type)
    {
        if (location < 0 || location > 4096)
            return false;
        std::vector<Value> &list = t.uniforms[t.program];
        if (list.size() <= static_cast<size_t>(location))
            list.resize(static_cast<size_t>(location) + 1);
        Value &slot = list[location];
        if (slot.set && slot.v == v)
            return true;
        slot.v = v;
        slot.set = true;
        slot.type = type;
        slot.stamp = ++t.stamp;
        return t.program == s_main;
    }

    template <class T> uint32_t word(T x)
    {
        uint32_t w = 0;
        std::memcpy(&w, &x, sizeof(T) < 4 ? sizeof(T) : 4);
        return w;
    }

    // --- the wrappers -------------------------------------------------------
    using Uniform1iFn = void (*)(GLint, GLint);
    using Uniform1fFn = void (*)(GLint, float);
    using Uniform1uiFn = void (*)(GLint, GLuint);
    using Uniform2fFn = void (*)(GLint, float, float);
    using Uniform4fFn = void (*)(GLint, float, float, float, float);
    using Uniform4iFn = void (*)(GLint, GLint, GLint, GLint, GLint);
    using Uniform4uiFn = void (*)(GLint, GLuint, GLuint, GLuint, GLuint);
    using Uniform1uivFn = void (*)(GLint, int, const GLuint *);
    Uniform1iFn s_uniform1i;
    Uniform1fFn s_uniform1f;
    Uniform1uiFn s_uniform1ui;
    Uniform2fFn s_uniform2f;
    Uniform4fFn s_uniform4f;
    Uniform4iFn s_uniform4i;
    Uniform4uiFn s_uniform4ui;
    Uniform1uivFn s_uniform1uiv;

    void uniform1i(GLint l, GLint a)
    {
        if (!sameUniform(l, {word(a), 0, 0, 1}, 1))
            s_uniform1i(l, a);
    }
    void uniform1f(GLint l, float a)
    {
        if (!sameUniform(l, {word(a), 0, 0, 2}, 2))
            s_uniform1f(l, a);
    }
    void uniform1ui(GLint l, GLuint a)
    {
        if (!sameUniform(l, {word(a), 0, 0, 3}, 3))
            s_uniform1ui(l, a);
    }
    void uniform2f(GLint l, float a, float b)
    {
        if (!sameUniform(l, {word(a), word(b), 0, 4}, 4))
            s_uniform2f(l, a, b);
    }
    void uniform4f(GLint l, float a, float b, float c, float d)
    {
        if (!sameUniform(l, {word(a), word(b), word(c), word(d)}, 5))
            s_uniform4f(l, a, b, c, d);
    }
    void uniform4i(GLint l, GLint a, GLint b, GLint c, GLint d)
    {
        if (!sameUniform(l, {word(a), word(b), word(c), word(d)}, 6))
            s_uniform4i(l, a, b, c, d);
    }
    void uniform4ui(GLint l, GLuint a, GLuint b, GLuint c, GLuint d)
    {
        if (!sameUniform(l, {a, b, c, d}, 7))
            s_uniform4ui(l, a, b, c, d);
    }
    // arrays: not cached, and the locations they cover are forgotten
    void bindReal(GLuint p);
    void uniform1uiv(GLint l, int count, const GLuint *v)
    {
        bindReal(t.program);
        if (l >= 0)
        {
            std::vector<Value> &list = t.uniforms[t.program];
            for (int i = 0; i < count && static_cast<size_t>(l + i) < list.size(); ++i)
                list[l + i].set = false;
        }
        s_uniform1uiv(l, count, v);
    }

    using UseProgramFn = void (*)(GLuint);
    UseProgramFn s_useProgram;
    void bindReal(GLuint p)
    {
        if (p == t.bound)
            return;
        t.bound = p;
        s_useProgram(p);
    }
    void useProgram(GLuint p)
    {
        t.program = p;
        if (p != s_main || p == 0)
            bindReal(p); // the main program is bound by the draw
    }

    // The main program: known by a uniform only it has. Its versions are built
    // at its first draw, at boot, so that none is compiled while playing.
    using GetUniformLocationFn = GLint (*)(GLuint, const char *);
    GetUniformLocationFn s_getUniformLocation;
    struct Version
    {
        GLuint program = 0;
        std::vector<GLint> locations; // main's location -> this program's
    };
    std::array<Version, kGsVariants + 1> s_versions; // the last is the main program itself
    std::unordered_map<GLuint, std::vector<std::string>> s_names; // program -> name by location
    bool s_built = false;
    GLint l_reinterp = -1, l_date = -1, l_swBlend = -1, l_zAlias = -1, l_zTex = -1, l_aniso = -1, l_rtTex24 = -1, l_failTint = -1,
          l_tme = -1, l_indexed = -1, l_linear = -1, l_pass = -1, l_tfx = -1;

    GLint getUniformLocation(GLuint p, const char *name)
    {
        const GLint l = s_getUniformLocation(p, name);
        static const bool on = [] {
            const char *v = std::getenv("GOW_GL_VARIANTS");
            return !(v && v[0] == '0');
        }();
        if (!on || s_built || l < 0 || l > 4096)
            return l;
        std::vector<std::string> &names = s_names[p];
        if (names.size() <= static_cast<size_t>(l))
            names.resize(static_cast<size_t>(l) + 1);
        names[l] = name;
        if (!std::strcmp(name, "uZAliasMax"))
            s_main = p;
        return l;
    }

    void buildVersions()
    {
        s_built = true;
        const auto began = std::chrono::steady_clock::now();
        const std::vector<std::string> &names = s_names[s_main];
        int made = 0;
        for (int i = 0; i <= kGsVariants; ++i)
        {
            Version &version = s_versions[i];
            version.program = i == kGsVariants ? s_main : gow_gs_variant_build(i);
            if (!version.program)
                continue;
            made += i != kGsVariants;
            for (size_t l = 0; l < names.size(); ++l)
                version.locations.push_back(names[l].empty() ? -1 : i == kGsVariants ? static_cast<GLint>(l) : s_getUniformLocation(version.program, names[l].c_str()));
        }
        const auto find = [&](const char *name) {
            for (size_t l = 0; l < names.size(); ++l)
                if (names[l] == name)
                    return static_cast<GLint>(l);
            return -1;
        };
        l_reinterp = find("uReinterp"), l_date = find("uDate"), l_swBlend = find("uSwBlend"), l_zAlias = find("uZAlias"), l_zTex = find("uZTex");
        l_aniso = find("uAniso"), l_rtTex24 = find("uRtTex24"), l_failTint = find("uFailTint"), l_tme = find("uTme"), l_indexed = find("uIndexed");
        l_linear = find("uLinear"), l_pass = find("uPass"), l_tfx = find("uTfx");
        std::fprintf(stderr, "[gs-variants] %d of %d light versions of the GS shader in %lld ms\n", made, kGsVariants,
                     static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count()));
    }

    // Which version this draw can use: the order of gow_gs_variant_build.
    int pickVersion(const std::vector<Value> &values)
    {
        const auto at = [&](GLint l) { return l >= 0 && static_cast<size_t>(l) < values.size() ? static_cast<int>(values[l].v[0]) : 0; };
        if (at(l_date) | at(l_swBlend) | at(l_zAlias) | at(l_failTint))
            return kGsVariants;
        const int test = at(l_pass) != 0 ? 2 : 0;
        if (!at(l_tme))
            return test;
        // these are only set by textured draws: an untextured one leaves the last values
        if (at(l_reinterp) | at(l_zTex) | at(l_rtTex24) | (at(l_aniso) > 1))
            return kGsVariants;
        const int texture = at(l_indexed) ? (at(l_linear) ? 1 : 2) : (at(l_linear) ? 3 : 4);
        return texture * 4 + test + (at(l_tfx) == 0 ? 1 : 0);
    }

    void report(int used)
    {
        static const bool on = std::getenv("GOW_GL_VARIANT_DIAG") != nullptr;
        if (!on)
            return;
        static std::array<unsigned, kGsVariants + 1> counts{};
        static auto next = std::chrono::steady_clock::now();
        ++counts[used];
        const auto now = std::chrono::steady_clock::now();
        if (now < next)
            return;
        next = now + std::chrono::seconds(5);
        std::fprintf(stderr, "[gs-variants] draws:");
        for (int i = 0; i <= kGsVariants; ++i)
            if (counts[i])
                std::fprintf(stderr, " %d=%u", i, counts[i]); // the last is the full program
        std::fprintf(stderr, "\n");
        counts.fill(0);
    }

    // Before a draw with the main program: bind the version, bring it up to date.
    void prepareDraw()
    {
        if (t.program != s_main || s_main == 0)
            return;
        if (!s_built)
            buildVersions();
        const std::vector<Value> &values = t.uniforms[s_main];
        int used = pickVersion(values);
        if (!s_versions[used].program)
            used = kGsVariants;
        report(used);
        const Version &version = s_versions[used];
        bindReal(version.program);
        uint64_t &sent = t.sent[used];
        if (sent == t.stamp)
            return;
        const size_t count = std::min(values.size(), version.locations.size());
        for (size_t l = 0; l < count; ++l)
        {
            const Value &value = values[l];
            const GLint to = version.locations[l];
            if (!value.set || value.stamp <= sent || to < 0)
                continue;
            float f[4];
            std::memcpy(f, value.v.data(), sizeof f);
            const std::array<uint32_t, 4> &v = value.v;
            switch (value.type)
            {
            case 1: s_uniform1i(to, static_cast<GLint>(v[0])); break;
            case 2: s_uniform1f(to, f[0]); break;
            case 3: s_uniform1ui(to, v[0]); break;
            case 4: s_uniform2f(to, f[0], f[1]); break;
            case 5: s_uniform4f(to, f[0], f[1], f[2], f[3]); break;
            case 6: s_uniform4i(to, static_cast<GLint>(v[0]), static_cast<GLint>(v[1]), static_cast<GLint>(v[2]), static_cast<GLint>(v[3])); break;
            case 7: s_uniform4ui(to, v[0], v[1], v[2], v[3]); break;
            }
        }
        sent = t.stamp;
    }
    using DrawArraysFn = void (*)(GLenum, GLint, int);
    using DrawElementsFn = void (*)(GLenum, int, GLenum, const void *);
    DrawArraysFn s_drawArrays;
    DrawElementsFn s_drawElements;
    void drawArrays(GLenum mode, GLint first, int count)
    {
        prepareDraw();
        s_drawArrays(mode, first, count);
    }
    void drawElements(GLenum mode, int count, GLenum type, const void *indices)
    {
        prepareDraw();
        s_drawElements(mode, count, type, indices);
    }

    using ProgramFn = void (*)(GLuint);
    ProgramFn s_linkProgram, s_deleteProgram;
    void linkProgram(GLuint p)
    {
        t.uniforms.erase(p);
        s_linkProgram(p);
    }
    void deleteProgram(GLuint p)
    {
        t.uniforms.erase(p);
        if (t.program == p)
            t.program = t.bound = ~0u; // GL keeps it in use until another is bound: let the next bind through
        s_deleteProgram(p);
    }
    using ProgramBinaryFn = void (*)(GLuint, GLenum, const void *, int);
    ProgramBinaryFn s_programBinary;
    void programBinary(GLuint p, GLenum format, const void *data, int length)
    {
        t.uniforms.erase(p);
        s_programBinary(p, format, data, length);
    }

    using CapFn = void (*)(GLenum);
    CapFn s_enable, s_disable;
    void enable(GLenum cap)
    {
        auto it = t.caps.find(cap);
        if (it != t.caps.end() && it->second)
            return;
        t.caps[cap] = true;
        s_enable(cap);
    }
    void disable(GLenum cap)
    {
        auto it = t.caps.find(cap);
        if (it != t.caps.end() && !it->second)
            return;
        t.caps[cap] = false;
        s_disable(cap);
    }

    using BlendFuncSeparateFn = void (*)(GLenum, GLenum, GLenum, GLenum);
    BlendFuncSeparateFn s_blendFuncSeparate;
    void blendFuncSeparate(GLenum a, GLenum b, GLenum c, GLenum d)
    {
        const std::array<GLenum, 4> v{a, b, c, d};
        if (v == t.blendFunc)
            return;
        t.blendFunc = v;
        s_blendFuncSeparate(a, b, c, d);
    }
    using BlendEquationSeparateFn = void (*)(GLenum, GLenum);
    BlendEquationSeparateFn s_blendEquationSeparate;
    void blendEquationSeparate(GLenum a, GLenum b)
    {
        const std::array<GLenum, 2> v{a, b};
        if (v == t.blendEq)
            return;
        t.blendEq = v;
        s_blendEquationSeparate(a, b);
    }
    using BlendColorFn = void (*)(float, float, float, float);
    BlendColorFn s_blendColor;
    void blendColor(float r, float g, float b, float a)
    {
        const std::array<uint32_t, 4> v{word(r), word(g), word(b), word(a)};
        if (v == t.blendColor)
            return;
        t.blendColor = v;
        s_blendColor(r, g, b, a);
    }
    using ColorMaskFn = void (*)(unsigned char, unsigned char, unsigned char, unsigned char);
    ColorMaskFn s_colorMask;
    void colorMask(unsigned char r, unsigned char g, unsigned char b, unsigned char a)
    {
        const std::array<int, 4> v{r, g, b, a};
        if (v == t.colorMask)
            return;
        t.colorMask = v;
        s_colorMask(r, g, b, a);
    }
    using DepthMaskFn = void (*)(unsigned char);
    DepthMaskFn s_depthMask;
    void depthMask(unsigned char m)
    {
        if (t.depthMask == m)
            return;
        t.depthMask = m;
        s_depthMask(m);
    }
    using DepthFuncFn = void (*)(GLenum);
    DepthFuncFn s_depthFunc;
    void depthFunc(GLenum f)
    {
        if (t.depthFunc == f)
            return;
        t.depthFunc = f;
        s_depthFunc(f);
    }

    using BindFramebufferFn = void (*)(GLenum, GLuint);
    BindFramebufferFn s_bindFramebuffer;
    void bindFramebuffer(GLenum target, GLuint fbo)
    {
        if (target == kFramebuffer)
        {
            if (t.drawFbo == fbo && t.readFbo == fbo)
                return;
            t.drawFbo = t.readFbo = fbo;
        }
        else if (target == kDrawFramebuffer)
        {
            if (t.drawFbo == fbo)
                return;
            t.drawFbo = fbo;
        }
        else if (target == kReadFramebuffer)
        {
            if (t.readFbo == fbo)
                return;
            t.readFbo = fbo;
        }
        s_bindFramebuffer(target, fbo);
    }
    using DeleteNamesFn = void (*)(int, const GLuint *);
    DeleteNamesFn s_deleteFramebuffers, s_deleteTextures;
    void deleteFramebuffers(int n, const GLuint *names)
    {
        for (int i = 0; i < n; ++i)
        {
            if (t.drawFbo == names[i])
                t.drawFbo = 0;
            if (t.readFbo == names[i])
                t.readFbo = 0;
        }
        s_deleteFramebuffers(n, names);
    }

    using ActiveTextureFn = void (*)(GLenum);
    ActiveTextureFn s_activeTexture;
    void activeTexture(GLenum unit)
    {
        t.activeUnit = unit - kTexture0;
        s_activeTexture(unit);
    }
    using BindTextureFn = void (*)(GLenum, GLuint);
    BindTextureFn s_bindTexture;
    void bindTexture(GLenum target, GLuint texture)
    {
        if (target == kTexture2D && t.activeUnit < t.tex2D.size())
            t.tex2D[t.activeUnit] = texture;
        s_bindTexture(target, texture);
    }
    void deleteTextures(int n, const GLuint *names)
    {
        for (int i = 0; i < n; ++i)
        {
            for (auto it = t.texParams.begin(); it != t.texParams.end();)
                it = (it->first >> 32) == names[i] ? t.texParams.erase(it) : std::next(it);
            for (GLuint &bound : t.tex2D)
                if (bound == names[i])
                    bound = 0;
        }
        s_deleteTextures(n, names);
    }
    using TexParameteriFn = void (*)(GLenum, GLenum, GLint);
    TexParameteriFn s_texParameteri;
    void texParameteri(GLenum target, GLenum pname, GLint value)
    {
        if (target == kTexture2D && t.activeUnit < t.tex2D.size() && t.tex2D[t.activeUnit] != 0)
        {
            const uint64_t key = (static_cast<uint64_t>(t.tex2D[t.activeUnit]) << 32) | pname;
            auto it = t.texParams.find(key);
            if (it != t.texParams.end() && it->second == value)
                return;
            t.texParams[key] = value;
        }
        s_texParameteri(target, pname, value);
    }

    GLenum getError()
    {
        return 0;
    }

    template <class F> void *hook(void *real, F &slot, F wrapper)
    {
        slot = reinterpret_cast<F>(real);
        return reinterpret_cast<void *>(wrapper);
    }
}

// A context was made current on this thread: what is recorded is another's.
extern "C" void gow_gl_state_cache_reset(void)
{
    t = State{};
}

// The GS contexts' entry point for `name`: a caching wrapper calling `real`
// (already behind the GL lock), or `real` itself.
extern "C" void *gow_gl_state_cache(const char *name, void *real)
{
    if (!real || !enabled() || std::strncmp(name, "gl", 2) != 0)
        return real;
    const char *n = name + 2;
    if (!std::strcmp(n, "GetError"))
    {
        static const bool keep = std::getenv("GOW_GL_GETERROR") != nullptr;
        return keep ? real : reinterpret_cast<void *>(&getError);
    }
#define GOW_HOOK(fn, slot, wrapper)                                                                                   \
    if (!std::strcmp(n, fn))                                                                                           \
        return hook(real, slot, &wrapper);
    GOW_HOOK("Uniform1i", s_uniform1i, uniform1i)
    GOW_HOOK("Uniform1f", s_uniform1f, uniform1f)
    GOW_HOOK("Uniform1ui", s_uniform1ui, uniform1ui)
    GOW_HOOK("Uniform2f", s_uniform2f, uniform2f)
    GOW_HOOK("Uniform4f", s_uniform4f, uniform4f)
    GOW_HOOK("Uniform4i", s_uniform4i, uniform4i)
    GOW_HOOK("Uniform4ui", s_uniform4ui, uniform4ui)
    GOW_HOOK("Uniform1uiv", s_uniform1uiv, uniform1uiv)
    GOW_HOOK("UseProgram", s_useProgram, useProgram)
    GOW_HOOK("GetUniformLocation", s_getUniformLocation, getUniformLocation)
    GOW_HOOK("DrawArrays", s_drawArrays, drawArrays)
    GOW_HOOK("DrawElements", s_drawElements, drawElements)
    GOW_HOOK("LinkProgram", s_linkProgram, linkProgram)
    GOW_HOOK("DeleteProgram", s_deleteProgram, deleteProgram)
    GOW_HOOK("ProgramBinary", s_programBinary, programBinary)
    GOW_HOOK("Enable", s_enable, enable)
    GOW_HOOK("Disable", s_disable, disable)
    GOW_HOOK("BlendFuncSeparate", s_blendFuncSeparate, blendFuncSeparate)
    GOW_HOOK("BlendEquationSeparate", s_blendEquationSeparate, blendEquationSeparate)
    GOW_HOOK("BlendColor", s_blendColor, blendColor)
    GOW_HOOK("ColorMask", s_colorMask, colorMask)
    GOW_HOOK("DepthMask", s_depthMask, depthMask)
    GOW_HOOK("DepthFunc", s_depthFunc, depthFunc)
    GOW_HOOK("BindFramebuffer", s_bindFramebuffer, bindFramebuffer)
    GOW_HOOK("DeleteFramebuffers", s_deleteFramebuffers, deleteFramebuffers)
    GOW_HOOK("ActiveTexture", s_activeTexture, activeTexture)
    GOW_HOOK("BindTexture", s_bindTexture, bindTexture)
    GOW_HOOK("DeleteTextures", s_deleteTextures, deleteTextures)
    GOW_HOOK("TexParameteri", s_texParameteri, texParameteri)
#undef GOW_HOOK
    return real;
}
