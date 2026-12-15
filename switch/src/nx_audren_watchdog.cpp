// SDL's Switch audio (SDL_switchaudio.c) keeps two wave buffers and, after
// queueing one, loops on audrenWaitFrame until the renderer reports it
// playing. Some runs the sound stopped for good partway through a song,
// with the callback not stuck in it but never called again: the device
// thread looping there for a buffer that would never play. This watches
// that loop: past 200 ms of waits with no buffer queued, the voice is
// stopped, every buffer it had marked done, and the last one queued again
// with the voice started, which lets either of SDL's loops out (its
// buffer is then playing, or done). Logged as "[audio] device restarted".
// Shared by every port that plays through SDL.
// Linked with -Wl,--wrap=audrvVoiceAddWaveBuf -Wl,--wrap=audrenWaitFrame.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <switch.h>

extern "C"
{
    bool __real_audrvVoiceAddWaveBuf(AudioDriver *d, int id, AudioDriverWaveBuf *wavebuf);
    void __real_audrenWaitFrame(void);
}

namespace
{
    AudioDriver *s_audioDriver = nullptr;
    AudioDriverWaveBuf *s_audioBufs[4] = {};
    AudioDriverWaveBuf *s_audioLast = nullptr;
    int s_audioVoice = 0;
    int s_audioWaitsInRow = 0;
    std::atomic<uint32_t> s_audioRestarts{0};

    // The renderer's frame is 5 ms.
    constexpr int kStuckWaits = 40;
}

extern "C" bool __wrap_audrvVoiceAddWaveBuf(AudioDriver *d, int id, AudioDriverWaveBuf *wavebuf)
{
    s_audioDriver = d;
    s_audioVoice = id;
    s_audioLast = wavebuf;
    s_audioWaitsInRow = 0;
    for (AudioDriverWaveBuf *&slot : s_audioBufs)
        if (slot == wavebuf || !slot)
        {
            slot = wavebuf;
            break;
        }
    return __real_audrvVoiceAddWaveBuf(d, id, wavebuf);
}

extern "C" void __wrap_audrenWaitFrame(void)
{
    __real_audrenWaitFrame();
    if (!s_audioDriver || ++s_audioWaitsInRow < kStuckWaits)
        return;
    s_audioWaitsInRow = 0;
    const uint32_t drops = audrvVoiceGetVoiceDropsCount(s_audioDriver, s_audioVoice);
    audrvVoiceStop(s_audioDriver, s_audioVoice);
    for (AudioDriverWaveBuf *buf : s_audioBufs)
        if (buf)
            buf->state = AudioDriverWaveBufState_Done;
    if (s_audioLast)
        __real_audrvVoiceAddWaveBuf(s_audioDriver, s_audioVoice, s_audioLast);
    audrvVoiceStart(s_audioDriver, s_audioVoice);
    const uint32_t n = s_audioRestarts.fetch_add(1) + 1;
    std::fprintf(stderr, "[audio] device restarted (%u so far): no buffer played in 200 ms, voice drops %u\n", n,
                 drops);
}
