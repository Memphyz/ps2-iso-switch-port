#pragma once

// The loading screen: what shows while the game boots (half a minute and
// more of nothing on the screen), until its frames come steadily, then
// faded out over them. Drawn in one pass by switch/shaders/loading.frag.

#include "host/nx_gpu.h"

#include <chrono>

namespace gh2::nx
{
    class LoadingScreen
    {
    public:
        bool initialize(Gpu &gpu);
        void shutdown();

        // Whether there is anything left to draw.
        bool active() const { return m_ready && !m_done; }
        // A frame of the game was published: frames coming steadily (or a
        // movie) end the loading.
        void gameFrame(bool moviePlaying);
        // Over `into`, which already holds what the game shows (or black),
        // 1280x720.
        void draw(DkCmdBuf cmd, const GpuImage &into);

    private:
        using clock = std::chrono::steady_clock;
        float progress(double seconds) const;

        Gpu *m_gpu = nullptr;
        DkMemBlock m_code = nullptr;
        DkShader m_vertex{}, m_fragment{};
        Allocation m_uniforms;
        bool m_ready = false, m_done = false;
        clock::time_point m_start{}, m_lastFrame{}, m_loaded{};
        bool m_hasLastFrame = false;
        int m_streak = 0;
        double m_expected = 45.0; // seconds, the last boot's
        float m_progressAtLoad = 0.0f;
    };
}
