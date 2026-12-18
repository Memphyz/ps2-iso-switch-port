// FSR 1's upscaler (EASU) in the presentation, behind GOW_FSR=1.
//
// The runtime maps the GS frame (512x448, or PS2X_GS_HW_SCALE times it) onto
// the screen with one fragment shader: FXAA, or a bicubic followed by a
// contrast-adaptive sharpen (GOW_SCALER, GOW_SHARPEN, TOBIICHI_FXAA;
// gs_host_present.cpp). A bicubic keeps the stairs of slanted edges; EASU
// stretches its kernel along the edge it finds, and smooths them. Here the
// bicubic is replaced by EASU and the rest stays: the FXAA pass before it and
// the sharpen after it (in place of FSR's own RCAS, which would need another
// render target).
//
// Linked with -Wl,--wrap=LoadShaderFromMemory: the shader is told by its
// text, so nothing of the upstream is edited. If the text is not the one
// expected, or the result does not compile, the original shader is loaded.
//
// EASU after AMD's ffx_fsr1.h (FidelityFX Super Resolution 1.0, MIT license,
// Copyright (c) 2021 Advanced Micro Devices, Inc.).

#include "raylib.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" Shader __real_LoadShaderFromMemory(const char *vertex, const char *fragment);
extern "C" unsigned int rlGetShaderIdDefault(void);

namespace
{
    const char *const kEasu = R"GLSL(
void easuTap(inout vec3 sum, inout float weight, vec2 off, vec2 dir, vec2 len, float lob, float clp, vec3 color)
{
    vec2 v = vec2(off.x * dir.x + off.y * dir.y, off.y * dir.x - off.x * dir.y) * len;
    float d2 = min(dot(v, v), clp);
    float wB = 0.4 * d2 - 1.0, wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    float w = (1.5625 * wB - 0.5625) * wA;
    sum += color * w;
    weight += w;
}

void easuSet(inout vec2 dir, inout float len, float w, float a, float b, float c, float d, float e)
{
    float dirX = d - b, dirY = e - a;
    float lenX = clamp(abs(dirX) / max(max(abs(d - c), abs(c - b)), 1.0 / 32768.0), 0.0, 1.0);
    float lenY = clamp(abs(dirY) / max(max(abs(e - c), abs(c - a)), 1.0 / 32768.0), 0.0, 1.0);
    dir += vec2(dirX, dirY) * w;
    len += (lenX * lenX + lenY * lenY) * w;
}

float easuLuma(vec3 c) { return c.b * 0.5 + (c.r * 0.5 + c.g); }

vec3 easu(vec2 uv)
{
    vec2 pp = uv * vec2(textureSize(texture0, 0)) - 0.5; // the texture may be larger than the frame (srcSize)
    vec2 base = floor(pp);
    pp -= base;
    ivec2 p = ivec2(base), last = ivec2(srcSize) - 1;
#define EASU_AT(x, y) texelFetch(texture0, clamp(p + ivec2(x, y), ivec2(0), last), 0).rgb
    vec3 b = EASU_AT(0, -1), c = EASU_AT(1, -1);
    vec3 e = EASU_AT(-1, 0), f = EASU_AT(0, 0), g = EASU_AT(1, 0), h = EASU_AT(2, 0);
    vec3 i = EASU_AT(-1, 1), j = EASU_AT(0, 1), k = EASU_AT(1, 1), l = EASU_AT(2, 1);
    vec3 n = EASU_AT(0, 2), o = EASU_AT(1, 2);
    float bL = easuLuma(b), cL = easuLuma(c), eL = easuLuma(e), fL = easuLuma(f), gL = easuLuma(g), hL = easuLuma(h);
    float iL = easuLuma(i), jL = easuLuma(j), kL = easuLuma(k), lL = easuLuma(l), nL = easuLuma(n), oL = easuLuma(o);
    vec2 dir = vec2(0.0);
    float len = 0.0;
    easuSet(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);
    easuSet(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);
    easuSet(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);
    easuSet(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);
    float length2 = dot(dir, dir);
    dir = length2 < 1.0 / 32768.0 ? vec2(1.0, 0.0) : dir * inversesqrt(length2);
    len *= 0.5;
    len *= len;
    float stretch = 1.0 / max(abs(dir.x), abs(dir.y));
    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lob = 0.5 - 0.29 * len, clp = 1.0 / lob;
    vec3 sum = vec3(0.0);
    float weight = 0.0;
    easuTap(sum, weight, vec2(0.0, -1.0) - pp, dir, len2, lob, clp, b);
    easuTap(sum, weight, vec2(1.0, -1.0) - pp, dir, len2, lob, clp, c);
    easuTap(sum, weight, vec2(-1.0, 1.0) - pp, dir, len2, lob, clp, i);
    easuTap(sum, weight, vec2(0.0, 1.0) - pp, dir, len2, lob, clp, j);
    easuTap(sum, weight, vec2(0.0, 0.0) - pp, dir, len2, lob, clp, f);
    easuTap(sum, weight, vec2(-1.0, 0.0) - pp, dir, len2, lob, clp, e);
    easuTap(sum, weight, vec2(1.0, 1.0) - pp, dir, len2, lob, clp, k);
    easuTap(sum, weight, vec2(2.0, 1.0) - pp, dir, len2, lob, clp, l);
    easuTap(sum, weight, vec2(2.0, 0.0) - pp, dir, len2, lob, clp, h);
    easuTap(sum, weight, vec2(1.0, 0.0) - pp, dir, len2, lob, clp, g);
    easuTap(sum, weight, vec2(1.0, 2.0) - pp, dir, len2, lob, clp, o);
    easuTap(sum, weight, vec2(0.0, 2.0) - pp, dir, len2, lob, clp, n);
    vec3 low = min(min(f, g), min(j, k)), high = max(max(f, g), max(j, k));
    return clamp(sum / weight, low, high); // no ringing past the four nearest
}

)GLSL";

    // The texture may be larger than the frame, and past it lies the magenta
    // the runtime fills empty textures with: FXAA, which looks some pixels
    // away, brought it in as a purple dot at the bottom of the picture. Every
    // sample is kept inside the frame, and FXAA steps by the texture's pixels.
    std::string insideFrame(std::string text)
    {
        const std::string sample = "vec4 tex(vec2 uv) { return texture(texture0, uv); }", step = "    vec2 inv = 1.0 / srcSize;";
        const size_t at = text.find(sample);
        if (at == std::string::npos)
            return text;
        text.replace(at, sample.size(),
                     "vec4 tex(vec2 uv)\n{\n    vec2 size = vec2(textureSize(texture0, 0));\n"
                     "    return texture(texture0, clamp(uv, 0.5 / size, (srcSize - 0.5) / size));\n}");
        const size_t inv = text.find(step);
        if (inv != std::string::npos)
            text.replace(inv, step.size(), "    vec2 inv = 1.0 / vec2(textureSize(texture0, 0));");
        return text;
    }

    // The upstream's shader with its bicubic (from its first line to the
    // division by the weights) replaced; empty if it is not as expected.
    std::string withEasu(const std::string &text)
    {
        const std::string first = "    vec2 pos = fragTexCoord * srcSize;", last = "    c /= norm;";
        const size_t main = text.find("void main()"), from = text.find(first), to = text.find(last);
        if (main == std::string::npos || from == std::string::npos || to == std::string::npos || !(main < from && from < to))
            return {};
        return text.substr(0, main) + kEasu + text.substr(main, from - main) + "    vec4 c = vec4(easu(fragTexCoord), 1.0);" +
               text.substr(to + last.size());
    }
}

extern "C" Shader __wrap_LoadShaderFromMemory(const char *vertex, const char *fragment)
{
    if (fragment && std::strstr(fragment, "uniform vec2 srcSize;") && std::strstr(fragment, "uniform float sharpen;"))
    {
        const char *setting = std::getenv("GOW_FSR");
        const std::string text = insideFrame(fragment);
        const auto load = [&](const std::string &changed) {
            const Shader shader = changed.empty() ? Shader{} : __real_LoadShaderFromMemory(vertex, changed.c_str());
            return shader.id != rlGetShaderIdDefault() ? shader : Shader{};
        };
        if (setting && setting[0] == '1')
        {
            const Shader shader = load(withEasu(text));
            std::fprintf(stderr, "[fsr1] EASU upscaler: %s\n", shader.id ? "on" : "off (another shader text, or it does not compile)");
            if (shader.id)
                return shader;
        }
        if (const Shader shader = load(text); shader.id)
            return shader;
    }
    return __real_LoadShaderFromMemory(vertex, fragment);
}
