// raylib's audio module on the Switch. raylib itself is built from source on
// its SDL3 platform (switch/gow/CMakeLists.txt), but raudio.c rests on
// miniaudio, which has no Switch backend. These are the audio calls the God
// of War runtime makes, over SDL3's audio streams:
//
// - one callback stream: the SPU2 output, 48 kHz 16-bit stereo
//   (ps2_runtime.cpp, startSpu2Audio);
// - one-shot sounds from WAV in memory, with a pitch (ps2_audio.cpp);
// - miniaudio's device calls in ps2_audio_device.cpp, used only when a named
//   output device is configured, which never happens on the Switch: they
//   report failure, and the caller falls back to the raylib stream.

#include <raylib.h>

#include <SDL3/SDL.h>

#include "external/miniaudio.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace
{
    std::atomic<bool> s_audioReady{false};

    // What an AudioStream's opaque buffer pointer holds here.
    struct NxStream
    {
        SDL_AudioStream *stream = nullptr;
        AudioCallback callback = nullptr;
        unsigned channels = 2;
        unsigned sampleSize = 16;
        std::vector<unsigned char> scratch;
        // Kept for one-shot sounds: the decoded PCM, replayed on each PlaySound.
        std::vector<unsigned char> pcm;
        float pitch = 1.0f;
    };

    NxStream *nx(const AudioStream &stream)
    {
        return reinterpret_cast<NxStream *>(stream.buffer);
    }

    unsigned frameBytes(const NxStream &s)
    {
        return s.channels * (s.sampleSize / 8);
    }

    // SDL asks for more data: fill it from the game's callback, in frames.
    void SDLCALL pull(void *userdata, SDL_AudioStream *stream, int additional, int)
    {
        auto *s = static_cast<NxStream *>(userdata);
        if (!s->callback || additional <= 0)
            return;
        const unsigned bytesPerFrame = frameBytes(*s);
        const unsigned frames = (static_cast<unsigned>(additional) + bytesPerFrame - 1) / bytesPerFrame;
        s->scratch.resize(static_cast<size_t>(frames) * bytesPerFrame);
        s->callback(s->scratch.data(), frames);
        SDL_PutAudioStreamData(stream, s->scratch.data(), static_cast<int>(s->scratch.size()));
    }

    SDL_AudioFormat formatOf(unsigned sampleSize)
    {
        return sampleSize == 32 ? SDL_AUDIO_F32 : sampleSize == 8 ? SDL_AUDIO_U8 : SDL_AUDIO_S16;
    }

    NxStream *openStream(unsigned sampleRate, unsigned sampleSize, unsigned channels, bool withCallback)
    {
        auto *s = new NxStream;
        s->channels = channels;
        s->sampleSize = sampleSize;
        const SDL_AudioSpec spec{formatOf(sampleSize), static_cast<int>(channels), static_cast<int>(sampleRate)};
        s->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, withCallback ? pull : nullptr,
                                              withCallback ? s : nullptr);
        if (!s->stream)
        {
            std::fprintf(stderr, "[raylib-nx] audio stream failed: %s\n", SDL_GetError());
            delete s;
            return nullptr;
        }
        return s;
    }
}

extern "C"
{
    void InitAudioDevice(void)
    {
        if (s_audioReady.load())
            return;
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        {
            std::fprintf(stderr, "[raylib-nx] SDL audio init failed: %s\n", SDL_GetError());
            return;
        }
        s_audioReady.store(true);
    }

    void CloseAudioDevice(void)
    {
        if (!s_audioReady.exchange(false))
            return;
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    bool IsAudioDeviceReady(void)
    {
        return s_audioReady.load();
    }

    // The runtime asks for 1024-frame periods for the SPU2 stream; SDL picks
    // its own device period, so this only matters for latency, not behaviour.
    void SetAudioStreamBufferSizeDefault(int)
    {
    }

    AudioStream LoadAudioStream(unsigned int sampleRate, unsigned int sampleSize, unsigned int channels)
    {
        AudioStream stream{};
        stream.sampleRate = sampleRate;
        stream.sampleSize = sampleSize;
        stream.channels = channels;
        if (!s_audioReady.load())
            return stream;
        // Opened with the callback trampoline; the callback itself is set later.
        stream.buffer = reinterpret_cast<rAudioBuffer *>(openStream(sampleRate, sampleSize, channels, true));
        return stream;
    }

    bool IsAudioStreamValid(AudioStream stream)
    {
        return nx(stream) != nullptr;
    }

    void SetAudioStreamCallback(AudioStream stream, AudioCallback callback)
    {
        if (NxStream *s = nx(stream))
        {
            SDL_LockAudioStream(s->stream);
            s->callback = callback;
            SDL_UnlockAudioStream(s->stream);
        }
    }

    void SetAudioStreamVolume(AudioStream stream, float volume)
    {
        if (NxStream *s = nx(stream))
            SDL_SetAudioStreamGain(s->stream, volume);
    }

    void PlayAudioStream(AudioStream stream)
    {
        if (NxStream *s = nx(stream))
            SDL_ResumeAudioStreamDevice(s->stream);
    }

    void StopAudioStream(AudioStream stream)
    {
        if (NxStream *s = nx(stream))
            SDL_PauseAudioStreamDevice(s->stream);
    }

    void UnloadAudioStream(AudioStream stream)
    {
        if (NxStream *s = nx(stream))
        {
            SDL_DestroyAudioStream(s->stream);
            delete s;
        }
    }

    // A WAV in memory, decoded by SDL to its own format.
    Wave LoadWaveFromMemory(const char *, const unsigned char *data, int size)
    {
        Wave wave{};
        SDL_AudioSpec spec{};
        Uint8 *pcm = nullptr;
        Uint32 length = 0;
        SDL_IOStream *io = SDL_IOFromConstMem(data, static_cast<size_t>(size));
        if (!io || !SDL_LoadWAV_IO(io, true, &spec, &pcm, &length))
            return wave;
        const unsigned sampleSize = SDL_AUDIO_BITSIZE(spec.format);
        wave.sampleRate = static_cast<unsigned>(spec.freq);
        wave.sampleSize = sampleSize;
        wave.channels = static_cast<unsigned>(spec.channels);
        wave.frameCount = length / (wave.channels * (sampleSize / 8));
        wave.data = std::malloc(length);
        std::memcpy(wave.data, pcm, length);
        SDL_free(pcm);
        return wave;
    }

    void UnloadWave(Wave wave)
    {
        std::free(wave.data);
    }

    Sound LoadSoundFromWave(Wave wave)
    {
        Sound sound{};
        if (!s_audioReady.load() || !wave.data)
            return sound;
        NxStream *s = openStream(wave.sampleRate, wave.sampleSize, wave.channels, false);
        if (!s)
            return sound;
        const size_t bytes = static_cast<size_t>(wave.frameCount) * wave.channels * (wave.sampleSize / 8);
        s->pcm.assign(static_cast<unsigned char *>(wave.data), static_cast<unsigned char *>(wave.data) + bytes);
        sound.stream.buffer = reinterpret_cast<rAudioBuffer *>(s);
        sound.stream.sampleRate = wave.sampleRate;
        sound.stream.sampleSize = wave.sampleSize;
        sound.stream.channels = wave.channels;
        sound.frameCount = wave.frameCount;
        return sound;
    }

    void PlaySound(Sound sound)
    {
        NxStream *s = nx(sound.stream);
        if (!s)
            return;
        SDL_ClearAudioStream(s->stream);
        SDL_SetAudioStreamFrequencyRatio(s->stream, s->pitch);
        SDL_PutAudioStreamData(s->stream, s->pcm.data(), static_cast<int>(s->pcm.size()));
        SDL_FlushAudioStream(s->stream);
        SDL_ResumeAudioStreamDevice(s->stream);
    }

    void StopSound(Sound sound)
    {
        if (NxStream *s = nx(sound.stream))
            SDL_ClearAudioStream(s->stream);
    }

    bool IsSoundPlaying(Sound sound)
    {
        NxStream *s = nx(sound.stream);
        return s && SDL_GetAudioStreamQueued(s->stream) > 0;
    }

    void SetSoundPitch(Sound sound, float pitch)
    {
        if (NxStream *s = nx(sound.stream))
            s->pitch = pitch > 0.0f ? pitch : 1.0f;
    }

    void SetSoundVolume(Sound sound, float volume)
    {
        if (NxStream *s = nx(sound.stream))
            SDL_SetAudioStreamGain(s->stream, volume);
    }

    void UnloadSound(Sound sound)
    {
        UnloadAudioStream(sound.stream);
    }

    // miniaudio's device API, for ps2_audio_device.cpp's named-device path.
    // No device can be named on the Switch, so each call fails.
    ma_result ma_context_init(const ma_backend *, ma_uint32, const ma_context_config *, ma_context *)
    {
        return MA_NO_BACKEND;
    }
    ma_result ma_context_uninit(ma_context *)
    {
        return MA_SUCCESS;
    }
    ma_result ma_context_get_devices(ma_context *, ma_device_info **, ma_uint32 *count, ma_device_info **,
                                     ma_uint32 *)
    {
        if (count)
            *count = 0;
        return MA_NO_BACKEND;
    }
    ma_device_config ma_device_config_init(ma_device_type type)
    {
        ma_device_config config;
        std::memset(&config, 0, sizeof(config));
        config.deviceType = type;
        return config;
    }
    ma_result ma_device_init(ma_context *, const ma_device_config *, ma_device *)
    {
        return MA_NO_BACKEND;
    }
    ma_result ma_device_start(ma_device *)
    {
        return MA_NO_BACKEND;
    }
    void ma_device_uninit(ma_device *)
    {
    }
}

// Once, 20 s in: the mapping SDL3 uses for each gamepad, to check that the
// face buttons go by position (Switch B = PS2 cross, Y = square, X =
// triangle, A = circle).
#include <chrono>
#include <thread>

#include "side_thread.h"
namespace
{
    struct PadMappingLog
    {
        PadMappingLog()
        {
            static Thread thread;
            startSideThread(thread, [](void *) {
                std::this_thread::sleep_for(std::chrono::seconds(20));
                int count = 0;
                SDL_JoystickID *ids = SDL_GetGamepads(&count);
                for (int i = 0; ids && i < count; ++i)
                {
                    char *mapping = SDL_GetGamepadMappingForID(ids[i]);
                    std::fprintf(stderr, "[raylib-nx] gamepad %d: %s\n", i, mapping ? mapping : "(no mapping)");
                    SDL_free(mapping);
                }
                SDL_free(ids);
            });
        }
    } s_padMappingLog;
}
