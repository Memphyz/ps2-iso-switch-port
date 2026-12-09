// The decoders upstream takes from raylib's build (rtextures, raudio): its
// copies in raylib/src/external, the same versions, compiled here since the
// Switch build has no raylib library. texture_store.cpp uses stb_image and
// stb_image_resize2; content/audio_file.cpp and the runtime's ps2_audio.cpp
// dr_wav and dr_mp3.

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <stb_image_resize2.h>

#define DR_WAV_IMPLEMENTATION
#include <dr_wav.h>

#define DR_MP3_IMPLEMENTATION
#include <dr_mp3.h>
