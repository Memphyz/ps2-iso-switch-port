// Upstream's SceneRenderer (src/host/scene_renderer.cpp, GHClassic v0.9.2)
// over deko3d. The CPU side (what each draw is given, the frame data, the
// target runs, the crowd's window, the post stage's passes, eviction) is
// upstream's, kept line for line where it can be so a bump of the submodule
// diffs cleanly against it. What differs is the GPU side:
//
// - Vulkan's push constants are a uniform buffer at binding 0, which
//   dkCmdBufPushConstants updates in the command stream before each draw;
//   the shaders are upstream's with `push_constant` and `set =` rewritten
//   (switch/cmake/dksh.cmake): binding B of set S is S * 8 + B here.
// - Pipelines are state set as it changes; render passes are render target
//   binds, clears and barriers.
// - Memory is sub-allocated from big blocks (nx_gpu.cpp); images are
//   sampled through one descriptor table, a texture handle naming the image
//   and one of four samplers.
//
// Not here yet: multisampling and temporal_aa (the settings are ignored).

#include "host/nx_scene_renderer.h"

#include "host/log.h"
#include "host/mesh_push.h"
#include "milo/layout.h"
#include "render/camera.h"
#include "render/vector_fonts.h"
#include "settings/settings.h"

#include "mesh_frag_dksh.h"
#include "mesh_vert_dksh.h"
#include "post_frag_dksh.h"
#include "post_vert_dksh.h"
#include "x360_frag_dksh.h"
#include "x360_vert_dksh.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <unordered_map>

namespace gh2::nx
{
    namespace
    {
        // Frames a GPU resource must outlive its last use by.
        constexpr uint64_t kRetireAfter = 3;
        using Clock = std::chrono::steady_clock;
        constexpr auto kEvictAfter = std::chrono::seconds(60);
        constexpr uint64_t kScanEvery = 8;
        constexpr uint32_t kFrameSlots = kRetireAfter + 1u;
        constexpr uint32_t kMinFrameData = 1024u; // vec4s
        constexpr uint32_t kLightingVec4s = 7u;
        constexpr uint32_t kEnvTexGenVec4s = 4u;
        constexpr uint32_t kFogVec4s = 2u;
        constexpr uint32_t kShadingVec4s = 22u;
        constexpr uint32_t kMinTransientBytes = 4u << 20;
        constexpr DkImageFormat kColorFormat = DkImageFormat_RGBA8_Unorm;
        // The x360 shading's colour target: the 360's lit colour runs 0 to 4.
        constexpr DkImageFormat kHdrFormat = DkImageFormat_RGBA16_Float;
        constexpr DkImageFormat kDepthFormat = DkImageFormat_ZF32_X24S8;
        constexpr DkImageFormat kShadowFormat = DkImageFormat_ZF32;
        constexpr uint32_t kNoId = UINT32_MAX;
        // What a uniform buffer is bound and pushed as: deko3d wants its whole
        // size a multiple of DK_UNIFORM_BUF_ALIGNMENT (256), more than the
        // blocks themselves take.
        constexpr uint32_t kUboBytes = DK_UNIFORM_BUF_ALIGNMENT;
        static_assert(sizeof(PushConstants) <= kUboBytes, "push block fits its buffer");

        // Where the rewritten shaders take their resources (dksh.cmake).
        constexpr uint32_t kFrameDataBinding = 8;   // set 1, binding 0
        constexpr uint32_t kVectorFontBinding = 9;  // set 1, binding 1
        constexpr uint32_t kMapsBinding = 16;       // set 2: normal, specular, glow, ramp, cube
        constexpr uint32_t kShadowMapBinding = 24;  // set 3

        // The GS's ALPHA_1 for each blend, as upstream's blendState.
        struct Blend
        {
            bool enable = true;
            DkBlendState state{};
        };
        Blend blendState(uint32_t blend, bool alphaWrite)
        {
            Blend out;
            DkBlendState &s = out.state;
            dkBlendStateDefaults(&s);
            s.colorBlendOp = DkBlendOp_Add;
            s.srcAlphaBlendFactor = DkBlendFactor_One;
            s.dstAlphaBlendFactor = alphaWrite ? DkBlendFactor_Zero : DkBlendFactor_One;
            s.alphaBlendOp = alphaWrite ? DkBlendOp_Add : DkBlendOp_Max;
            switch (blend)
            {
            case milo::mat::kBlendDest:
                s.srcColorBlendFactor = DkBlendFactor_Zero;
                s.dstColorBlendFactor = DkBlendFactor_One;
                s.srcAlphaBlendFactor = DkBlendFactor_Zero;
                s.dstAlphaBlendFactor = DkBlendFactor_One;
                s.alphaBlendOp = DkBlendOp_Add;
                break;
            case milo::mat::kBlendSrc:
                out.enable = false;
                break;
            case milo::mat::kBlendAdd:
                s.srcColorBlendFactor = DkBlendFactor_One;
                s.dstColorBlendFactor = DkBlendFactor_One;
                break;
            case milo::mat::kBlendSrcAlphaAdd:
                s.srcColorBlendFactor = DkBlendFactor_SrcAlpha;
                s.dstColorBlendFactor = DkBlendFactor_One;
                break;
            case milo::mat::kBlendSubtract:
                s.srcColorBlendFactor = DkBlendFactor_One;
                s.dstColorBlendFactor = DkBlendFactor_One;
                s.colorBlendOp = DkBlendOp_RevSub;
                break;
            default: // kBlendSrcAlpha
                s.srcColorBlendFactor = DkBlendFactor_SrcAlpha;
                s.dstColorBlendFactor = DkBlendFactor_InvSrcAlpha;
                break;
            }
            return out;
        }

        // The GS's ZTST and ZMSK, reversed depth, and the stencil bit that
        // stands for the frame buffer's alpha top bit, as upstream's
        // depthState.
        struct Depth
        {
            DkDepthStencilState state{};
            uint8_t reference = 0;
        };
        Depth depthState(uint32_t zMode, bool alphaWrite, bool destAlphaTest)
        {
            Depth out;
            DkDepthStencilState &s = out.state;
            dkDepthStencilStateDefaults(&s);
            s.stencilTestEnable = 1;
            s.stencilFrontFailOp = DkStencilOp_Keep;
            s.stencilFrontDepthFailOp = DkStencilOp_Keep;
            s.stencilFrontCompareOp = destAlphaTest ? DkCompareOp_Equal : DkCompareOp_Always;
            s.stencilFrontPassOp = alphaWrite      ? DkStencilOp_Zero
                                   : destAlphaTest ? DkStencilOp_Incr
                                                   : DkStencilOp_Replace;
            s.stencilBackFailOp = s.stencilFrontFailOp;
            s.stencilBackDepthFailOp = s.stencilFrontDepthFailOp;
            s.stencilBackCompareOp = s.stencilFrontCompareOp;
            s.stencilBackPassOp = s.stencilFrontPassOp;
            out.reference = destAlphaTest ? 0u : 1u;
            s.depthTestEnable = 1;
            s.depthWriteEnable = 0;
            switch (zMode)
            {
            case milo::mat::kZDisable:
                s.depthCompareOp = DkCompareOp_Always;
                break;
            case milo::mat::kZTransparent:
                s.depthCompareOp = DkCompareOp_Gequal;
                break;
            case milo::mat::kZForce:
                s.depthCompareOp = DkCompareOp_Always;
                s.depthWriteEnable = 1;
                break;
            case milo::mat::kZDecal:
                s.depthCompareOp = DkCompareOp_Gequal;
                s.depthWriteEnable = 1;
                break;
            default: // kZNormal
                s.depthCompareOp = DkCompareOp_Greater;
                s.depthWriteEnable = 1;
                break;
            }
            return out;
        }

        struct GpuMesh
        {
            std::shared_ptr<const MeshData> source;
            Allocation vertices;
            Allocation indices;
            uint32_t indexCount = 0;
            uint64_t lastUsed = 0;
            Clock::time_point lastSeen{};
            // Four floats a vert (buildTangents), made when a normal-mapped
            // x360 draw first takes the mesh.
            Allocation tangents;
        };

        struct TransientSlot
        {
            Allocation buffer;
            uint8_t *mapped = nullptr;
            uint32_t capacity = 0;
        };

        // Where a draw's geometry is bound from. Without a normal map the
        // tangent stream is never read, so the verts stand in for it.
        struct MeshBinding
        {
            DkGpuAddr vertices = 0;
            uint32_t vertexBytes = 0;
            DkGpuAddr indices = 0;
            uint32_t indexCount = 0;
            DkGpuAddr tangents = 0;
            uint32_t tangentBytes = 0;
            bool mapped = false; // a transient mesh's: some draw of it has a normal map
        };

        struct GpuTexture
        {
            std::shared_ptr<const TextureData> source;
            GpuImage image;
            uint32_t id = kNoId;
            DkResHandle handles[2]{}; // clamped, wrapped
            Allocation staging;
            uint64_t uploaded = 0;
            uint64_t lastUsed = 0;
            Clock::time_point lastSeen{};
        };

        struct TargetImage
        {
            GpuImage color;
            GpuImage depth;
            uint32_t id = kNoId;
            DkResHandle handles[2]{};
            uint32_t width = 0;
            uint32_t height = 0;
            uint32_t levels = 1;
            bool copied = false;
            DkImageFormat format = kColorFormat;
            uint64_t lastUsed = 0;
            Clock::time_point lastSeen{};
        };

        // An image the post stage draws into and samples.
        struct PostImage
        {
            GpuImage image;
            uint32_t id = kNoId;
            uint32_t width = 0;
            uint32_t height = 0;
            explicit operator bool() const { return static_cast<bool>(image); }
        };

        struct FrameDataSlot
        {
            Allocation buffer;
            Vec4 *mapped = nullptr;
            uint32_t capacity = 0; // vec4s
        };

        // What post.frag is given for one pass (upstream's PostPush).
        struct PostPush
        {
            float params[4];
            float focus[4];
            uint32_t mode;
            float sharpen;
            uint32_t pad[2];
            float reproject[16];
        };
        static_assert(sizeof(PostPush) == 112, "post.frag's block, std140");

        // Upstream's colorMode, writeLighting, writeEnvTexGen,
        // writeProjTexGen, writeSphereTexGen, shadedX360, fadedBlend,
        // writeShading, buildTangents and focusOf, unchanged.
        uint32_t colorMode(const DrawCall &draw)
        {
            if (!draw.material.useEnviron)
                return draw.material.prelit ? kColorVertex : kColorMaterial;
            if (draw.environment.kind == Environ::kPoint)
                return kColorPoint;
            return draw.environment.kind == Environ::kDirectional ? kColorDirectional : kColorAmbient;
        }

        void writeLighting(const DrawCall &draw, Vec4 *out)
        {
            const Environ &e = draw.environment;
            out[0] = {{e.ambient[0], e.ambient[1], e.ambient[2], 1.0f}};
            if (e.kind == Environ::kPoint)
            {
                out[1] = {{e.color[0][0], e.color[0][1], e.color[0][2], 0.0f}};
                out[2] = out[3] = out[6] = {{0.0f, 0.0f, 0.0f, 0.0f}};
                float rel[3];
                for (uint32_t c = 0; c < 3; ++c)
                    rel[c] = e.position[c] - draw.lightWorld[12 + c];
                Vec4 local{{0.0f, 0.0f, 0.0f, e.range != 0.0f ? -1.0f / e.range : 0.0f}};
                for (uint32_t row = 0; row < 3; ++row)
                    local.v[row] = draw.lightWorld[row * 4 + 0] * rel[0] + draw.lightWorld[row * 4 + 1] * rel[1] +
                                   draw.lightWorld[row * 4 + 2] * rel[2];
                out[4] = local;
                out[5] = {{0.0f, 0.0f, 0.0f, e.range * e.range}};
                return;
            }
            for (uint32_t i = 0; i < 3; ++i)
            {
                const bool present = i < e.lightCount;
                out[1 + i] = {{present ? e.color[i][0] : 0.0f, present ? e.color[i][1] : 0.0f,
                               present ? e.color[i][2] : 0.0f, 0.0f}};
                Vec4 direction{{0.0f, 0.0f, 0.0f, 0.0f}};
                if (present)
                    for (uint32_t row = 0; row < 3; ++row)
                        direction.v[row] = draw.lightWorld[row * 4 + 0] * e.toLight[i][0] +
                                           draw.lightWorld[row * 4 + 1] * e.toLight[i][1] +
                                           draw.lightWorld[row * 4 + 2] * e.toLight[i][2];
                out[4 + i] = direction;
            }
        }

        void writeEnvTexGen(const DrawCall &draw, const float eye[3], Vec4 *out)
        {
            const Matrix &w = draw.lightWorld;
            const float(&m)[3][3] = draw.material.envRows;
            for (uint32_t r = 0; r < 3; ++r)
            {
                out[r] = {{0.0f, 0.0f, 0.0f, 0.0f}};
                for (uint32_t c = 0; c < 3; ++c)
                    out[r].v[c] = w[r * 4 + 0] * m[0][c] + w[r * 4 + 1] * m[1][c] + w[r * 4 + 2] * m[2][c];
            }
            out[3] = {{0.0f, 0.0f, 0.0f, 0.0f}};
            for (uint32_t c = 0; c < 3; ++c)
                for (uint32_t k = 0; k < 3; ++k)
                    out[3].v[c] += (eye[k] - w[12 + k]) * m[k][c];
            const float length = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
            out[3].v[3] = length > 1e-6f ? 1.0f / length : 1.0f;
        }

        void writeProjTexGen(const DrawCall &draw, Vec4 *out)
        {
            const Matrix &w = draw.lightWorld;
            const float(&m)[4][3] = draw.material.projRows;
            for (uint32_t r = 0; r < 4; ++r)
            {
                out[r] = {{0.0f, 0.0f, 0.0f, 0.0f}};
                for (uint32_t c = 0; c < 3; ++c)
                    out[r].v[c] = w[r * 4 + 0] * m[0][c] + w[r * 4 + 1] * m[1][c] + w[r * 4 + 2] * m[2][c] +
                                  (r == 3 ? m[3][c] : 0.0f);
            }
        }

        void writeSphereTexGen(const DrawCall &draw, Vec4 *out)
        {
            const Matrix &w = draw.lightWorld;
            const float(&g)[4][3] = draw.material.sphereRows;
            for (uint32_t r = 0; r < 3; ++r)
            {
                out[r] = {{0.0f, 0.0f, 0.0f, 0.0f}};
                for (uint32_t c = 0; c < 3; ++c)
                    out[r].v[c] = w[r * 4 + 0] * g[0][c] + w[r * 4 + 1] * g[1][c] + w[r * 4 + 2] * g[2][c];
            }
            out[3] = {{g[3][0], g[3][1], g[3][2], 0.0f}};
        }

        bool shadedX360(const DrawCall &draw)
        {
            const Material &m = draw.material;
            const bool plainUv = m.texGen == milo::mat::kTexGenNone || m.texGen == milo::mat::kTexGenXfm ||
                                 m.texGen == milo::mat::kTexGenXfmOrigin ||
                                 m.texGen == milo::mat::kTexGenProjected || m.texGen == milo::mat::kTexGenEnviron;
            return m.shading && plainUv && !m.sphere && !m.spread && m.renderTarget == 0u;
        }

        uint32_t fadedBlend(const DrawCall &draw)
        {
            const Environ &under = draw.environment;
            const bool fades = under.fade && under.fadeEnd > under.fadeStart;
            return fades && draw.material.blend == milo::mat::kBlendSrc ? milo::mat::kBlendSrcAlpha
                                                                        : draw.material.blend;
        }

        void writeShading(const DrawCall &draw, const float eye[3], const Matrix *shadow, Vec4 *out)
        {
            for (uint32_t row = 0; row < 4; ++row)
                out[15 + row] = shadow ? Vec4{{(*shadow)[row * 4 + 0], (*shadow)[row * 4 + 1], (*shadow)[row * 4 + 2],
                                               (*shadow)[row * 4 + 3]}}
                                       : Vec4{{0.0f, 0.0f, 0.0f, 0.0f}};
            for (uint32_t row = 0; row < 4; ++row)
                out[row] = {{draw.world[row * 4 + 0], draw.world[row * 4 + 1], draw.world[row * 4 + 2],
                             draw.world[row * 4 + 3]}};
            out[4] = {{eye[0], eye[1], eye[2], 1.0f}};
            static const Environ kUnlit{Environ::kAmbient, {1.0f, 1.0f, 1.0f}};
            const Environ &e = draw.material.useEnviron ? draw.environment : kUnlit;
            out[5] = {{e.ambient[0], e.ambient[1], e.ambient[2], 1.0f}};
            const bool point = e.kind == Environ::kPoint;
            const uint32_t count = point ? e.pointCount : e.kind == Environ::kDirectional ? e.lightCount : 0u;
            out[6] = {{static_cast<float>(count), point ? 1.0f : 0.0f, 0.0f, 0.0f}};
            for (uint32_t i = 0; i < 3; ++i)
            {
                const bool present = i < count;
                if (point)
                {
                    const float range = e.pointRange[i];
                    out[7 + i] = {{e.pointPosition[i][0], e.pointPosition[i][1], e.pointPosition[i][2],
                                   range > 0.0f ? 1.0f / range : 0.0f}};
                    out[10 + i] = {{e.pointColor[i][0], e.pointColor[i][1], e.pointColor[i][2], 0.0f}};
                }
                else
                {
                    out[7 + i] = {{e.toLight[i][0], e.toLight[i][1], e.toLight[i][2], 0.0f}};
                    out[10 + i] = {{e.color[i][0], e.color[i][1], e.color[i][2], 0.0f}};
                }
                if (!present)
                    out[10 + i] = {{0.0f, 0.0f, 0.0f, 0.0f}};
            }
            const Shading &shading = *draw.material.shading;
            out[13] = {{shading.specularColor[0], shading.specularColor[1], shading.specularColor[2],
                        shading.specularColor[3]}};
            out[14] = {{shading.emissive, draw.material.intensify ? 2.0f : 1.0f, 0.0f, 0.0f}};
            const bool fog = e.fog && e.fogEnd > e.fogStart;
            out[19] = {{e.fogEnd, fog ? 1.0f / (e.fogEnd - e.fogStart) : 0.0f, fog ? 1.0f : 0.0f, 0.0f}};
            out[20] = {{e.fogColor[0], e.fogColor[1], e.fogColor[2], e.fogColor[3]}};
            const Environ &under = draw.environment;
            const uint32_t blend = fadedBlend(draw);
            const float way = !under.fade || under.fadeEnd <= under.fadeStart ? 0.0f
                              : blend == milo::mat::kBlendSrcAlpha            ? 1.0f
                              : blend == milo::mat::kBlendAdd || blend == milo::mat::kBlendSrcAlphaAdd ? 2.0f
                                                                                                       : 0.0f;
            out[21] = {{under.fadeEnd, way != 0.0f ? 1.0f / (under.fadeEnd - under.fadeStart) : 0.0f, way, 0.0f}};
        }

        std::vector<float> buildTangents(const MeshData &mesh)
        {
            const size_t count = mesh.verts.size();
            std::vector<std::array<double, 3>> sumT(count, {0.0, 0.0, 0.0});
            std::vector<std::array<double, 3>> sumB(count, {0.0, 0.0, 0.0});
            using V = std::array<double, 3>;
            const auto dotOf = [](const V &a, const V &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
            const auto unit = [&](const V &a)
            {
                const double length = std::max(std::sqrt(dotOf(a, a)), 1e-20);
                return V{a[0] / length, a[1] / length, a[2] / length};
            };
            const auto off = [&](const V &a, const V &n)
            {
                const double d = dotOf(a, n);
                return V{a[0] - n[0] * d, a[1] - n[1] * d, a[2] - n[2] * d};
            };
            std::vector<V> normals(count);
            for (size_t v = 0; v < count; ++v)
                normals[v] = unit({mesh.verts[v].normal[0], mesh.verts[v].normal[1], mesh.verts[v].normal[2]});
            for (size_t f = 0; f + 2u < mesh.indices.size(); f += 3u)
            {
                const uint16_t corner[3] = {mesh.indices[f], mesh.indices[f + 1u], mesh.indices[f + 2u]};
                if (corner[0] >= count || corner[1] >= count || corner[2] >= count)
                    continue;
                const Vertex &a = mesh.verts[corner[0]], &b = mesh.verts[corner[1]], &c = mesh.verts[corner[2]];
                V e1, e2;
                for (int i = 0; i < 3; ++i)
                {
                    e1[i] = static_cast<double>(b.pos[i]) - a.pos[i];
                    e2[i] = static_cast<double>(c.pos[i]) - a.pos[i];
                }
                const double d1u = static_cast<double>(b.uv[0]) - a.uv[0], d1v = static_cast<double>(b.uv[1]) - a.uv[1];
                const double d2u = static_cast<double>(c.uv[0]) - a.uv[0], d2v = static_cast<double>(c.uv[1]) - a.uv[1];
                const double det = d1u * d2v - d2u * d1v;
                const double r = std::abs(det) > 1e-20 ? 1.0 / det : 0.0;
                V t, bt;
                for (int i = 0; i < 3; ++i)
                {
                    t[i] = (e1[i] * d2v - e2[i] * d1v) * r;
                    bt[i] = (e2[i] * d1u - e1[i] * d2u) * r;
                }
                for (const uint16_t v : corner)
                {
                    const V projected = unit(off(t, normals[v]));
                    for (int i = 0; i < 3; ++i)
                    {
                        sumT[v][i] += projected[i];
                        sumB[v][i] += bt[i];
                    }
                }
            }
            std::vector<float> out(count * 4u);
            for (size_t v = 0; v < count; ++v)
            {
                const V &n = normals[v];
                const V t = unit(off(sumT[v], n));
                const V cross{n[1] * t[2] - n[2] * t[1], n[2] * t[0] - n[0] * t[2], n[0] * t[1] - n[1] * t[0]};
                for (int i = 0; i < 3; ++i)
                    out[v * 4u + i] = static_cast<float>(t[i]);
                out[v * 4u + 3u] = dotOf(cross, sumB[v]) < 0.0 ? -1.0f : 1.0f;
            }
            return out;
        }

        void focusOf(const Frame &frame, const Camera *world, float out[4])
        {
            if (!world || frame.depthOfField[3] <= 0.0f || frame.focusCamera != world->id || world->yFov == 0.0f)
                return;
            const double n = world->nearPlane, f = world->farPlane;
            const double k = (world->zRange[1] - world->zRange[0]) * 0.5;
            const double c0 = 1.0 - world->zRange[0] - k - k * (f + n) / (f - n);
            const double c1 = 2.0 * k * f * n / (f - n);
            const double range = f / (f - n), slope = n * f / (f - n);
            const double scale = frame.depthOfField[0], offset = frame.depthOfField[1];
            out[0] = static_cast<float>(-0.9 * slope * scale / c1);
            out[1] = static_cast<float>(scale * (0.1 + 0.9 * range + 0.9 * slope * c0 / c1) + offset);
            out[2] = frame.depthOfField[2];
            out[3] = frame.depthOfField[3];
        }

        DkImageView viewOf(const GpuImage &image, uint32_t level = 0, uint32_t levels = 0)
        {
            DkImageView view;
            dkImageViewDefaults(&view, &image.image);
            view.mipLevelOffset = static_cast<uint8_t>(level);
            view.mipLevelCount = static_cast<uint8_t>(levels);
            return view;
        }

        uint32_t mipSize(uint32_t size, uint32_t level) { return std::max(size >> level, 1u); }

        // Which shaders and vertex layout are bound.
        enum class Family
        {
            kNone,
            kMesh,   // mesh.vert and mesh.frag: the PS2's shading
            kX360,   // x360.vert and x360.frag, with the tangent stream
            kShadow, // mesh.vert alone, depth only
            kPost,   // post.vert and post.frag, no vertices
        };
    }

    struct SceneRenderer::State
    {
        Gpu *gpu = nullptr;
        DkShader meshVertex{}, meshFragment{}, x360Vertex{}, x360Fragment{}, postVertex{}, postFragment{};
        DkMemBlock code = nullptr;
        Allocation push;     // the uniform buffer the draws' push constants go into
        Allocation postPush; // and the post stage's

        std::unordered_map<const MeshData *, GpuMesh> meshes;
        std::unordered_map<const TextureData *, GpuTexture> textures;
        std::unordered_map<uint32_t, std::vector<TargetImage>> targets;
        // Targets remade at another size, kept until the GPU is surely past
        // their last use (kRetireAfter frames) and destroyed then.
        std::vector<TargetImage> retiredTargets;
        std::unordered_map<const MeshData *, std::shared_ptr<const MeshData>> trimmed;
        std::unordered_map<const MeshData *, MeshBinding> transientBindings;
        FrameDataSlot frameData[kFrameSlots];
        TransientSlot transientData[kFrameSlots];
        std::shared_ptr<const TextureData> white;
        std::shared_ptr<const TextureData> whiteCube;
        SceneStats stats;
        Clock::time_point frameAt{};

        // The main pass's depth, sampled by the post stage too.
        GpuImage depth;
        uint32_t depthId = kNoId;

        // The x360 shading: the main pass draws into `hdr`, which the post
        // stage and then the gamma ramp turn into the caller's target.
        bool x360 = false;
        GpuImage hdr;
        PostImage postSource, bloomFull, bloomHalf, bloomA, bloomB, focusA, focusB, focused;
        GpuImage shadowMaps[kMaxShadows];
        uint32_t shadowIds[kMaxShadows];
        uint32_t postWidth = 0, postHeight = 0;
        uint32_t hdrId = kNoId;

        // Vector fonts: the pack's glyphs, then the font tables.
        Allocation vectorBuffer;
        uint32_t *vectorMapped = nullptr;
        uint32_t vectorCapacity = 0;
        uint32_t vectorUsed = 0;
        std::vector<int32_t> vectorTables;
        static constexpr uint32_t kVectorTableWords = 1u << 18;

        // Textures uploaded this frame whose smaller levels are blitted.
        std::vector<GpuTexture *> pendingMips;
        uint32_t targetLevels = 4;

        // What is bound, so a draw sets only what changed.
        uint32_t boundState = UINT32_MAX;
        Family family = Family::kNone;
        // Where the frame's GPU timestamps go (setStamps): after the shadow
        // maps and target runs, before the post stage, after it.
        DkGpuAddr stamps = 0;
        void stamp(DkCmdBuf cmd, int which)
        {
            if (stamps)
                dkCmdBufReportCounter(cmd, DkCounter_Timestamp, stamps + static_cast<DkGpuAddr>(which) * 16u);
        }
        const FrameDataSlot *boundData = nullptr;

        bool loadShaders()
        {
            struct Code
            {
                const uint8_t *bytes;
                uint32_t size;
                DkShader *shader;
            };
            const Code codes[] = {
                {kMeshVertDksh, sizeof(kMeshVertDksh), &meshVertex},  {kMeshFragDksh, sizeof(kMeshFragDksh), &meshFragment},
                {kX360VertDksh, sizeof(kX360VertDksh), &x360Vertex},  {kX360FragDksh, sizeof(kX360FragDksh), &x360Fragment},
                {kPostVertDksh, sizeof(kPostVertDksh), &postVertex},  {kPostFragDksh, sizeof(kPostFragDksh), &postFragment},
            };
            uint32_t total = 0;
            for (const Code &c : codes)
                total += (c.size + DK_SHADER_CODE_ALIGNMENT - 1u) & ~(DK_SHADER_CODE_ALIGNMENT - 1u);
            const uint32_t bytes = (total + DK_MEMBLOCK_ALIGNMENT - 1u) & ~(DK_MEMBLOCK_ALIGNMENT - 1u);
            DkMemBlockMaker maker;
            dkMemBlockMakerDefaults(&maker, gpu->device, bytes);
            maker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code;
            code = dkMemBlockCreate(&maker);
            if (!code)
                return false;
            uint32_t at = 0;
            for (const Code &c : codes)
            {
                std::memcpy(static_cast<uint8_t *>(dkMemBlockGetCpuAddr(code)) + at, c.bytes, c.size);
                DkShaderMaker shaderMaker;
                dkShaderMakerDefaults(&shaderMaker, code, at);
                dkShaderInitialize(c.shader, &shaderMaker);
                if (!dkShaderIsValid(c.shader))
                {
                    std::cerr << "[scene] shader at " << at << " invalid" << std::endl;
                    return false;
                }
                at += (c.size + DK_SHADER_CODE_ALIGNMENT - 1u) & ~(DK_SHADER_CODE_ALIGNMENT - 1u);
            }
            return true;
        }

        bool create(Gpu &g)
        {
            gpu = &g;
            std::fill_n(shadowIds, kMaxShadows, kNoId);
            if (!loadShaders())
                return false;
            push = gpu->data.alloc(DK_UNIFORM_BUF_ALIGNMENT, DK_UNIFORM_BUF_ALIGNMENT);
            postPush = gpu->data.alloc(DK_UNIFORM_BUF_ALIGNMENT, DK_UNIFORM_BUF_ALIGNMENT);
            if (!push || !postPush)
                return false;
            for (FrameDataSlot &slot : frameData)
                if (!growFrameData(slot, kMinFrameData))
                    return false;
            if (!createVectorBuffer())
                return false;

            auto pixel = std::make_shared<TextureData>();
            pixel->width = 1;
            pixel->height = 1;
            pixel->rgba = {255, 255, 255, 255};
            white = std::move(pixel);
            auto faces = std::make_shared<TextureData>();
            faces->width = 1;
            faces->height = 1;
            faces->rgba.assign(6u * 4u, 255u);
            faces->cube = true;
            whiteCube = std::move(faces);
            return true;
        }

        void destroyPost()
        {
            for (PostImage *post : {&postSource, &bloomFull, &bloomHalf, &bloomA, &bloomB, &focusA, &focusB, &focused})
            {
                if (post->id != kNoId)
                    gpu->imageIds.give(post->id);
                destroyImage(*gpu, post->image);
                *post = PostImage{};
            }
            if (hdrId != kNoId)
                gpu->imageIds.give(hdrId);
            hdrId = kNoId;
            destroyImage(*gpu, hdr);
            postWidth = postHeight = 0;
        }

        void destroy()
        {
            for (auto &entry : meshes)
                destroyMesh(entry.second);
            meshes.clear();
            for (auto &entry : textures)
                destroyTexture(entry.second);
            textures.clear();
            for (auto &entry : targets)
                for (TargetImage &t : entry.second)
                    destroyTarget(t);
            targets.clear();
            for (TargetImage &t : retiredTargets)
                destroyTarget(t);
            retiredTargets.clear();
            for (FrameDataSlot &slot : frameData)
                gpu->data.free(slot.buffer);
            for (TransientSlot &slot : transientData)
                gpu->data.free(slot.buffer);
            gpu->data.free(vectorBuffer);
            gpu->data.free(push);
            gpu->data.free(postPush);
            destroyPost();
            for (uint32_t i = 0; i < kMaxShadows; ++i)
            {
                if (shadowIds[i] != kNoId)
                    gpu->imageIds.give(shadowIds[i]);
                shadowIds[i] = kNoId;
                destroyImage(*gpu, shadowMaps[i]);
            }
            if (depthId != kNoId)
                gpu->imageIds.give(depthId);
            depthId = kNoId;
            destroyImage(*gpu, depth);
            if (code)
                dkMemBlockDestroy(code);
            code = nullptr;
        }

        bool growFrameData(FrameDataSlot &slot, uint32_t count)
        {
            if (count <= slot.capacity)
                return true;
            uint32_t capacity = slot.capacity ? slot.capacity : kMinFrameData;
            while (capacity < count)
                capacity *= 2u;
            gpu->data.free(slot.buffer);
            slot = {};
            slot.buffer = gpu->data.alloc(capacity * static_cast<uint32_t>(sizeof(Vec4)), 256u);
            if (!slot.buffer)
                return false;
            slot.mapped = static_cast<Vec4 *>(slot.buffer.cpu());
            slot.capacity = capacity;
            boundData = nullptr;
            return true;
        }

        bool createVectorBuffer()
        {
            const std::vector<uint32_t> &glyphs = vector_fonts::glyphs();
            vectorCapacity = static_cast<uint32_t>(std::max<size_t>(glyphs.size(), 1u)) + kVectorTableWords;
            vectorBuffer = gpu->data.alloc(vectorCapacity * 4u, 256u);
            if (!vectorBuffer)
                return false;
            vectorMapped = static_cast<uint32_t *>(vectorBuffer.cpu());
            std::memcpy(vectorMapped, glyphs.data(), glyphs.size() * 4u);
            vectorUsed = std::max<uint32_t>(static_cast<uint32_t>(glyphs.size()), 1u);
            vectorTables.clear();
            return true;
        }

        void addVectorTables()
        {
            std::vector<std::vector<uint32_t>> fresh;
            vector_fonts::tablesSince(vectorTables.size(), fresh);
            for (const std::vector<uint32_t> &table : fresh)
            {
                const uint32_t words = static_cast<uint32_t>(table.size());
                if (vectorUsed + words > vectorCapacity)
                {
                    vectorTables.push_back(-1);
                    continue;
                }
                std::memcpy(vectorMapped + vectorUsed, table.data(), words * 4u);
                vectorTables.push_back(static_cast<int32_t>(vectorUsed));
                vectorUsed += words;
            }
        }

        // An image view into a descriptor, with a handle for each sampler
        // pair (clamped, wrapped).
        bool describe(const DkImageView &view, bool smooth, uint32_t &id, DkResHandle handles[2])
        {
            if (!gpu->describe(view, id))
                return false;
            handles[0] = dkMakeTextureHandle(id, smooth ? kSamplerClampSmooth : kSamplerClamp);
            handles[1] = dkMakeTextureHandle(id, smooth ? kSamplerWrapSmooth : kSamplerWrap);
            return true;
        }

        void destroyTexture(GpuTexture &texture)
        {
            if (texture.id != kNoId)
                gpu->imageIds.give(texture.id);
            destroyImage(*gpu, texture.image);
            gpu->data.free(texture.staging);
        }

        void destroyTarget(TargetImage &t)
        {
            if (t.id != kNoId)
                gpu->imageIds.give(t.id);
            destroyImage(*gpu, t.color);
            destroyImage(*gpu, t.depth);
            t = TargetImage{};
        }

        void destroyMesh(GpuMesh &mesh)
        {
            gpu->data.free(mesh.vertices);
            gpu->data.free(mesh.indices);
            gpu->data.free(mesh.tangents);
        }

        // The texture's GPU copy, its upload recorded through `cmd` the first
        // time. Called before any draw of the frame. A cube map takes its
        // stored levels alone, its six faces each a layer.
        GpuTexture *gpuTexture(DkCmdBuf cmd, const std::shared_ptr<const TextureData> &data, uint64_t serial)
        {
            auto found = textures.find(data.get());
            if (found != textures.end())
            {
                found->second.lastUsed = serial;
                found->second.lastSeen = frameAt;
                return &found->second;
            }
            const uint32_t layers = data->cube ? 6u : 1u;
            if (data->width == 0 || data->height == 0 ||
                data->rgba.size() < static_cast<size_t>(data->width) * data->height * 4u * layers)
                return nullptr;

            GpuTexture gpuTex;
            gpuTex.source = data;
            gpuTex.uploaded = serial;
            gpuTex.lastUsed = serial;
            gpuTex.lastSeen = frameAt;
            const uint32_t stored = 1u + static_cast<uint32_t>(data->mips.size());
            uint32_t levels = stored;
            if (settings::get(settings::kMipmaps) && !data->text && !data->cube)
                while ((std::max(data->width, data->height) >> (levels - 1u)) > 1u)
                    ++levels;
            size_t staged = data->rgba.size();
            for (const std::vector<uint8_t> &mip : data->mips)
                staged += mip.size();
            gpuTex.staging = gpu->data.alloc(static_cast<uint32_t>(staged), 256u);
            if (!gpuTex.staging)
                return nullptr;
            const bool made = data->cube ? createImage(*gpu, gpuTex.image, kColorFormat, data->width, data->height,
                                                       levels, 0, 6, DkImageType_Cubemap)
                                         : createImage(*gpu, gpuTex.image, kColorFormat, data->width, data->height,
                                                       levels, DkImageFlags_Usage2DEngine);
            if (!made)
            {
                gpu->data.free(gpuTex.staging);
                return nullptr;
            }
            if (!describe(viewOf(gpuTex.image), data->smooth, gpuTex.id, gpuTex.handles))
            {
                destroyImage(*gpu, gpuTex.image);
                gpu->data.free(gpuTex.staging);
                return nullptr;
            }
            ++stats.texturesCreated;
            stats.uploadBytes += staged;

            uint8_t *out = static_cast<uint8_t *>(gpuTex.staging.cpu());
            uint32_t offset = 0;
            for (uint32_t level = 0; level < stored; ++level)
            {
                const std::vector<uint8_t> &bytes = level == 0 ? data->rgba : data->mips[level - 1u];
                const uint32_t w = mipSize(data->width, level), h = mipSize(data->height, level);
                const uint32_t face = w * h * 4u;
                std::memcpy(out + offset, bytes.data(), std::min<size_t>(bytes.size(), static_cast<size_t>(face) * layers));
                const DkImageView view = viewOf(gpuTex.image, level, 1);
                for (uint32_t layer = 0; layer < layers; ++layer)
                {
                    const DkCopyBuf src{gpuTex.staging.gpu() + offset + layer * face, 0, 0};
                    const DkImageRect rect{0, 0, layer, w, h, 1};
                    dkCmdBufCopyBufferToImage(cmd, &src, &view, &rect, 0);
                }
                offset += static_cast<uint32_t>(bytes.size());
            }
            GpuTexture *inserted = &textures.emplace(data.get(), std::move(gpuTex)).first->second;
            if (levels > stored)
                pendingMips.push_back(inserted);
            return inserted;
        }

        // The smaller levels of this frame's new textures, each from the one
        // above, after their uploads: level by level, a barrier between.
        void fillPendingMips(DkCmdBuf cmd)
        {
            if (pendingMips.empty())
                return;
            uint32_t most = 0;
            for (GpuTexture *t : pendingMips)
                most = std::max(most, t->image.levels);
            for (uint32_t level = 1; level < most; ++level)
            {
                dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
                for (GpuTexture *t : pendingMips)
                {
                    const uint32_t stored = 1u + static_cast<uint32_t>(t->source->mips.size());
                    if (level < stored || level >= t->image.levels)
                        continue;
                    blitLevel(cmd, t->image, level);
                }
            }
            pendingMips.clear();
        }

        void blitLevel(DkCmdBuf cmd, const GpuImage &image, uint32_t level)
        {
            const DkImageView src = viewOf(image, level - 1u, 1);
            const DkImageView dst = viewOf(image, level, 1);
            const DkImageRect from{0, 0, 0, mipSize(image.width, level - 1u), mipSize(image.height, level - 1u), 1};
            const DkImageRect to{0, 0, 0, mipSize(image.width, level), mipSize(image.height, level), 1};
            dkCmdBufBlitImage(cmd, &src, &from, &dst, &to, DkBlitFlag_FilterLinear, 0);
        }

        void fillTargetLevels(DkCmdBuf cmd, const TargetImage &t)
        {
            for (uint32_t level = 1; level < t.levels; ++level)
            {
                dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
                blitLevel(cmd, t.color, level);
            }
        }

        // The image for a target's generation, made or remade at its size,
        // in the main pass's colour format.
        TargetImage *targetImage(uint32_t tex, uint32_t generation, uint32_t w, uint32_t h, bool copied)
        {
            std::vector<TargetImage> &images = targets[tex];
            if (images.size() <= generation)
                images.resize(generation + 1u);
            TargetImage &t = images[generation];
            const DkImageFormat format = x360 ? kHdrFormat : kColorFormat;
            uint32_t levels = 1;
            if (!copied && settings::get(settings::kMipmaps))
                while (levels < targetLevels && (std::min(w, h) >> levels) != 0u)
                    ++levels;
            if (t.color && t.width == w && t.height == h && t.copied == copied && t.levels == levels &&
                t.format == format)
                return &t;
            // The old image goes to retiredTargets rather than waiting here
            // for the GPU to go idle: that wait took some 19 ms a frame when a
            // target changed size frame after frame mid-song, four or five
            // 50 ms frames in a row (build/bench, 2026-12-11).
            if (t.color)
            {
                retiredTargets.push_back(t);
                t = TargetImage{};
            }
            t.copied = copied;
            t.levels = levels;
            t.format = format;
            if (!createImage(*gpu, t.color, format, w, h, levels,
                             DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine))
            {
                destroyTarget(t);
                return nullptr;
            }
            if (!copied && !createImage(*gpu, t.depth, kDepthFormat, w, h, 1,
                                        DkImageFlags_UsageRender | DkImageFlags_HwCompression))
            {
                destroyTarget(t);
                return nullptr;
            }
            DkImageView view = viewOf(t.color);
            // The GS's copy carries the frame buffer's alpha, which every
            // material but the highway's sets: a copy reads as opaque.
            if (copied)
                view.swizzle[3] = DkImageSwizzle_One;
            if (!describe(view, false, t.id, t.handles))
            {
                destroyTarget(t);
                return nullptr;
            }
            t.width = w;
            t.height = h;
            return &t;
        }

        // Fills a copied image from the main pass's picture, its first pixel
        // from x and y. What falls outside the picture is black.
        void copyFromTarget(DkCmdBuf cmd, const DkImage &picture, uint32_t width, uint32_t height,
                            const TargetImage &to, int32_t x, int32_t y)
        {
            const int32_t x0 = std::max(x, 0);
            const int32_t y0 = std::max(y, 0);
            const int32_t x1 = std::min(x + static_cast<int32_t>(to.width), static_cast<int32_t>(width));
            const int32_t y1 = std::min(y + static_cast<int32_t>(to.height), static_cast<int32_t>(height));
            const bool any = x1 > x0 && y1 > y0;
            const DkImageView dst = viewOf(to.color, 0, 1);
            if (!any || static_cast<uint32_t>(x1 - x0) != to.width || static_cast<uint32_t>(y1 - y0) != to.height)
            {
                dkCmdBufBindRenderTarget(cmd, &dst, nullptr);
                const DkScissor all{0, 0, to.width, to.height};
                dkCmdBufSetScissors(cmd, 0, &all, 1);
                dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 0.0f);
                dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
            }
            if (any)
            {
                DkImageView src;
                dkImageViewDefaults(&src, &picture);
                const DkImageRect from{static_cast<uint32_t>(x0), static_cast<uint32_t>(y0), 0,
                                       static_cast<uint32_t>(x1 - x0), static_cast<uint32_t>(y1 - y0), 1};
                const DkImageRect into{static_cast<uint32_t>(x0 - x), static_cast<uint32_t>(y0 - y), 0,
                                       static_cast<uint32_t>(x1 - x0), static_cast<uint32_t>(y1 - y0), 1};
                dkCmdBufCopyImage(cmd, &src, &from, &dst, &into, 0);
            }
        }

        bool ensureDepth(uint32_t w, uint32_t h)
        {
            if (depth && depth.width == w && depth.height == h)
                return true;
            if (depth)
            {
                dkQueueWaitIdle(gpu->queue);
                if (depthId != kNoId)
                    gpu->imageIds.give(depthId);
                depthId = kNoId;
                destroyImage(*gpu, depth);
            }
            if (!createImage(*gpu, depth, kDepthFormat, w, h, 1, DkImageFlags_UsageRender | DkImageFlags_HwCompression))
                return false;
            // Depth of field reads the depth alone.
            DkImageView view = viewOf(depth);
            view.dsSource = DkDsSource_Depth;
            return gpu->describe(view, depthId);
        }

        bool createPostImage(PostImage &out, DkImageFormat format, uint32_t w, uint32_t h)
        {
            out.width = std::max(w, 1u);
            out.height = std::max(h, 1u);
            const uint32_t flags = DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine;
            if (!createImage(*gpu, out.image, format, out.width, out.height, 1, flags))
                return false;
            return gpu->describe(viewOf(out.image), out.id);
        }

        // The x360 shading's images at the picture's size: the frame it
        // draws into, the post stage's, and the shadow maps.
        bool ensureX360(uint32_t w, uint32_t h)
        {
            if (!shadowMaps[0])
                for (uint32_t i = 0; i < kMaxShadows; ++i)
                {
                    if (!createImage(*gpu, shadowMaps[i], kShadowFormat, kShadowSize, kShadowSize, 1,
                                     DkImageFlags_UsageRender))
                        return false;
                    DkImageView view = viewOf(shadowMaps[i]);
                    view.dsSource = DkDsSource_Depth;
                    if (!gpu->describe(view, shadowIds[i]))
                        return false;
                }
            if (hdr && postWidth == w && postHeight == h)
                return true;
            if (hdr)
                dkQueueWaitIdle(gpu->queue);
            destroyPost();
            if (!createImage(*gpu, hdr, kHdrFormat, w, h, 1, DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine) ||
                !gpu->describe(viewOf(hdr), hdrId))
                return false;
            // The bloom at the 360's sizes over its 1280x720: extracted at
            // full size, then halved twice.
            const bool ok = createPostImage(postSource, kHdrFormat, w, h) && createPostImage(focused, kHdrFormat, w, h) &&
                            createPostImage(bloomFull, kColorFormat, w, h) &&
                            createPostImage(bloomHalf, kColorFormat, w / 2u, h / 2u) &&
                            createPostImage(bloomA, kColorFormat, w / 4u, h / 4u) &&
                            createPostImage(bloomB, kColorFormat, w / 4u, h / 4u) &&
                            createPostImage(focusA, kColorFormat, w / 2u, h * 4u / 9u) &&
                            createPostImage(focusB, kColorFormat, w / 2u, h * 4u / 9u);
            if (!ok)
                return false;
            postWidth = w;
            postHeight = h;
            return true;
        }

        // Every transient mesh of the frame into this slot's ring, before any
        // draw binds it; with tangents for one a normal-mapped x360 draw
        // takes.
        bool streamTransients(const Frame &frame, const std::vector<char> &x360Draws,
                              const std::vector<PushConstants> &pushes, uint64_t serial)
        {
            transientBindings.clear();
            uint64_t bytes = 0;
            for (size_t i = 0; i < frame.draws.size(); ++i)
            {
                const MeshData *mesh = frame.draws[i].mesh.get();
                if (!mesh || !mesh->transient || mesh->verts.empty() || mesh->indices.empty())
                    continue;
                const auto added = transientBindings.try_emplace(mesh);
                if (added.second)
                    bytes += mesh->verts.size() * sizeof(Vertex) + mesh->indices.size() * sizeof(uint16_t) + 64u;
                if (x360Draws[i] && (pushes[i].flags & kFlagNormalMap) != 0u && !added.first->second.mapped)
                {
                    added.first->second.mapped = true;
                    bytes += mesh->verts.size() * 4u * sizeof(float) + 16u;
                }
            }
            if (bytes == 0u)
                return true;
            TransientSlot &slot = transientData[serial % kFrameSlots];
            if (bytes > slot.capacity)
            {
                gpu->data.free(slot.buffer);
                slot = {};
                const uint32_t capacity = static_cast<uint32_t>(std::max<uint64_t>(kMinTransientBytes, bytes * 2u));
                slot.buffer = gpu->data.alloc(capacity, 256u);
                if (!slot.buffer)
                    return false;
                slot.mapped = static_cast<uint8_t *>(slot.buffer.cpu());
                slot.capacity = capacity;
            }
            uint32_t at = 0;
            const auto put = [&](const void *data, uint32_t size, uint32_t multiple)
            {
                at = (at + multiple - 1u) / multiple * multiple;
                std::memcpy(slot.mapped + at, data, size);
                at += size;
                return at - size;
            };
            for (auto &entry : transientBindings)
            {
                const MeshData &mesh = *entry.first;
                MeshBinding &binding = entry.second;
                const uint32_t vertexBytes = static_cast<uint32_t>(mesh.verts.size() * sizeof(Vertex));
                binding.vertices = slot.buffer.gpu() + put(mesh.verts.data(), vertexBytes, sizeof(Vertex));
                binding.vertexBytes = vertexBytes;
                binding.indices = slot.buffer.gpu() +
                                  put(mesh.indices.data(), static_cast<uint32_t>(mesh.indices.size() * 2u), 4u);
                binding.indexCount = static_cast<uint32_t>(mesh.indices.size());
                binding.tangents = binding.vertices;
                binding.tangentBytes = vertexBytes;
                if (binding.mapped)
                {
                    const std::vector<float> built = buildTangents(mesh);
                    const uint32_t tangentBytes = static_cast<uint32_t>(built.size() * sizeof(float));
                    binding.tangents = slot.buffer.gpu() + put(built.data(), tangentBytes, 16u);
                    binding.tangentBytes = tangentBytes;
                }
            }
            return true;
        }

        // Where `mesh` is bound from; `mapped`: the draw reads tangents.
        MeshBinding bindingOf(const std::shared_ptr<const MeshData> &mesh, bool mapped, uint64_t serial)
        {
            if (mesh->transient)
            {
                const auto found = transientBindings.find(mesh.get());
                return found != transientBindings.end() ? found->second : MeshBinding{};
            }
            GpuMesh *gpuMeshOf = gpuMesh(mesh, serial);
            if (!gpuMeshOf)
                return {};
            MeshBinding binding{gpuMeshOf->vertices.gpu(), gpuMeshOf->vertices.size, gpuMeshOf->indices.gpu(),
                                gpuMeshOf->indexCount, gpuMeshOf->vertices.gpu(), gpuMeshOf->vertices.size};
            if (mapped)
            {
                if (!gpuMeshOf->tangents)
                {
                    const std::vector<float> built = buildTangents(*gpuMeshOf->source);
                    const uint32_t bytes = static_cast<uint32_t>(built.size() * sizeof(float));
                    gpuMeshOf->tangents = gpu->data.alloc(bytes, 64u);
                    if (!gpuMeshOf->tangents)
                        return {};
                    std::memcpy(gpuMeshOf->tangents.cpu(), built.data(), bytes);
                    gpuMeshOf->tangents.size = bytes;
                }
                binding.tangents = gpuMeshOf->tangents.gpu();
                binding.tangentBytes = gpuMeshOf->tangents.size;
            }
            return binding;
        }

        GpuMesh *gpuMesh(const std::shared_ptr<const MeshData> &mesh, uint64_t serial)
        {
            auto found = meshes.find(mesh.get());
            if (found == meshes.end())
            {
                if (mesh->verts.empty() || mesh->indices.empty())
                    return nullptr;
                GpuMesh made;
                made.source = mesh;
                const uint32_t vertexBytes = static_cast<uint32_t>(mesh->verts.size() * sizeof(Vertex));
                const uint32_t indexBytes = static_cast<uint32_t>(mesh->indices.size() * sizeof(uint16_t));
                made.vertices = gpu->data.alloc(vertexBytes, 64u);
                made.indices = gpu->data.alloc(indexBytes, 64u);
                if (!made.vertices || !made.indices)
                {
                    destroyMesh(made);
                    return nullptr;
                }
                std::memcpy(made.vertices.cpu(), mesh->verts.data(), vertexBytes);
                std::memcpy(made.indices.cpu(), mesh->indices.data(), indexBytes);
                made.vertices.size = vertexBytes;
                made.indexCount = static_cast<uint32_t>(mesh->indices.size());
                ++stats.meshesCreated;
                stats.uploadBytes += vertexBytes + indexBytes;
                found = meshes.emplace(mesh.get(), std::move(made)).first;
            }
            found->second.lastUsed = serial;
            found->second.lastSeen = frameAt;
            return &found->second;
        }

        // Upstream's inWindow, unchanged.
        std::shared_ptr<const MeshData> inWindow(const DrawCall &draw, const float *mvp, const Frame &frame)
        {
            const MeshData &in = *draw.mesh;
            const float xMax = 4096.0f / static_cast<float>(std::max(frame.width, 1u));
            const float yMax = 4096.0f / static_cast<float>(std::max(frame.height, 1u));
            std::vector<bool> out(in.verts.size());
            bool any = false;
            for (size_t v = 0; v < in.verts.size(); ++v)
            {
                const Vertex &vert = in.verts[v];
                float at[4] = {vert.pos[0], vert.pos[1], vert.pos[2], 1.0f};
                if (draw.skinned)
                {
                    std::fill(at, at + 4, 0.0f);
                    for (size_t b = 0; b < 4u; ++b)
                        for (size_t c = 0; c < 4u; ++c)
                            at[c] += vert.color[b] * (draw.bones[b][c] * vert.pos[0] + draw.bones[b][4 + c] * vert.pos[1] +
                                                      draw.bones[b][8 + c] * vert.pos[2] + draw.bones[b][12 + c]);
                }
                float clip[4];
                for (size_t c = 0; c < 4u; ++c)
                    clip[c] = mvp[c] * at[0] + mvp[4 + c] * at[1] + mvp[8 + c] * at[2] + mvp[12 + c] * at[3];
                out[v] = clip[3] <= 0.0f || std::fabs(clip[0]) > clip[3] * xMax || std::fabs(clip[1]) > clip[3] * yMax;
                any = any || out[v];
            }
            if (!any)
                return draw.mesh;
            if (!draw.skinned)
                return nullptr;
            std::vector<uint16_t> kept;
            for (size_t t = 0; t + 2u < in.indices.size(); t += 3u)
                if (!out[in.indices[t]] && !out[in.indices[t + 1u]] && !out[in.indices[t + 2u]])
                    kept.insert(kept.end(), in.indices.begin() + static_cast<std::ptrdiff_t>(t),
                                in.indices.begin() + static_cast<std::ptrdiff_t>(t + 3u));
            std::shared_ptr<const MeshData> &last = trimmed[draw.mesh.get()];
            if (!last || last->indices != kept)
                last = std::make_shared<const MeshData>(MeshData{in.verts, std::move(kept)});
            return last;
        }

        // The frame data, the vector fonts and the push constants' buffer,
        // bound once a frame: bound state outlives a render target.
        void bindFrame(DkCmdBuf cmd, const FrameDataSlot &data)
        {
            for (DkStage stage : {DkStage_Vertex, DkStage_Fragment})
            {
                dkCmdBufBindStorageBuffer(cmd, stage, kFrameDataBinding, data.buffer.gpu(), data.buffer.size);
                dkCmdBufBindUniformBuffer(cmd, stage, 0, push.gpu(), kUboBytes);
            }
            dkCmdBufBindStorageBuffer(cmd, DkStage_Fragment, kVectorFontBinding, vectorBuffer.gpu(), vectorBuffer.size);
            DkColorWriteState colorWrite;
            dkColorWriteStateDefaults(&colorWrite);
            dkCmdBufBindColorWriteState(cmd, &colorWrite);
            dkCmdBufSetDepthBias(cmd, 16.0f, 0.0f, 1.0f);
            boundState = UINT32_MAX;
            family = Family::kNone;
            boundData = &data;
        }

        // The shaders and vertex layout of a family of draws.
        void bindFamily(DkCmdBuf cmd, Family want)
        {
            if (family == want)
                return;
            const bool fromPost = family == Family::kPost;
            family = want;
            boundState = UINT32_MAX;
            if (want == Family::kPost)
            {
                const DkShader *shaders[] = {&postVertex, &postFragment};
                dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
                dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
                dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
                dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, postPush.gpu(), kUboBytes);
                DkColorState color;
                dkColorStateDefaults(&color);
                dkCmdBufBindColorState(cmd, &color);
                DkDepthStencilState depthState;
                dkDepthStencilStateDefaults(&depthState);
                depthState.depthTestEnable = 0;
                depthState.depthWriteEnable = 0;
                depthState.stencilTestEnable = 0;
                dkCmdBufBindDepthStencilState(cmd, &depthState);
                DkRasterizerState raster;
                dkRasterizerStateDefaults(&raster);
                raster.cullMode = DkFace_None;
                dkCmdBufBindRasterizerState(cmd, &raster);
                return;
            }
            if (fromPost)
                dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, push.gpu(), kUboBytes);
            if (want == Family::kX360)
            {
                const DkShader *shaders[] = {&x360Vertex, &x360Fragment};
                dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
            }
            else if (want == Family::kShadow)
            {
                const DkShader *shaders[] = {&meshVertex};
                dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 1);
            }
            else
            {
                const DkShader *shaders[] = {&meshVertex, &meshFragment};
                dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
            }
            const DkVtxAttribState attribs[] = {
                {0, 0, offsetof(Vertex, pos), DkVtxAttribSize_3x32, DkVtxAttribType_Float, 0},
                {0, 0, offsetof(Vertex, color), DkVtxAttribSize_4x32, DkVtxAttribType_Float, 0},
                {0, 0, offsetof(Vertex, uv), DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0},
                {0, 0, offsetof(Vertex, normal), DkVtxAttribSize_3x32, DkVtxAttribType_Float, 0},
                {1, 0, 0, DkVtxAttribSize_4x32, DkVtxAttribType_Float, 0},
            };
            const bool tangents = want == Family::kX360;
            dkCmdBufBindVtxAttribState(cmd, attribs, tangents ? 5u : 4u);
            const DkVtxBufferState buffers[] = {{sizeof(Vertex), 0}, {4u * sizeof(float), 0}};
            dkCmdBufBindVtxBufferState(cmd, buffers, tangents ? 2u : 1u);
            if (want == Family::kShadow)
            {
                // Depth alone, nearer larger, as upstream's shadow pipeline.
                DkDepthStencilState depthState;
                dkDepthStencilStateDefaults(&depthState);
                depthState.depthTestEnable = 1;
                depthState.depthWriteEnable = 1;
                depthState.depthCompareOp = DkCompareOp_Greater;
                depthState.stencilTestEnable = 0;
                dkCmdBufBindDepthStencilState(cmd, &depthState);
                DkRasterizerState raster;
                dkRasterizerStateDefaults(&raster);
                raster.cullMode = DkFace_None;
                dkCmdBufBindRasterizerState(cmd, &raster);
            }
        }

        // A draw's blend, depth and stencil, as upstream's pipeline() makes
        // them, set when they change.
        void bindState(DkCmdBuf cmd, uint32_t blend, uint32_t zMode, bool alphaWrite, bool destAlphaTest)
        {
            const uint32_t key = ((blend * milo::mat::kZModeCount + zMode) * 2u + (alphaWrite ? 1u : 0u)) * 2u +
                                 (destAlphaTest ? 1u : 0u);
            if (key == boundState)
                return;
            boundState = key;
            const Blend b = blendState(blend, alphaWrite);
            DkColorState color;
            dkColorStateDefaults(&color);
            dkColorStateSetBlendEnable(&color, 0, b.enable);
            dkCmdBufBindColorState(cmd, &color);
            if (b.enable)
                dkCmdBufBindBlendStates(cmd, 0, &b.state, 1);
            const Depth d = depthState(zMode, alphaWrite, destAlphaTest);
            dkCmdBufBindDepthStencilState(cmd, &d.state);
            dkCmdBufSetStencil(cmd, DkFace_FrontAndBack, 1u, d.reference, 1u);
            DkRasterizerState raster;
            dkRasterizerStateDefaults(&raster);
            raster.cullMode = DkFace_None;
            raster.frontFace = DkFrontFace_CCW;
            // A Mat that passes at the depth already there is drawn a little
            // nearer (upstream's pipeline()).
            raster.depthBiasEnableMask =
                zMode == milo::mat::kZTransparent || zMode == milo::mat::kZDecal ? DkPolygonFlag_All : 0u;
            dkCmdBufBindRasterizerState(cmd, &raster);
        }

        DkResHandle handle(uint32_t id, SamplerId sampler) const { return dkMakeTextureHandle(id, sampler); }

        // One full-target pass of post.frag into `into`, reading `sources`
        // (source, bloom, luminance map, low picture, depth: image ids,
        // kNoId for blank).
        void postDraw(DkCmdBuf cmd, const GpuImage &into, const uint32_t (&sources)[5], uint32_t blank,
                      const PostPush &pushData)
        {
            bindFamily(cmd, Family::kPost);
            const DkImageView view = viewOf(into);
            dkCmdBufBindRenderTarget(cmd, &view, nullptr);
            postFill(cmd, into.width, into.height, sources, blank, pushData);
            dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
        }

        // post.frag over the whole of what is bound.
        void postFill(DkCmdBuf cmd, uint32_t w, uint32_t h, const uint32_t (&sources)[5], uint32_t blank,
                      const PostPush &pushData)
        {
            bindFamily(cmd, Family::kPost);
            const DkViewport viewport{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
            const DkScissor scissor{0, 0, w, h};
            dkCmdBufSetViewports(cmd, 0, &viewport, 1);
            dkCmdBufSetScissors(cmd, 0, &scissor, 1);
            DkResHandle handles[5];
            for (uint32_t i = 0; i < 5u; ++i)
                handles[i] = handle(sources[i] != kNoId ? sources[i] : blank, kSamplerClamp);
            dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, handles, 5);
            dkCmdBufPushConstants(cmd, postPush.gpu(), kUboBytes, 0, sizeof(PostPush), &pushData);
            dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
        }

        // The 360's post stage over the world drawn so far in `hdr`: depth
        // of field's low picture and its blurs where the frame has any,
        // bloom taken from it at full size, halved twice and blurred, then
        // the mix. All but the last draw, whose push is left in `last` and
        // whose sources in `lastSources` for the main pass to draw over the
        // picture. (Upstream's runPost, without multisampling or temporal_aa.)
        void runPost(DkCmdBuf cmd, const Frame &frame, const Camera *world, uint32_t blank, uint32_t luminance,
                     PostPush &last, uint32_t (&lastSources)[5])
        {
            dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
            {
                const DkImageView src = viewOf(hdr);
                const DkImageView dst = viewOf(postSource.image);
                const DkImageRect rect{0, 0, 0, hdr.width, hdr.height, 1};
                dkCmdBufCopyImage(cmd, &src, &rect, &dst, &rect, 0);
            }
            dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image);
            uint32_t scene = postSource.id;
            const auto texel = [](const PostImage &image)
            {
                PostPush p{};
                p.params[0] = 1.0f / static_cast<float>(image.width);
                p.params[1] = 1.0f / static_cast<float>(image.height);
                p.mode = 1u;
                return p;
            };
            const auto pushOf = [](float x, float y, uint32_t mode)
            {
                PostPush p{};
                p.params[0] = x;
                p.params[1] = y;
                p.mode = mode;
                return p;
            };
            const float width = static_cast<float>(hdr.width), height = static_cast<float>(hdr.height);
            // Depth of field's low picture, blurred across then down by taps
            // set in the 360's 640x320 texels, whatever the size here.
            PostPush collapse = texel(postSource);
            collapse.mode = 5u;
            postDraw(cmd, focusA.image, {scene, kNoId, kNoId, kNoId, kNoId}, blank, collapse);
            const float focusDown = 1.0f / 320.0f;
            const float focusAcross = 16.0f / (9.0f * 640.0f) * height / width;
            postDraw(cmd, focusB.image, {focusA.id, kNoId, kNoId, kNoId, kNoId}, blank, pushOf(focusAcross, 0.0f, 6u));
            postDraw(cmd, focusA.image, {focusB.id, kNoId, kNoId, kNoId, kNoId}, blank, pushOf(0.0f, focusDown, 6u));

            postDraw(cmd, bloomFull.image, {scene, kNoId, kNoId, kNoId, kNoId}, blank, pushOf(0.0f, 0.0f, 0u));
            postDraw(cmd, bloomHalf.image, {bloomFull.id, kNoId, kNoId, kNoId, kNoId}, blank, texel(bloomFull));
            postDraw(cmd, bloomA.image, {bloomHalf.id, kNoId, kNoId, kNoId, kNoId}, blank, texel(bloomHalf));
            const float down = 1.0f / 180.0f;
            const float across = down * height / width;
            postDraw(cmd, bloomB.image, {bloomA.id, kNoId, kNoId, kNoId, kNoId}, blank, pushOf(0.0f, down, 2u));
            postDraw(cmd, bloomA.image, {bloomB.id, kNoId, kNoId, kNoId, kNoId}, blank, pushOf(across, 0.0f, 2u));
            // gBloomIntensity as a Xenia frame of battle had it.
            last = PostPush{};
            last.params[2] = 1.0f;
            last.params[3] = luminance != kNoId ? 1.0f : 0.0f;
            last.mode = 3u;
            PostPush mix{};
            mix.mode = 3u;
            focusOf(frame, world, mix.focus);
            if (mix.focus[3] > 0.0f)
            {
                // Depth of field's mix ahead of the last draw.
                postDraw(cmd, focused.image, {scene, kNoId, kNoId, focusA.id, depthId}, blank, mix);
                scene = focused.id;
            }
            lastSources[0] = scene;
            lastSources[1] = bloomA.id;
            lastSources[2] = luminance;
            lastSources[3] = kNoId;
            lastSources[4] = kNoId;
        }

        template <typename Item>
        bool spent(const Item &item, bool crowded, uint64_t serial) const
        {
            if (item.lastUsed + kRetireAfter >= serial)
                return false;
            return crowded || item.lastSeen + kEvictAfter < frameAt || item.source.use_count() == 1;
        }

        void retire(uint64_t serial)
        {
            for (auto it = retiredTargets.begin(); it != retiredTargets.end();)
                if (it->lastUsed + kRetireAfter < serial)
                {
                    destroyTarget(*it);
                    it = retiredTargets.erase(it);
                }
                else
                    ++it;
            if (serial % kScanEvery != 0u)
                return;
            const bool crowded = gpu->imageIds.left() < Gpu::kImageDescriptors / 4u;
            for (auto it = meshes.begin(); it != meshes.end();)
            {
                if (spent(it->second, crowded, serial))
                {
                    destroyMesh(it->second);
                    it = meshes.erase(it);
                    ++stats.evicted;
                }
                else
                    ++it;
            }
            for (auto it = textures.begin(); it != textures.end();)
            {
                GpuTexture &texture = it->second;
                if (texture.source != white && texture.source != whiteCube && spent(texture, crowded, serial))
                {
                    destroyTexture(texture);
                    it = textures.erase(it);
                    ++stats.evicted;
                    continue;
                }
                if (texture.staging && texture.uploaded + kRetireAfter < serial)
                    gpu->data.free(texture.staging);
                ++it;
            }
            for (auto it = targets.begin(); it != targets.end();)
            {
                bool kept = false;
                for (TargetImage &t : it->second)
                {
                    if (t.color && t.lastUsed + kRetireAfter < serial && t.lastSeen + kEvictAfter < frameAt)
                    {
                        destroyTarget(t);
                        ++stats.evicted;
                    }
                    kept = kept || static_cast<bool>(t.color);
                }
                it = kept ? std::next(it) : targets.erase(it);
            }
            for (auto it = trimmed.begin(); it != trimmed.end();)
                it = it->second.use_count() == 1 ? trimmed.erase(it) : std::next(it);
        }
    };

    SceneRenderer::SceneRenderer() = default;
    SceneRenderer::~SceneRenderer() { shutdown(); }

    bool SceneRenderer::initialize(Gpu &gpu)
    {
        m_state = std::make_unique<State>();
        if (!m_state->create(gpu))
        {
            std::cerr << "[scene] deko3d renderer: setup failed" << std::endl;
            return false;
        }
        return true;
    }

    void SceneRenderer::shutdown()
    {
        if (!m_state)
            return;
        dkQueueWaitIdle(m_state->gpu->queue);
        m_state->destroy();
        m_state.reset();
    }

    SceneStats SceneRenderer::stats() const { return m_state ? m_state->stats : SceneStats{}; }

    void SceneRenderer::setStamps(DkGpuAddr stamps)
    {
        if (m_state)
            m_state->stamps = stamps;
    }

    bool SceneRenderer::record(DkCmdBuf cmd, const Frame &frame, const DkImage &target, uint32_t width,
                               uint32_t height, uint64_t serial)
    {
        State &s = *m_state;
        if (frame.hdLighting != s.x360)
        {
            s.x360 = frame.hdLighting;
            std::cerr << "[scene] lighting: " << (s.x360 ? "the 360's" : "the PS2's") << std::endl;
        }
        if (!s.ensureDepth(width, height) || (s.x360 && !s.ensureX360(width, height)))
            return false;
        s.stats.meshesCreated = s.stats.texturesCreated = s.stats.evicted = 0u;
        s.stats.uploadBytes = 0u;
        s.frameAt = Clock::now();

        // Textures upload before anything draws.
        std::vector<const GpuTexture *> drawTextures(frame.draws.size(), nullptr);
        for (size_t i = 0; i < frame.draws.size(); ++i)
        {
            const std::shared_ptr<const TextureData> &data =
                frame.draws[i].material.texture ? frame.draws[i].material.texture : s.white;
            drawTextures[i] = s.gpuTexture(cmd, data, serial);
        }
        const GpuTexture *blank = s.gpuTexture(cmd, s.white, serial);
        if (!blank)
            return false;

        // Which draws x360 shading takes, with their maps' handles; the
        // shadow map each is lit under, -1 for none.
        std::vector<char> x360Draws(frame.draws.size(), 0);
        std::vector<std::array<DkResHandle, 5>> drawMaps(frame.draws.size());
        std::vector<int32_t> shadowOf(frame.draws.size(), -1);
        const size_t shadowCount = s.x360 ? std::min<size_t>(frame.shadows.size(), kMaxShadows) : 0u;
        if (s.x360)
        {
            const GpuTexture *cube = s.gpuTexture(cmd, s.whiteCube, serial);
            for (size_t i = 0; i < frame.draws.size(); ++i)
            {
                const DrawCall &draw = frame.draws[i];
                if (draw.shadowCaster || !shadedX360(draw) || !cube)
                    continue;
                const Shading &shading = *draw.material.shading;
                const std::shared_ptr<const TextureData> *maps[5] = {&shading.normal, &shading.specular,
                                                                     &shading.glow, &shading.ramp, &shading.cube};
                bool ok = true;
                for (uint32_t m = 0; m < 5u && ok; ++m)
                {
                    const auto &data = *maps[m] ? *maps[m] : (m == 4u ? s.whiteCube : s.white);
                    const GpuTexture *texture = s.gpuTexture(cmd, data, serial);
                    ok = texture != nullptr;
                    // Normal, specular and glow wrap between two levels; the
                    // ramp and the cube clamp.
                    if (ok)
                        drawMaps[i][m] = s.handle(texture->id, m < 3u ? kSamplerWrapSmooth : kSamplerClamp);
                }
                x360Draws[i] = ok;
                if (ok && draw.shadow != 0u && draw.shadow <= shadowCount &&
                    frame.shadows[draw.shadow - 1u] < frame.cameras.size())
                    shadowOf[i] = static_cast<int32_t>(draw.shadow - 1u);
            }
        }
        const GpuTexture *luminanceTexture = s.x360 && frame.luminance ? s.gpuTexture(cmd, frame.luminance, serial)
                                                                       : nullptr;
        s.fillPendingMips(cmd);

        std::vector<Matrix> viewProjections;
        viewProjections.reserve(frame.cameras.size());
        for (const Camera &camera : frame.cameras)
            viewProjections.push_back(viewProjection(camera, frame.yRatio));
        // The world's camera: the one the first x360 draw into the picture
        // took.
        const Camera *worldCamera = nullptr;
        for (size_t i = 0; frame.venue && i < frame.draws.size() && !worldCamera; ++i)
            if (x360Draws[i] && frame.draws[i].camera < frame.cameras.size() &&
                frame.cameras[frame.draws[i].camera].target == 0u)
                worldCamera = &frame.cameras[frame.draws[i].camera];

        // Every skinned draw's bones, every lit draw's lighting block (or
        // x360 block), every tex gen's block and every fogged draw's fog, in
        // draw order.
        FrameDataSlot &data = s.frameData[serial % kFrameSlots];
        std::vector<int32_t> boneBases(frame.draws.size(), -1);
        std::vector<int32_t> lightBases(frame.draws.size(), -1);
        std::vector<int32_t> envBases(frame.draws.size(), -1);
        std::vector<int32_t> fogBases(frame.draws.size(), -1);
        std::vector<uint32_t> colorModes(frame.draws.size(), kColorVertex);
        uint32_t used = 0;
        for (size_t i = 0; i < frame.draws.size(); ++i)
        {
            const DrawCall &draw = frame.draws[i];
            if (draw.skinned)
            {
                boneBases[i] = static_cast<int32_t>(used);
                used += milo::mesh::kBoneCount * 4u;
            }
            colorModes[i] = colorMode(draw);
            if (x360Draws[i])
            {
                lightBases[i] = static_cast<int32_t>(used);
                used += kShadingVec4s;
            }
            else if (colorModes[i] == kColorAmbient || colorModes[i] == kColorDirectional ||
                     colorModes[i] == kColorPoint)
            {
                lightBases[i] = static_cast<int32_t>(used);
                used += kLightingVec4s;
            }
            if (draw.material.texGen == milo::mat::kTexGenEnviron ||
                draw.material.texGen == milo::mat::kTexGenProjected || draw.material.sphere)
            {
                envBases[i] = static_cast<int32_t>(used);
                used += kEnvTexGenVec4s;
            }
            const Environ &environment = draw.environment;
            if (!draw.screen && draw.material.fogPass && environment.fog && environment.fogStart != environment.fogEnd)
            {
                fogBases[i] = static_cast<int32_t>(used);
                used += kFogVec4s;
            }
        }
        if (!s.growFrameData(data, used))
            return false;
        for (size_t i = 0; i < frame.draws.size(); ++i)
        {
            if (fogBases[i] >= 0)
            {
                const Environ &environment = frame.draws[i].environment;
                data.mapped[fogBases[i]] = {{environment.fogStart, environment.fogEnd, 0.0f, 0.0f}};
                data.mapped[fogBases[i] + 1] = {{environment.fogColor[0], environment.fogColor[1],
                                                 environment.fogColor[2], 0.0f}};
            }
            if (boneBases[i] >= 0)
                std::memcpy(data.mapped + boneBases[i], frame.draws[i].bones.data(), sizeof(frame.draws[i].bones));
            if (lightBases[i] >= 0 && x360Draws[i])
            {
                static const float kNoEye[3] = {};
                const uint32_t camera = frame.draws[i].camera;
                Matrix shadow;
                if (shadowOf[i] >= 0)
                    shadow = viewProjection(frame.cameras[frame.shadows[static_cast<size_t>(shadowOf[i])]], frame.yRatio);
                writeShading(frame.draws[i], camera < frame.cameras.size() ? frame.cameras[camera].eye : kNoEye,
                             shadowOf[i] >= 0 ? &shadow : nullptr, data.mapped + lightBases[i]);
                // The pass's samples a pixel, for a card drawn by coverage.
                data.mapped[lightBases[i] + 6].v[2] = 1.0f;
            }
            else if (lightBases[i] >= 0)
                writeLighting(frame.draws[i], data.mapped + lightBases[i]);
            if (envBases[i] >= 0 && frame.draws[i].material.sphere)
                writeSphereTexGen(frame.draws[i], data.mapped + envBases[i]);
            else if (envBases[i] >= 0 && frame.draws[i].material.texGen == milo::mat::kTexGenProjected)
                writeProjTexGen(frame.draws[i], data.mapped + envBases[i]);
            else if (envBases[i] >= 0 && x360Draws[i])
            {
                // x360.vert reflects in the world: the material's rows alone.
                const float(&m)[3][3] = frame.draws[i].material.envRows;
                for (uint32_t r = 0; r < 3; ++r)
                    data.mapped[envBases[i] + r] = {{m[r][0], m[r][1], m[r][2], 0.0f}};
                data.mapped[envBases[i] + 3] = {{0.0f, 0.0f, 0.0f, 0.0f}};
            }
            else if (envBases[i] >= 0 && frame.draws[i].camera < frame.cameras.size())
                writeEnvTexGen(frame.draws[i], frame.cameras[frame.draws[i].camera].eye, data.mapped + envBases[i]);
        }

        // Which pass each draw goes into and which target image it samples,
        // as upstream's record().
        struct TargetRun
        {
            uint32_t tex;
            uint32_t generation;
            uint32_t width;
            uint32_t height;
            std::vector<size_t> draws;
            TargetImage *image = nullptr;
            bool copied = false;
            int32_t x = 0;
            int32_t y = 0;
            size_t before = 0;
        };
        std::vector<TargetRun> runs;
        const uint32_t lines = s.x360 ? 720u : 480u;
        const uint32_t finer = std::clamp((height + lines - 1u) / lines, 1u, 4u);
        s.targetLevels = finer >= 4u ? 6u : finer >= 2u ? 5u : 4u;
        std::vector<int32_t> drawRun(frame.draws.size(), -1);
        std::vector<int32_t> sampleRun(frame.draws.size(), -1);
        std::vector<size_t> copyRuns;
        {
            std::unordered_map<uint32_t, int32_t> current;
            std::unordered_map<uint32_t, bool> sampledSince;
            std::unordered_map<uint32_t, uint32_t> generations;
            const float sx = static_cast<float>(width) / static_cast<float>(std::max(frame.width, 1u));
            const float sy = static_cast<float>(height) / static_cast<float>(std::max(frame.height, 1u));
            size_t nextCopy = 0;
            for (size_t i = 0; i < frame.draws.size(); ++i)
            {
                for (; nextCopy < frame.copies.size() && frame.copies[nextCopy].before <= i; ++nextCopy)
                {
                    const Frame::ScreenCopy &copy = frame.copies[nextCopy];
                    const int32_t x0 = static_cast<int32_t>(std::lround(static_cast<float>(copy.x) * sx));
                    const int32_t y0 = static_cast<int32_t>(std::lround(static_cast<float>(copy.y) * sy));
                    const int32_t x1 = static_cast<int32_t>(
                        std::lround(static_cast<float>(copy.x + static_cast<int32_t>(copy.width)) * sx));
                    const int32_t y1 = static_cast<int32_t>(
                        std::lround(static_cast<float>(copy.y + static_cast<int32_t>(copy.height)) * sy));
                    if (x1 <= x0 || y1 <= y0)
                        continue;
                    TargetRun run{copy.tex, generations[copy.tex]++, static_cast<uint32_t>(x1 - x0),
                                  static_cast<uint32_t>(y1 - y0), {}};
                    run.copied = true;
                    run.x = x0;
                    run.y = y0;
                    run.before = i;
                    runs.push_back(run);
                    copyRuns.push_back(runs.size() - 1u);
                    current.insert_or_assign(copy.tex, static_cast<int32_t>(runs.size() - 1u));
                    sampledSince[copy.tex] = false;
                }
                const DrawCall &draw = frame.draws[i];
                if (draw.camera >= frame.cameras.size())
                    continue;
                if (draw.shadowCaster)
                {
                    drawRun[i] = INT32_MAX; // into its shadow map alone
                    continue;
                }
                const uint32_t rt = draw.material.renderTarget;
                if (rt != 0u)
                {
                    const auto found = current.find(rt);
                    if (found != current.end())
                    {
                        sampleRun[i] = found->second;
                        sampledSince[rt] = true;
                    }
                }
                const Camera &camera = frame.cameras[draw.camera];
                if (camera.target == 0u)
                    continue;
                if (camera.targetWidth == 0u || camera.targetHeight == 0u)
                {
                    drawRun[i] = INT32_MAX;
                    continue;
                }
                auto found = current.find(camera.target);
                if (found == current.end() || sampledSince[camera.target])
                {
                    runs.push_back({camera.target, generations[camera.target]++, camera.targetWidth * finer,
                                    camera.targetHeight * finer, {}});
                    found = current.insert_or_assign(camera.target, static_cast<int32_t>(runs.size() - 1u)).first;
                    sampledSince[camera.target] = false;
                }
                drawRun[i] = found->second;
                runs[found->second].draws.push_back(i);
            }
        }
        for (const TargetRun &run : runs)
        {
            std::vector<TargetImage> &images = s.targets[run.tex];
            if (images.size() <= run.generation)
                images.resize(run.generation + 1u);
        }
        for (TargetRun &run : runs)
            if ((run.image = s.targetImage(run.tex, run.generation, run.width, run.height, run.copied)))
            {
                run.image->lastUsed = serial;
                run.image->lastSeen = s.frameAt;
            }

        s.addVectorTables();
        std::vector<PushConstants> pushes(frame.draws.size());
        for (size_t i = 0; i < frame.draws.size(); ++i)
        {
            const DrawCall &draw = frame.draws[i];
            if (draw.camera >= viewProjections.size())
                continue;
            const Material &material = draw.material;
            PushConstants &push = pushes[i];
            push.textBase = material.vectorTable >= 0 && static_cast<size_t>(material.vectorTable) < s.vectorTables.size()
                                ? s.vectorTables[static_cast<size_t>(material.vectorTable)]
                                : -1;
            const Matrix mvp = draw.screen ? draw.world : multiply(draw.world, viewProjections[draw.camera]);
            std::memcpy(push.mvp, mvp.data(), sizeof(push.mvp));
            std::memcpy(push.matColor, material.color, sizeof(push.matColor));
            push.flags = colorModes[i];
            if (material.prelit)
                push.flags |= kFlagPrelit;
            if (material.vertDyn)
                push.flags |= kFlagVertDyn;
            const bool noZWrite = material.zMode == milo::mat::kZDisable || material.zMode == milo::mat::kZTransparent;
            const uint32_t blend = x360Draws[i] ? fadedBlend(draw) : material.blend;
            if (material.alphaCut || (blend == milo::mat::kBlendSrcAlpha && (noZWrite || x360Draws[i])))
                push.flags |= kFlagAlphaCut;
            if (x360Draws[i] && blend == milo::mat::kBlendSrcAlpha && !noZWrite && draw.strings)
                push.flags |= kFlagCutHalf;
            if (material.renderTarget != 0u && finer > 1u)
                push.flags |= kFlagCutHalf;
            if (blend == milo::mat::kBlendSrc && !material.alphaWrite)
                push.flags |= kFlagSetAlpha;
            if ((material.texture || material.renderTarget != 0u) && material.intensify)
                push.flags |= kFlagIntensify;
            push.flags |= (draw.skinBones - 1u) << kSkinBonesShift;
            if (material.highlight)
                push.flags |= kFlagHighlight;
            if (material.decal)
                push.flags |= kFlagDecal;
            if (material.add16)
                push.flags |= kFlagAdd16;
            push.boneBase = boneBases[i];
            push.lightBase = lightBases[i];
            push.envBase = envBases[i];
            push.fogBase = fogBases[i];
            if (!draw.screen)
                push.flags |= static_cast<uint32_t>(std::clamp(frame.cameras[draw.camera].zRange[0], 0.0f, 1.0f) * 200.0f +
                                                    0.5f)
                              << kZStartShift;
            if (material.sphere)
                push.flags |= kFlagSphere;
            if (material.spread)
                push.flags |= kFlagSpread;
            if (material.texGen == milo::mat::kTexGenProjected)
                push.flags |= kFlagProjected;
            std::memcpy(push.uvRows, material.uvXfm, sizeof(push.uvRows));
            std::memcpy(push.uvOffset, material.uvXfm + 4, sizeof(push.uvOffset));
            if (x360Draws[i])
            {
                const Shading &shading = *material.shading;
                push.flags |= (shading.normal ? kFlagNormalMap : 0u) | (shading.specular ? kFlagSpecularMap : 0u) |
                              (shading.glow ? kFlagGlowMap : 0u) | (shading.ramp ? kFlagRamp : 0u) |
                              (shading.cube ? kFlagCube : 0u) | (shading.normalize ? kFlagNormalize : 0u);
            }
            if (shadowOf[i] >= 0)
                push.flags |= kFlagShadow;
        }
        if (!s.streamTransients(frame, x360Draws, pushes, serial))
            return false;

        // The post stage runs once the world is drawn, before what is drawn
        // over it: after the last draw through the world's camera.
        size_t postBefore = SIZE_MAX;
        for (size_t i = 0; worldCamera && i < frame.draws.size(); ++i)
            if (drawRun[i] < 0 && frame.draws[i].camera < frame.cameras.size() &&
                (frame.draws[i].screen ? frame.draws[i].under : frame.cameras[frame.draws[i].camera].id) ==
                    worldCamera->id)
                postBefore = i + 1u;

        // Uploads land before anything samples them.
        dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image);
        s.bindFrame(cmd, data);
        uint32_t boundCamera = UINT32_MAX;
        const auto drawOne = [&](size_t i, float w, float h)
        {
            const DrawCall &draw = frame.draws[i];
            const DkResHandle *handles = drawTextures[i] ? drawTextures[i]->handles : nullptr;
            if (draw.material.renderTarget != 0u)
            {
                const TargetImage *image = sampleRun[i] >= 0 ? runs[sampleRun[i]].image : nullptr;
                handles = image ? image->handles : nullptr;
            }
            if (!draw.mesh || !handles || draw.camera >= viewProjections.size())
                return;
            if (frame.cameras[draw.camera].rect[2] <= 0.0f || frame.cameras[draw.camera].rect[3] <= 0.0f)
                return;
            const std::shared_ptr<const MeshData> shown = draw.crowd ? s.inWindow(draw, pushes[i].mvp, frame) : draw.mesh;
            if (!shown)
                return;
            const bool x360Family = x360Draws[i] != 0;
            const MeshBinding mesh = s.bindingOf(shown, x360Family && (pushes[i].flags & kFlagNormalMap) != 0u, serial);
            if (mesh.vertices == 0 || mesh.indexCount == 0)
                return;
            s.bindFamily(cmd, x360Family ? Family::kX360 : Family::kMesh);
            if (draw.camera != boundCamera)
            {
                // The camera's rect, as PsCam::Select sets its viewport and
                // scissor (0x19c504).
                const float *rect = frame.cameras[draw.camera].rect;
                const DkViewport viewport{rect[0] * w, rect[1] * h, rect[2] * w, rect[3] * h, 0.0f, 1.0f};
                const int32_t x0 = static_cast<int32_t>(std::clamp(rect[0], 0.0f, 1.0f) * w);
                const int32_t y0 = static_cast<int32_t>(std::clamp(rect[1], 0.0f, 1.0f) * h);
                const int32_t x1 = static_cast<int32_t>(std::clamp(rect[0] + rect[2], 0.0f, 1.0f) * w);
                const int32_t y1 = static_cast<int32_t>(std::clamp(rect[1] + rect[3], 0.0f, 1.0f) * h);
                const DkScissor scissor{static_cast<uint32_t>(x0), static_cast<uint32_t>(y0),
                                        static_cast<uint32_t>(x1 > x0 ? x1 - x0 : 0),
                                        static_cast<uint32_t>(y1 > y0 ? y1 - y0 : 0)};
                dkCmdBufSetViewports(cmd, 0, &viewport, 1);
                dkCmdBufSetScissors(cmd, 0, &scissor, 1);
                boundCamera = draw.camera;
            }
            const Material &material = draw.material;
            s.bindState(cmd, x360Family ? fadedBlend(draw) : material.blend, material.zMode, material.alphaWrite,
                        material.destAlphaTest);
            dkCmdBufPushConstants(cmd, s.push.gpu(), kUboBytes, 0, sizeof(PushConstants), &pushes[i]);
            dkCmdBufBindTexture(cmd, DkStage_Fragment, 0, handles[material.texWrap ? 1 : 0]);
            if (x360Family)
            {
                dkCmdBufBindTextures(cmd, DkStage_Fragment, kMapsBinding, drawMaps[i].data(), 5);
                const uint32_t shadowId =
                    shadowOf[i] >= 0 ? s.shadowIds[static_cast<size_t>(shadowOf[i])] : blank->id;
                dkCmdBufBindTexture(cmd, DkStage_Fragment, kShadowMapBinding, s.handle(shadowId, kSamplerClamp));
                dkCmdBufBindVtxBuffer(cmd, 1, mesh.tangents, mesh.tangentBytes);
            }
            dkCmdBufBindVtxBuffer(cmd, 0, mesh.vertices, mesh.vertexBytes);
            dkCmdBufBindIdxBuffer(cmd, DkIdxFormat_Uint16, mesh.indices);
            dkCmdBufDrawIndexed(cmd, DkPrimitive_Triangles, mesh.indexCount, 1, 0, 0, 0);
        };

        // Each shadow map's casters, through its light's camera: depth alone,
        // cleared to the far plane.
        for (size_t map = 0; map < shadowCount; ++map)
        {
            const DkImageView view = viewOf(s.shadowMaps[map]);
            dkCmdBufBindRenderTargets(cmd, nullptr, 0, &view);
            const DkViewport viewport{0.0f, 0.0f, static_cast<float>(kShadowSize), static_cast<float>(kShadowSize),
                                      0.0f, 1.0f};
            const DkScissor scissor{0, 0, kShadowSize, kShadowSize};
            dkCmdBufSetViewports(cmd, 0, &viewport, 1);
            dkCmdBufSetScissors(cmd, 0, &scissor, 1);
            dkCmdBufClearDepthStencil(cmd, true, 0.0f, 0, 0);
            s.bindFamily(cmd, Family::kShadow);
            for (size_t i = 0; i < frame.draws.size(); ++i)
            {
                const DrawCall &draw = frame.draws[i];
                if (!draw.shadowCaster || draw.camera != frame.shadows[map] || !draw.mesh)
                    continue;
                const MeshBinding mesh = s.bindingOf(draw.mesh, false, serial);
                if (mesh.vertices == 0 || mesh.indexCount == 0)
                    continue;
                dkCmdBufPushConstants(cmd, s.push.gpu(), kUboBytes, 0, sizeof(PushConstants), &pushes[i]);
                dkCmdBufBindVtxBuffer(cmd, 0, mesh.vertices, mesh.vertexBytes);
                dkCmdBufBindIdxBuffer(cmd, DkIdxFormat_Uint16, mesh.indices);
                dkCmdBufDrawIndexed(cmd, DkPrimitive_Triangles, mesh.indexCount, 1, 0, 0, 0);
            }
        }

        // Targets first, so a draw sampling one reads what this frame drew
        // into it, in order of first use.
        for (const TargetRun &run : runs)
        {
            if (!run.image || run.copied)
                continue;
            const DkImageView color = viewOf(run.image->color, 0, 1);
            const DkImageView depthView = viewOf(run.image->depth);
            dkCmdBufBindRenderTarget(cmd, &color, &depthView);
            const DkScissor all{0, 0, run.width, run.height};
            dkCmdBufSetScissors(cmd, 0, &all, 1);
            // Transparent black, as the GS reads memory nothing drew.
            dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 0.0f);
            dkCmdBufClearDepthStencil(cmd, true, 0.0f, 0xFF, 0);
            boundCamera = UINT32_MAX;
            for (size_t i : run.draws)
                drawOne(i, static_cast<float>(run.width), static_cast<float>(run.height));
            s.fillTargetLevels(cmd, *run.image);
        }
        if (shadowCount != 0u || !runs.empty())
            dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image);
        s.stamp(cmd, 0);

        // The main pass, into the x360 shading's own frame or the target,
        // split at each screen copy and at the post stage.
        const GpuImage picture = s.x360 ? s.hdr : GpuImage{target, {}, width, height, 1, kColorFormat};
        const DkImageView pictureView = viewOf(picture);
        const DkImageView depthView = viewOf(s.depth);
        const auto bindMain = [&]
        {
            dkCmdBufBindRenderTarget(cmd, &pictureView, &depthView);
            boundCamera = UINT32_MAX;
        };
        bindMain();
        const DkScissor all{0, 0, width, height};
        dkCmdBufSetScissors(cmd, 0, &all, 1);
        dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, frame.clear[0], frame.clear[1], frame.clear[2],
                                frame.clear[3]);
        // The clear writes the clear colour's alpha, whose top bit 1.0 sets.
        dkCmdBufClearDepthStencil(cmd, true, 0.0f, 0xFF, frame.clear[3] >= 1.0f ? 1u : 0u);
        const uint32_t luminanceId = luminanceTexture ? luminanceTexture->id : kNoId;
        size_t nextCopy = 0;
        for (size_t i = 0; i <= frame.draws.size(); ++i)
        {
            const bool post = s.x360 && i == postBefore;
            const bool drawn = i < frame.draws.size() && drawRun[i] < 0;
            if (!drawn && !post)
                continue;
            const bool copy = drawn && nextCopy < copyRuns.size() && runs[copyRuns[nextCopy]].before <= i;
            if (post)
            {
                PostPush last{};
                uint32_t sources[5];
                s.stamp(cmd, 1);
                s.runPost(cmd, frame, worldCamera, blank->id, luminanceId, last, sources);
                bindMain();
                s.postFill(cmd, width, height, sources, blank->id, last);
                s.stamp(cmd, 2);
            }
            if (copy)
            {
                dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
                for (; nextCopy < copyRuns.size() && runs[copyRuns[nextCopy]].before <= i; ++nextCopy)
                {
                    const TargetRun &run = runs[copyRuns[nextCopy]];
                    if (run.image)
                        s.copyFromTarget(cmd, picture.image, width, height, *run.image, run.x, run.y);
                }
                dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image);
                bindMain();
            }
            if (drawn)
                drawOne(i, static_cast<float>(width), static_cast<float>(height));
        }
        if (s.x360)
        {
            // The finished frame into the target through the 360's gamma
            // ramp, HUD and all as its DAC applies it.
            dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
            DkImageView out;
            dkImageViewDefaults(&out, &target);
            dkCmdBufBindRenderTarget(cmd, &out, nullptr);
            PostPush ramp{};
            ramp.mode = 4u;
            s.postFill(cmd, width, height, {s.hdrId, kNoId, kNoId, kNoId, kNoId}, blank->id, ramp);
        }
        s.family = Family::kNone;
        s.retire(serial);
        return true;
    }
}
