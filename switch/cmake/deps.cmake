# The game layer's libraries, at the versions upstream pins
# (upstream/GHClassic/CMakeLists.txt), built for the Switch. SDL3 is
# devkitPro's Switch branch in place of libsdl-org's release.

include(FetchContent)

# SDL3: devkitPro's port onto 3.4 (video over EGL, audio, joysticks, timers).
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
    GIT_REPOSITORY https://github.com/devkitPro/SDL.git
    GIT_TAG c329016c0e338ab4397ad930f83330c9fe058348 # switch-sdl-3.4
    SYSTEM)
FetchContent_MakeAvailable(SDL3)
# Its precompiled header is written with MSYS paths the compiler cannot read,
# so it is off; but the header is what defined the build config before the
# Switch backends' first line (#if SDL_VIDEO_DRIVER_SWITCH, ahead of any
# include). Without it they compile empty and SWITCH_bootstrap goes missing
# at link. Forced in instead.
set_target_properties(SDL3-static PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)
target_compile_options(SDL3-static PRIVATE "$<$<COMPILE_LANGUAGE:C>:SHELL:-include SDL_internal.h>")

# libchdr: .chd images, and its miniz (save.bin) and zstd.
set(CHDR_WANT_TESTS OFF CACHE BOOL "" FORCE)
set(MINIZ_DEFLATE_APIS ON CACHE BOOL "" FORCE)
add_subdirectory("${GHC_DIR}/lib/libchdr" libchdr EXCLUDE_FROM_ALL)
target_include_directories(miniz INTERFACE "${GHC_DIR}/lib/libchdr/deps/miniz-3.1.2")

# MPEG-2 for the movies: libmpeg2's portable C.
FetchContent_Declare(libmpeg2
    GIT_REPOSITORY https://code.videolan.org/videolan/libmpeg2.git
    GIT_TAG 946bf4b518aacc224f845e73708f99e394744499)
FetchContent_MakeAvailable(libmpeg2)
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/libmpeg2/config.h"
    CONTENT "#define ATTRIBUTE_ALIGNED_MAX 64\n#define HAVE_BUILTIN_EXPECT 1\n")
add_library(mpeg2 STATIC)
foreach(source alloc cpu_accel cpu_state decode header idct motion_comp slice)
    target_sources(mpeg2 PRIVATE "${libmpeg2_SOURCE_DIR}/libmpeg2/${source}.c")
endforeach()
target_include_directories(mpeg2 SYSTEM PUBLIC "${libmpeg2_SOURCE_DIR}/include")
target_include_directories(mpeg2 PRIVATE "${CMAKE_BINARY_DIR}/libmpeg2")
set_target_properties(mpeg2 PROPERTIES C_STANDARD 99)

# Ogg Vorbis (360 GH2's .mogg) and Opus (custom songs).
FetchContent_Declare(ogg
    GIT_REPOSITORY https://github.com/xiph/ogg.git
    GIT_TAG e1774cd77f471443541596e09078e78fdc342e4f # v1.3.5
    SOURCE_SUBDIR none)
FetchContent_Declare(vorbis
    GIT_REPOSITORY https://github.com/xiph/vorbis.git
    GIT_TAG 0657aee69dec8508a0011f47f3b69d7538e9d262 # v1.3.7
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(ogg vorbis)
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/ogg/ogg/config_types.h"
    CONTENT "#ifndef __CONFIG_TYPES_H__\n#define __CONFIG_TYPES_H__\n#include <stdint.h>\n\
typedef int16_t ogg_int16_t;\ntypedef uint16_t ogg_uint16_t;\ntypedef int32_t ogg_int32_t;\n\
typedef uint32_t ogg_uint32_t;\ntypedef int64_t ogg_int64_t;\ntypedef uint64_t ogg_uint64_t;\n#endif\n")
add_library(vorbisfile STATIC)
target_sources(vorbisfile PRIVATE "${ogg_SOURCE_DIR}/src/bitwise.c" "${ogg_SOURCE_DIR}/src/framing.c")
foreach(source mdct smallft block envelope window lsp lpc analysis synthesis psy info floor1 floor0
        res0 mapping0 registry codebook sharedbook lookup bitrate vorbisfile)
    target_sources(vorbisfile PRIVATE "${vorbis_SOURCE_DIR}/lib/${source}.c")
endforeach()
target_include_directories(vorbisfile SYSTEM PUBLIC
    "${ogg_SOURCE_DIR}/include" "${CMAKE_BINARY_DIR}/ogg" "${vorbis_SOURCE_DIR}/include")
target_include_directories(vorbisfile PRIVATE "${vorbis_SOURCE_DIR}/lib")
set_target_properties(vorbisfile PROPERTIES C_STANDARD 99)

FetchContent_Declare(opus
    GIT_REPOSITORY https://github.com/xiph/opus.git
    GIT_TAG 5ec2f3c915d0529b94a3a302969c673531654824) # v1.5.2
FetchContent_Declare(opusfile
    GIT_REPOSITORY https://github.com/xiph/opusfile.git
    GIT_TAG a55c164e9891a9326188b7d4d216ec9a88373739 # v0.12
    SOURCE_SUBDIR none)
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(opus opusfile)
add_library(opusfile STATIC)
foreach(source info internal opusfile stream)
    target_sources(opusfile PRIVATE "${opusfile_SOURCE_DIR}/src/${source}.c")
endforeach()
target_include_directories(opusfile SYSTEM PUBLIC "${opusfile_SOURCE_DIR}/include")
target_link_libraries(opusfile PUBLIC opus vorbisfile)
set_target_properties(opusfile PROPERTIES C_STANDARD 99)

# Time-stretching for song speeds, header-only.
FetchContent_Declare(signalsmith-linear
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/linear.git
    GIT_TAG 7bb1c8f36794d6980080ce817c91f8da8fe56a66) # 0.6.6
FetchContent_Declare(signalsmith-stretch
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
    GIT_TAG 88061fd4eda56a2353c5d65c74aa3f4ccf76f9da) # 1.4.0
FetchContent_MakeAvailable(signalsmith-linear signalsmith-stretch)

# stb_truetype for the venue posters, header-only.
FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG 2c980bb59875b0d32144a71867fbdebb2f77cd20)
FetchContent_MakeAvailable(stb)
