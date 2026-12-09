#pragma once

// Shadows upstream's src/host/scene_renderer.h on the Switch: switch/src comes
// before upstream's src on the include path. Upstream's declares its Vulkan
// SceneRenderer; what the rest of the game takes from it (perf.h) is only the
// GPU spans and the per-frame stats, kept here word for word. The Switch's
// renderer (deko3d) declares its own class in switch/src/host/.

#include "render/frame.h"

#include <cstdint>
#include <iterator>

namespace gh2
{
    // What the GPU's time on a frame is split into, as upstream names them.
    constexpr const char *kGpuSpans[] = {"shadows", "targets", "world", "resolve", "post", "hud", "output"};

    // What the last record did, for the frame log and the overlay.
    struct SceneStats
    {
        uint32_t meshesCreated = 0;
        uint32_t texturesCreated = 0;
        uint64_t uploadBytes = 0;
        uint32_t evicted = 0;
        float gpuMs[std::size(kGpuSpans)]{};
    };
}
