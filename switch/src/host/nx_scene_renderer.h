#pragma once

// The game's frames drawn through deko3d: upstream's SceneRenderer
// (src/host/scene_renderer.cpp) with its PS2 shading, the same shaders
// (mesh.vert, mesh.frag, built by uam), the same blend, depth and stencil
// tables, rendered textures and screen copies. What upstream adds for the
// x360 look (its shading, post stage, shadows, temporal AA) is not here yet:
// a frame made for it is drawn with the PS2 shading.

#include "host/nx_gpu.h"
#include "host/scene_renderer.h"
#include "render/frame.h"

#include <memory>

namespace gh2::nx
{
    class SceneRenderer
    {
    public:
        SceneRenderer();
        ~SceneRenderer();

        bool initialize(Gpu &gpu);
        void shutdown();
        // The frame into `target`, an RGBA8 render target of `width` by
        // `height`, through `cmd`. `serial` counts the frames recorded; a
        // resource last used by one is released kRetireAfter later, when the
        // caller has waited for it.
        bool record(DkCmdBuf cmd, const Frame &frame, const DkImage &target, uint32_t width, uint32_t height,
                    uint64_t serial);
        SceneStats stats() const;
        // Three 16-byte GPU timestamp reports for the next record() to write:
        // shadows done, post stage begun, post stage done. 0 for none.
        void setStamps(DkGpuAddr stamps);

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
