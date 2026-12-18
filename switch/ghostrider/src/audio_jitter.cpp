// An adaptive buffer between the emulated SPU2 and the audio device.
//
// The IOP mixes the game's sound on the game's thread at the guest's clock;
// the device pulls 48 kHz on SDL's audio thread (ps2_runtime.cpp,
// spu2AudioCallback -> IopSubsystem::drainAudio). On the Switch the game
// produces in bursts: GOW_AUDIO_STATS showed the buffered level swinging from
// 1 to 12000 frames within 5 s and up to 6500 frames (135 ms) missing, filled
// with silence: crackles. Upstream's drain plays what there is (silence for
// the rest) and plays up to 5 % faster above 100 ms, which shifts the pitch.
//
// This wrapper (-Wl,--wrap of IopSubsystem::drainAudio) takes every frame the
// engine has into a ring of its own and plays the ring at a rate that follows
// its level, slowly (a steady pitch a little off is not heard, a moving one
// is): slower below the target, faster above, within a few percent. When the ring runs dry it plays silence until it holds half the
// target again, so one longer gap replaces a train of clicks. Above 4 targets
// (a starved audio thread) the excess is dropped at once: no seconds of lag.
//
// The target itself follows the gaps: the movies are decoded on the thread that
// mixes the sound, whose bursts then outgrow 150 ms (a gap of up to 140 ms
// every 5 to 15 s of movie, 2026-12-13). Each gap raises the target by a
// third, up to 400 ms; without gaps it comes back within about a minute, so
// the fights keep the short delay.
//
// GOW_AUDIO_JITTER=0 turns it off (upstream's drain); GOW_AUDIO_TARGET_MS
// sets the target (default 150); GOW_AUDIO_JITTER_DIAG=1 logs every ~5 s.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

extern "C" size_t __real__ZN4ps2x3iop12IopSubsystem10drainAudioEPsmm(void *self, int16_t *stereo, size_t maxFrames,
                                                                     size_t maxLatencyFrames);

namespace
{
    constexpr size_t kRate = 48000;
    constexpr size_t kCapacity = kRate * 2; // frames: 2 s
    constexpr double kMaxTarget = 0.400 * kRate;
    constexpr double kMinRate = 0.94, kMaxRate = 1.05;

    struct Settings
    {
        bool on = true;
        double target = 0.150 * kRate;
        bool diag = false;
    };

    const Settings &settings()
    {
        static const Settings s = [] {
            Settings v;
            const char *e = std::getenv("GOW_AUDIO_JITTER");
            v.on = !(e && e[0] == '0');
            if (const char *t = std::getenv("GOW_AUDIO_TARGET_MS"))
                v.target = std::clamp(std::atof(t), 20.0, 500.0) / 1000.0 * kRate;
            v.diag = std::getenv("GOW_AUDIO_JITTER_DIAG") != nullptr;
            return v;
        }();
        return s;
    }

    // Only SDL's audio thread calls drainAudio: no lock.
    struct Ring
    {
        std::vector<int16_t> data = std::vector<int16_t>(kCapacity * 2);
        size_t head = 0, size = 0; // frames
        double phase = 0.0;        // fraction between the frame at head and the next
        double rate = 1.0;
        double target = 0.0; // frames; settings().target and up, see the top
        bool refilling = true;
        std::vector<int16_t> scratch;

        int16_t at(size_t frame, int side) const { return data[((head + frame) % kCapacity) * 2 + side]; }

        void push(const int16_t *in, size_t frames)
        {
            if (frames > kCapacity)
                in += (frames - kCapacity) * 2, frames = kCapacity;
            if (size + frames > kCapacity) // overflow after a long stall: drop the oldest
            {
                const size_t drop = size + frames - kCapacity;
                head = (head + drop) % kCapacity, size -= drop;
            }
            for (size_t i = 0; i < frames; ++i)
            {
                const size_t at = ((head + size + i) % kCapacity) * 2;
                data[at] = in[i * 2], data[at + 1] = in[i * 2 + 1];
            }
            size += frames;
        }

        void pop(size_t frames)
        {
            frames = std::min(frames, size);
            head = (head + frames) % kCapacity, size -= frames;
        }
    } s_ring;

    struct Diag
    {
        size_t requested = 0, silent = 0, gaps = 0, cuts = 0, minLevel = SIZE_MAX, maxLevel = 0;
        double minRate = 9, maxRate = 0;
    } s_diag;
}

extern "C" size_t __wrap__ZN4ps2x3iop12IopSubsystem10drainAudioEPsmm(void *self, int16_t *stereo, size_t maxFrames,
                                                                     size_t maxLatencyFrames)
{
    const Settings &cfg = settings();
    if (!cfg.on)
        return __real__ZN4ps2x3iop12IopSubsystem10drainAudioEPsmm(self, stereo, maxFrames, maxLatencyFrames);
    Ring &r = s_ring;

    // everything the engine has, as it is (no latency cap: no rate change, no drop there)
    if (r.scratch.size() < 4096 * 2)
        r.scratch.resize(4096 * 2);
    for (;;)
    {
        const size_t got = __real__ZN4ps2x3iop12IopSubsystem10drainAudioEPsmm(self, r.scratch.data(), 4096, SIZE_MAX);
        r.push(r.scratch.data(), got);
        if (got < 4096)
            break;
    }

    // back to the setting with a time constant of 30 s of played sound
    r.target = r.target <= 0.0 ? cfg.target : r.target + (cfg.target - r.target) * (static_cast<double>(maxFrames) / (30.0 * kRate));
    const double target = r.target;
    // Far behind (the audio thread starved, a stall): drop the excess at once.
    // Drained at +5 % only, 2 s of backlog would take ~40 s, all of it out of
    // sync with the picture (2026-12-13, audio on a saturated core: 1.9 s).
    if (r.size > target * 4.0)
    {
        r.pop(r.size - static_cast<size_t>(target));
        r.phase = 0.0;
        ++s_diag.cuts;
    }
    if (r.refilling && r.size >= target * 0.5)
        r.refilling = false;
    size_t out = 0;
    if (!r.refilling)
    {
        // The rate follows the level, but slowly (a time constant of ~10 s at
        // ~20 ms a call): a pitch a little off and steady is not heard; one
        // that moves every fraction of a second is, on the music's long notes
        // (the first version, 0.05 a call, wobbled between 1.01 and 1.04).
        // Far from the target, a faster pull, so the buffer neither runs dry
        // nor grows without end.
        const double off = (static_cast<double>(r.size) - target) / target;
        const double want = std::clamp(1.0 + 0.03 * off, kMinRate, kMaxRate);
        const double pull = std::fabs(off) > 1.0 ? 0.02 : 0.002;
        r.rate += (want - r.rate) * pull;
        double pos = r.phase;
        for (; out < maxFrames; ++out, pos += r.rate)
        {
            const size_t i = static_cast<size_t>(pos);
            if (i + 1 >= r.size)
                break;
            const double f = pos - static_cast<double>(i);
            for (int side = 0; side < 2; ++side)
            {
                const double a = r.at(i, side), b = r.at(i + 1, side);
                stereo[out * 2 + side] = static_cast<int16_t>(std::lround(a + (b - a) * f));
            }
        }
        const size_t used = static_cast<size_t>(pos);
        r.phase = pos - static_cast<double>(used);
        r.pop(used);
        if (out < maxFrames) // dry: wait for half the target before playing again
        {
            r.refilling = true;
            r.phase = 0.0;
            r.target = std::max(cfg.target, std::min(kMaxTarget, target * 1.33));
            ++s_diag.gaps;
        }
    }

    if (cfg.diag)
    {
        Diag &d = s_diag;
        d.requested += maxFrames;
        d.silent += maxFrames - out;
        d.minLevel = std::min(d.minLevel, r.size);
        d.maxLevel = std::max(d.maxLevel, r.size);
        d.minRate = std::min(d.minRate, r.rate);
        d.maxRate = std::max(d.maxRate, r.rate);
        if (d.requested >= 5 * kRate)
        {
            std::fprintf(stderr, "[audio-jitter] silent=%zu gaps=%zu cuts=%zu level=%zu-%zu rate=%.3f-%.3f target=%.0f\n", d.silent, d.gaps, d.cuts,
                         d.minLevel, d.maxLevel, d.minRate, d.maxRate, r.target);
            d = Diag{};
        }
    }
    // the caller fills from `out` with silence and counts it as missing
    return out;
}
