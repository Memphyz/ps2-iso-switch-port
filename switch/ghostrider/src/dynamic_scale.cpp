// Dynamic internal resolution, called by GSHwBackend::Present once a frame
// (patches/gs-texture-park-live-scale.patch), on the GS's GL thread.
//
// The frame rate comes first: the scale goes up one step only after a
// second at a steady 30 with the GPU keeping up, and goes back to the first
// step as soon as either fails. The heavy fights are bound by the CPU and stay
// at 1x; the light areas get the pixels the GPU has to spare. A step that
// fails soon after it was taken waits longer before the next try, so a scene
// on the edge does not go up and down.
//
// GOW_DYN_SCALE=<s0,s1,...> sets the steps ("0" turns it off and leaves
// PS2X_GS_HW_SCALE alone).

#include <switch.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

extern "C" bool gow_gs_newest_frame_done(void); // gs_readback.cpp

namespace
{
    constexpr int kWindow = 15, kSteadyWindows = 2; // half a second each
    constexpr double kSlowMs = 35.0, kSteadyMs = 33.9;
    constexpr int kLateFrames = 3;
    constexpr double kFirstWaitS = 3.0, kLongestWaitS = 60.0, kSoonS = 10.0;

    double seconds()
    {
        return static_cast<double>(armTicksToNs(armGetSystemTick())) / 1e9;
    }

    std::vector<float> steps()
    {
        const char *at = std::getenv("GOW_DYN_SCALE");
        std::vector<float> out;
        if (!at)
            at = "1,1.25,1.5";
        while (*at)
        {
            char *end = nullptr;
            const float value = std::strtof(at, &end);
            if (end == at)
                break;
            if (value >= 0.5f && value <= 3.0f)
                out.push_back(value);
            at = *end == ',' ? end + 1 : end;
        }
        return out;
    }
}

extern "C" float gow_dynamic_scale(float current)
{
    static const std::vector<float> levels = steps();
    static size_t level = 0;
    static int frames = 0, late = 0, steady = 0;
    static double windowStart = seconds(), raisedAt = -1e9, waitUntil = 0.0, wait = kFirstWaitS;
    if (levels.empty())
        return current;
    late += !gow_gs_newest_frame_done();
    if (++frames < kWindow)
        return levels[level];
    const double now = seconds(), ms = (now - windowStart) * 1000.0 / frames;
    const bool slow = ms > kSlowMs || late >= kLateFrames;
    if (slow && level > 0)
    {
        wait = now - raisedAt < kSoonS ? std::min(wait * 2.0, kLongestWaitS) : kFirstWaitS;
        waitUntil = now + wait;
        level = 0;
        std::fprintf(stderr, "[dyn-scale] down to %.2f: %.1f ms a frame, %d late, next try in %.0f s\n", levels[level], ms, late, wait);
    }
    steady = !slow && ms <= kSteadyMs && late == 0 ? steady + 1 : 0;
    if (steady >= kSteadyWindows && now >= waitUntil && level + 1 < levels.size())
    {
        ++level;
        raisedAt = now;
        steady = 0;
        std::fprintf(stderr, "[dyn-scale] up to %.2f: %.1f ms a frame\n", levels[level], ms);
    }
    frames = late = 0;
    windowStart = now;
    return levels[level];
}
