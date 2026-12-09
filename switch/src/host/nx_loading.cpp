// The loading screen (nx_loading.h). How far along the bar is comes from
// how long the last boot took (tmp/boot-seconds.txt), eased so that it
// slows toward 95% rather than stopping; once the game runs it fills, then
// the screen fades out over the game.

#include "host/nx_loading.h"

#include "loading_frag_dksh.h"
#include "loading_vert_dksh.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gh2::nx
{
    namespace
    {
        constexpr const char *kBootFile = "boot-seconds.txt"; // in the working directory: each edition its own
        constexpr uint32_t kUniformBytes = 256; // DK_UNIFORM_BUF_ALIGNMENT
        constexpr uint32_t kWidth = 1280, kHeight = 720;
        // Steady: this many new frames, each within this of the last.
        constexpr int kSteadyFrames = 20;
        constexpr auto kSteadyGap = std::chrono::milliseconds(100);
        constexpr double kFillSeconds = 0.45, kFadeSeconds = 0.7, kIntroSeconds = 0.8;

        struct Uniforms
        {
            float params[4]; // seconds, progress, opacity, intro
            float screen[4];
        };
    }

    bool LoadingScreen::initialize(Gpu &gpu)
    {
        m_gpu = &gpu;
        m_start = clock::now();
        if (FILE *in = std::fopen(kBootFile, "r"))
        {
            double seconds = 0.0;
            if (std::fscanf(in, "%lf", &seconds) == 1 && seconds > 3.0 && seconds < 600.0)
                m_expected = seconds;
            std::fclose(in);
        }
        struct Code
        {
            const uint8_t *bytes;
            uint32_t size;
            DkShader *shader;
        };
        const Code codes[] = {
            {kLoadingVertDksh, sizeof(kLoadingVertDksh), &m_vertex},
            {kLoadingFragDksh, sizeof(kLoadingFragDksh), &m_fragment},
        };
        uint32_t total = 0;
        for (const Code &c : codes)
            total += (c.size + DK_SHADER_CODE_ALIGNMENT - 1u) & ~(DK_SHADER_CODE_ALIGNMENT - 1u);
        DkMemBlockMaker maker;
        dkMemBlockMakerDefaults(&maker, gpu.device, (total + DK_MEMBLOCK_ALIGNMENT - 1u) & ~(DK_MEMBLOCK_ALIGNMENT - 1u));
        maker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code;
        m_code = dkMemBlockCreate(&maker);
        if (!m_code)
            return false;
        uint32_t at = 0;
        for (const Code &c : codes)
        {
            std::memcpy(static_cast<uint8_t *>(dkMemBlockGetCpuAddr(m_code)) + at, c.bytes, c.size);
            DkShaderMaker shaderMaker;
            dkShaderMakerDefaults(&shaderMaker, m_code, at);
            dkShaderInitialize(c.shader, &shaderMaker);
            if (!dkShaderIsValid(c.shader))
                return false;
            at += (c.size + DK_SHADER_CODE_ALIGNMENT - 1u) & ~(DK_SHADER_CODE_ALIGNMENT - 1u);
        }
        m_uniforms = gpu.data.alloc(kUniformBytes, kUniformBytes);
        if (!m_uniforms)
            return false;
        m_ready = true;
        std::fprintf(stderr, "[loading] on, the last boot took %.1f s\n", m_expected);
        return true;
    }

    void LoadingScreen::shutdown()
    {
        if (m_gpu && m_uniforms)
            m_gpu->data.free(m_uniforms);
        if (m_code)
            dkMemBlockDestroy(m_code);
        m_code = nullptr;
        m_ready = false;
    }

    void LoadingScreen::gameFrame(bool moviePlaying)
    {
        if (!active() || m_loaded != clock::time_point{})
            return;
        const auto now = clock::now();
        m_streak = m_hasLastFrame && now - m_lastFrame <= kSteadyGap ? m_streak + 1 : 1;
        m_lastFrame = now;
        m_hasLastFrame = true;
        if (m_streak < kSteadyFrames && !moviePlaying)
            return;
        m_loaded = now;
        const double seconds = std::chrono::duration<double>(now - m_start).count();
        m_progressAtLoad = progress(seconds);
        std::fprintf(stderr, "[loading] the game runs after %.1f s\n", seconds);
        if (FILE *out = std::fopen(kBootFile, "w"))
        {
            std::fprintf(out, "%.1f\n", seconds);
            std::fclose(out);
        }
    }

    float LoadingScreen::progress(double seconds) const
    {
        // Linear to 80% at the expected time, then easing toward 95%.
        const double x = seconds / m_expected;
        if (x <= 1.0)
            return static_cast<float>(0.8 * x);
        return static_cast<float>(0.95 - 0.15 * std::exp(-(x - 1.0) * 3.0));
    }

    void LoadingScreen::draw(DkCmdBuf cmd, const GpuImage &into)
    {
        if (!active())
            return;
        const auto now = clock::now();
        const double seconds = std::chrono::duration<double>(now - m_start).count();
        float shown = progress(seconds), opacity = 1.0f;
        if (m_loaded != clock::time_point{})
        {
            const double since = std::chrono::duration<double>(now - m_loaded).count();
            const double fill = std::min(since / kFillSeconds, 1.0);
            shown = m_progressAtLoad + (1.0f - m_progressAtLoad) * static_cast<float>(1.0 - (1.0 - fill) * (1.0 - fill));
            const double fade = std::clamp((since - kFillSeconds) / kFadeSeconds, 0.0, 1.0);
            opacity = static_cast<float>(1.0 - fade * fade * (3.0 - 2.0 * fade));
            if (fade >= 1.0)
            {
                m_done = true;
                std::fprintf(stderr, "[loading] done\n");
                return;
            }
        }
        Uniforms u{};
        u.params[0] = static_cast<float>(seconds);
        u.params[1] = shown;
        u.params[2] = opacity;
        u.params[3] = static_cast<float>(std::min(seconds / kIntroSeconds, 1.0));
        u.screen[0] = static_cast<float>(kWidth);
        u.screen[1] = static_cast<float>(kHeight);

        dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
        DkImageView view;
        dkImageViewDefaults(&view, &into.image);
        dkCmdBufBindRenderTarget(cmd, &view, nullptr);
        const DkViewport viewport{0.0f, 0.0f, static_cast<float>(kWidth), static_cast<float>(kHeight), 0.0f, 1.0f};
        dkCmdBufSetViewports(cmd, 0, &viewport, 1);
        const DkScissor all{0, 0, kWidth, kHeight};
        dkCmdBufSetScissors(cmd, 0, &all, 1);
        const DkShader *shaders[] = {&m_vertex, &m_fragment};
        dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
        dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
        dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
        dkCmdBufPushConstants(cmd, m_uniforms.gpu(), kUniformBytes, 0, sizeof u, &u);
        dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, m_uniforms.gpu(), kUniformBytes);
        DkRasterizerState raster;
        dkRasterizerStateDefaults(&raster);
        raster.cullMode = DkFace_None;
        dkCmdBufBindRasterizerState(cmd, &raster);
        DkDepthStencilState depth;
        dkDepthStencilStateDefaults(&depth);
        depth.depthTestEnable = 0;
        depth.depthWriteEnable = 0;
        depth.stencilTestEnable = 0;
        dkCmdBufBindDepthStencilState(cmd, &depth);
        DkColorWriteState colorWrite;
        dkColorWriteStateDefaults(&colorWrite);
        dkCmdBufBindColorWriteState(cmd, &colorWrite);
        DkColorState color;
        dkColorStateDefaults(&color);
        color.blendEnableMask = opacity < 1.0f ? 1u : 0u;
        dkCmdBufBindColorState(cmd, &color);
        DkBlendState blend;
        dkBlendStateDefaults(&blend);
        blend.colorBlendOp = DkBlendOp_Add;
        blend.srcColorBlendFactor = DkBlendFactor_SrcAlpha;
        blend.dstColorBlendFactor = DkBlendFactor_InvSrcAlpha;
        blend.alphaBlendOp = DkBlendOp_Add;
        blend.srcAlphaBlendFactor = DkBlendFactor_One;
        blend.dstAlphaBlendFactor = DkBlendFactor_Zero;
        dkCmdBufBindBlendStates(cmd, 0, &blend, 1);
        dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
    }
}
