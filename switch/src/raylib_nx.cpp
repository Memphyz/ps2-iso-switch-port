// The raylib calls the PS2Recomp runtime makes, on the Switch, where there is
// no raylib library. They sit in the runtime's own window, pad and sound
// paths, which GH Classic replaces with its frontend (host/vulkan_frontend.h),
// its SDL input and its own mixer; so here each does nothing and says so in
// the log the first time it is called. A line in the log means some path
// still leans on raylib and needs a real implementation.

#include <raylib.h>

#include <atomic>
#include <cstring>
#include <iostream>

namespace
{
    void once(std::atomic<bool> &said, const char *name)
    {
        if (!said.exchange(true))
            std::cerr << "[raylib-nx] " << name << " called; inert on the Switch" << std::endl;
    }
}

#define RAYLIB_NX_NOTE()                                                                                               \
    static std::atomic<bool> said{false};                                                                              \
    once(said, __func__)

extern "C"
{
    // Window and drawing: the runtime's frontend when it has none of the host's.
    void InitWindow(int, int, const char *) { RAYLIB_NX_NOTE(); }
    void CloseWindow(void) { RAYLIB_NX_NOTE(); }
    bool IsWindowReady(void) { return false; }
    bool WindowShouldClose(void) { return false; }
    void SetConfigFlags(unsigned int) {}
    void SetTargetFPS(int) {}
    int GetScreenWidth(void) { return 1280; }
    int GetScreenHeight(void) { return 720; }
    void BeginDrawing(void) { RAYLIB_NX_NOTE(); }
    void EndDrawing(void) {}
    void ClearBackground(Color) {}
    void DrawTexturePro(Texture2D, Rectangle, Rectangle, Vector2, float, Color) {}

    // Images and textures.
    Image GenImageColor(int width, int height, Color)
    {
        RAYLIB_NX_NOTE();
        Image image{};
        image.width = width;
        image.height = height;
        return image;
    }
    void ImageCrop(Image *, Rectangle) {}
    bool ExportImage(Image, const char *)
    {
        RAYLIB_NX_NOTE();
        return false;
    }
    void UnloadImage(Image) {}
    Texture2D LoadTextureFromImage(Image)
    {
        RAYLIB_NX_NOTE();
        return Texture2D{};
    }
    Image LoadImageFromTexture(Texture2D)
    {
        RAYLIB_NX_NOTE();
        return Image{};
    }
    void UpdateTexture(Texture2D, const void *) {}
    void UnloadTexture(Texture2D) {}

    // Input: the runtime's own pad reading.
    bool IsKeyDown(int) { return false; }
    bool IsGamepadAvailable(int) { return false; }
    bool IsGamepadButtonDown(int, int) { return false; }
    float GetGamepadAxisMovement(int, int) { return 0.0f; }

    // Sound: the runtime's own sound effects.
    void InitAudioDevice(void) { RAYLIB_NX_NOTE(); }
    void CloseAudioDevice(void) {}
    bool IsAudioDeviceReady(void) { return false; }
    Wave LoadWaveFromMemory(const char *, const unsigned char *, int)
    {
        RAYLIB_NX_NOTE();
        return Wave{};
    }
    void UnloadWave(Wave) {}
    Sound LoadSoundFromWave(Wave)
    {
        RAYLIB_NX_NOTE();
        return Sound{};
    }
    void UnloadSound(Sound) {}
    void PlaySound(Sound) { RAYLIB_NX_NOTE(); }
    void StopSound(Sound) {}
    bool IsSoundPlaying(Sound) { return false; }
    void SetSoundVolume(Sound, float) {}
    void SetSoundPitch(Sound, float) {}
}
