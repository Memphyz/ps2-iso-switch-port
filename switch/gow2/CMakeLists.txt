# God of War II on the Switch: the runtime of upstream/Tobiichi-Port with
# upstream/gow-native-pc's patches, built for AArch64 with devkitA64.
#
# The patched runtime is the one the PC pipeline fetches into
# build/gow2-pc/engine/runtime (docs/jogos/god-of-war-2/build.md); the source
# lists are read from its own CMake files, so a new patch set brings its new
# files along.
#
#   cmake -G Ninja -S switch/gow2 -B build/gow2-nx \
#     -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake
#   ninja -C build/gow2-nx
cmake_minimum_required(VERSION 3.20)
project(gow_nx C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_USE_RESPONSE_FILE_FOR_OBJECTS ON)

get_filename_component(REPO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
# A copy of switch/gow (God of War) with God of War II's parts: the first
# port is stable and needs no new build. The PC tree is build/gow2-pc
# (docs/jogos/god-of-war-2/build.md).
set(GOW_PC_TREE "${REPO_DIR}/build/gow2-pc")
set(GOW_GAME_NAME "God of War II")
set(GOW_GAME_DEFINES GOW_GAME_ELF="SCUS_974.81" GOW_DATA_DIR="sdmc:/switch/gow2" GOW_FRAME_PC="0x14E380")
set(GOW_RUNTIME_DIR "${GOW_PC_TREE}/engine/runtime" CACHE PATH
    "Tobiichi-Port with gow-native-pc's patches applied (the PC pipeline's fetch stage)")
set(PS2X_DIR "${GOW_RUNTIME_DIR}/PS2Recomp")
set(PS2X_RUNTIME_DIR "${PS2X_DIR}/ps2xRuntime")
if(NOT EXISTS "${PS2X_RUNTIME_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "no patched runtime at ${GOW_RUNTIME_DIR}: run the PC pipeline's fetch stage first")
endif()

# The Switch's own runtime patches (switch/gow/patches), over gow-native-pc's,
# applied here once: a patch that already applies in reverse is in place.
# The fetch stage rewrites the runtime, and the next configure applies them
# again. Last resort only (CLAUDE.md): what a wrap or a hook can do stays in
# switch/gow/src.
find_package(Git REQUIRED)
file(GLOB GOW_SWITCH_PATCHES "${CMAKE_CURRENT_SOURCE_DIR}/patches/*.patch")
list(SORT GOW_SWITCH_PATCHES)
# Patches may touch the same lines, so each is checked under the ones over it:
# a copy of the files they touch is taken back patch by patch, from the last.
# Some upstream files have CRLF line ends: whitespace is ignored.
set(GOW_PATCH_CHECK "${CMAKE_CURRENT_BINARY_DIR}/patch-check")
file(REMOVE_RECURSE "${GOW_PATCH_CHECK}")
file(MAKE_DIRECTORY "${GOW_PATCH_CHECK}")
execute_process(COMMAND "${GIT_EXECUTABLE}" init -q . WORKING_DIRECTORY "${GOW_PATCH_CHECK}")
foreach(patch IN LISTS GOW_SWITCH_PATCHES)
    file(STRINGS "${patch}" touched REGEX "^\\+\\+\\+ b/")
    foreach(line IN LISTS touched)
        string(REGEX REPLACE "^\\+\\+\\+ b/([^\t]+).*$" "\\1" name "${line}")
        if(EXISTS "${GOW_RUNTIME_DIR}/${name}")
            configure_file("${GOW_RUNTIME_DIR}/${name}" "${GOW_PATCH_CHECK}/${name}" COPYONLY)
        endif()
    endforeach()
endforeach()
set(GOW_PATCHES_TO_APPLY "")
list(REVERSE GOW_SWITCH_PATCHES)
foreach(patch IN LISTS GOW_SWITCH_PATCHES)
    execute_process(COMMAND "${GIT_EXECUTABLE}" apply --ignore-whitespace --reverse "${patch}"
        WORKING_DIRECTORY "${GOW_PATCH_CHECK}" RESULT_VARIABLE missing OUTPUT_QUIET ERROR_QUIET)
    if(missing)
        list(PREPEND GOW_PATCHES_TO_APPLY "${patch}")
    endif()
endforeach()
foreach(patch IN LISTS GOW_PATCHES_TO_APPLY)
    execute_process(COMMAND "${GIT_EXECUTABLE}" apply --ignore-whitespace "${patch}"
        WORKING_DIRECTORY "${GOW_RUNTIME_DIR}" RESULT_VARIABLE failed ERROR_VARIABLE why)
    if(failed)
        message(FATAL_ERROR "switch patch ${patch} does not apply to ${GOW_RUNTIME_DIR}:\n${why}")
    endif()
    message(STATUS "applied ${patch}")
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${GOW_SWITCH_PATCHES})

include(FetchContent)
FetchContent_Declare(sse2neon
    GIT_REPOSITORY https://github.com/DLTcollab/sse2neon.git
    GIT_TAG v1.9.1
    GIT_SHALLOW TRUE)
# raylib's header only: the runtime's window, pad and sound calls are
# implemented for the Switch in switch/gow/src.
FetchContent_Declare(raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 5.5
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR none)
# xxHash, header only (texture-pack names in gs_hw_backend.cpp), as upstream.
FetchContent_Declare(xxhash
    GIT_REPOSITORY https://github.com/Cyan4973/xxHash.git
    GIT_TAG v0.8.3
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(sse2neon raylib xxhash)

add_compile_options(-march=armv8-a+crc+crypto -mtune=cortex-a57 -fPIE)
# The frame pointer is only for the sampling profiler (gow_nx_profile.cpp walks
# the x29 chain); without it GCC has one more register. GOW_FRAME_POINTER=OFF
# for the build that becomes the NSP; GOW_NX_PROFILE=1 then names only the
# sampled function, not its callers.
option(GOW_FRAME_POINTER "keep the frame pointer for the profiler" ON)
if(GOW_FRAME_POINTER)
    add_compile_options(-fno-omit-frame-pointer)
else()
    add_compile_options(-fomit-frame-pointer)
endif()
# The semantics upstream builds the runtime and the game with (PS2Recomp's
# CMakeLists.txt and gow-native-pc's tools/pipeline/modules/game.ps1):
# - -ffp-contract=off: GCC fuses a*b+c into one FMA by default, but the VU's
#   FMAC and the EE's FPU round the product and the sum apart; fused, the
#   results differ from the PS2's (and from the PC build's).
# - -fwrapv: guest integer arithmetic wraps, as on the MIPS.
# - -fno-strict-aliasing: the runtime reads guest memory through casts.
# - -O3, as upstream's Release.
add_compile_options(-O3 -ffp-contract=off -fwrapv -fno-strict-aliasing -fno-math-errno -fno-trapping-math)
add_compile_definitions(USE_SSE2NEON PLATFORM_SWITCH)

# Profile-guided optimisation (docs/guia/09-desempenho.md). GOW_PGO=generate
# builds an instrumented game that writes its counters to sdmc:/gow2pgo when
# GOW_PGO_DUMP_SECS (env.txt) runs out; GOW_PGO=use builds the normal game
# optimised from the .gcda files copied to GOW_PGO_DIR. GCC names a counter
# file after the object path: -fprofile-prefix-path drops the build folder
# (in the form GCC's getpwd gives on Windows, C:\...) so that two build
# folders share the names.
set(GOW_PGO "" CACHE STRING "Profile-guided build: empty, generate or use")
set(GOW_PGO_DIR "${REPO_DIR}/build/gow2-pgo-data" CACHE PATH "The .gcda files GOW_PGO=use reads")
if(GOW_PGO)
    string(REGEX REPLACE "^/([a-zA-Z])/" "\\1:/" gow_pgo_prefix "${CMAKE_BINARY_DIR}")
    string(REPLACE "/" "\\" gow_pgo_prefix "${gow_pgo_prefix}")
    # GCC compares the prefix case-sensitively, and its getpwd gives "C:".
    string(SUBSTRING "${gow_pgo_prefix}" 0 1 gow_pgo_drive)
    string(TOUPPER "${gow_pgo_drive}" gow_pgo_drive)
    string(SUBSTRING "${gow_pgo_prefix}" 1 -1 gow_pgo_rest)
    set(gow_pgo_prefix "${gow_pgo_drive}${gow_pgo_rest}")
    if(GOW_PGO STREQUAL "generate")
        # -fno-profile-values: libgcov's indirect-call profiler keeps its state in
        # thread-local variables, which crash (data abort in
        # __gcov_indirect_call_profiler_body) under this build's TLS model
        # (-mtp=soft, local-exec). Arc counts only.
        add_compile_options("-fprofile-generate=sdmc:/gow2pgo" "-fprofile-prefix-path=${gow_pgo_prefix}" -fno-profile-values)
        add_compile_definitions(GOW_PGO_GENERATE)
        add_link_options(-fprofile-generate)
    elseif(GOW_PGO STREQUAL "use")
        # -fprofile-correction: the counters are not atomic and the threads race
        # on them, so some edges come out inconsistent ("corrupted profile info");
        # without it the build stops on those files
        string(REGEX REPLACE "^/([a-zA-Z])/" "\\1:/" gow_pgo_dir "${GOW_PGO_DIR}")
        add_compile_options("-fprofile-use=${gow_pgo_dir}" "-fprofile-prefix-path=${gow_pgo_prefix}"
            -fprofile-partial-training -fprofile-correction -Wno-missing-profile -Wno-coverage-mismatch)
    else()
        message(FATAL_ERROR "GOW_PGO must be empty, generate or use (got '${GOW_PGO}')")
    endif()
    message(STATUS "GoW PGO: ${GOW_PGO} (prefix ${gow_pgo_prefix})")
endif()

# A source list from an upstream CMake file: the .cpp/.c paths between
# `begin` and the first `)` after it, made absolute. Stops when the anchor
# moved, naming it.
function(gow_upstream_sources out file begin base)
    file(READ "${file}" text)
    # Comments carry words like "(no-emulation step 5)": drop them before looking for the closing parenthesis.
    string(REGEX REPLACE "#[^\n]*" "" text "${text}")
    string(FIND "${text}" "${begin}" from)
    if(from EQUAL -1)
        message(FATAL_ERROR "${file}: no '${begin}'; switch/gow/CMakeLists.txt needs updating")
    endif()
    string(SUBSTRING "${text}" ${from} -1 rest)
    string(FIND "${rest}" ")" to)
    string(SUBSTRING "${rest}" 0 ${to} block)
    string(REGEX MATCHALL "[A-Za-z0-9_/.-]+\\.(cpp|c)" names "${block}")
    set(paths "")
    foreach(name IN LISTS names)
        list(APPEND paths "${base}/${name}")
    endforeach()
    set(${out} "${paths}" PARENT_SCOPE)
endfunction()

# Windows-only units, and the desktop debug panel.
set(GOW_SKIP_SOURCES ps2_pad_rumble_win.cpp ps2_debug_panel.cpp)
function(gow_drop_skipped listvar)
    set(kept "")
    foreach(path IN LISTS ${listvar})
        get_filename_component(name "${path}" NAME)
        if(NOT name IN_LIST GOW_SKIP_SOURCES)
            list(APPEND kept "${path}")
        endif()
    endforeach()
    set(${listvar} "${kept}" PARENT_SCOPE)
endfunction()

# The IOP: the virtual IOP kernel and modules, and the native IRX code.
gow_upstream_sources(GOW_IOP_SOURCES "${PS2X_DIR}/ps2xIOP/CMakeLists.txt" "add_library(ps2_iop STATIC"
    "${PS2X_DIR}/ps2xIOP")
file(GLOB GOW_IOP_NATIVE_SOURCES CONFIGURE_DEPENDS "${PS2X_DIR}/ps2xIOP/src/native/iopn_*.cpp")
if(NOT EXISTS "${PS2X_DIR}/ps2xIOP/src/native/iopn_registry.cpp")
    list(APPEND GOW_IOP_NATIVE_SOURCES "${PS2X_DIR}/ps2xIOP/src/native/iop_native_none.cpp")
endif()
add_library(ps2_iop STATIC ${GOW_IOP_SOURCES} ${GOW_IOP_NATIVE_SOURCES}
    "${PS2X_DIR}/ps2xIOP/src/native/iop_native_overrides.cpp")
target_include_directories(ps2_iop
    PUBLIC "${PS2X_DIR}/ps2xIOP/include"
    PRIVATE "${PS2X_DIR}/ps2xIOP/src")
target_include_directories(ps2_iop SYSTEM PUBLIC "${sse2neon_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/compat")
target_compile_options(ps2_iop PRIVATE "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/compat/prelude.h")

# MPEG video, portable C.
gow_upstream_sources(GOW_MPEG2_SOURCES "${PS2X_RUNTIME_DIR}/CMakeLists.txt" "add_library(libmpeg2 STATIC"
    "${PS2X_RUNTIME_DIR}")
add_library(libmpeg2 STATIC ${GOW_MPEG2_SOURCES})
target_include_directories(libmpeg2 PUBLIC "${PS2X_RUNTIME_DIR}/third_party/libmpeg2")
target_compile_options(libmpeg2 PRIVATE -w)

# The EE runtime, the GS renderer (GL), VIF and VU1.
gow_upstream_sources(GOW_RUNTIME_SOURCES "${PS2X_RUNTIME_DIR}/CMakeLists.txt" "add_library(ps2_runtime STATIC"
    "${PS2X_RUNTIME_DIR}")
file(GLOB_RECURSE GOW_KERNEL_SOURCES CONFIGURE_DEPENDS "${PS2X_RUNTIME_DIR}/src/lib/Kernel/*.cpp")
list(APPEND GOW_RUNTIME_SOURCES ${GOW_KERNEL_SOURCES})
gow_drop_skipped(GOW_RUNTIME_SOURCES)
list(LENGTH GOW_RUNTIME_SOURCES GOW_RUNTIME_SOURCE_COUNT)
if(GOW_RUNTIME_SOURCE_COUNT LESS 50)
    message(FATAL_ERROR "only ${GOW_RUNTIME_SOURCE_COUNT} runtime sources found: the upstream list moved")
endif()
message(STATUS "GoW runtime: ${GOW_RUNTIME_SOURCE_COUNT} sources")

add_library(ps2_runtime STATIC ${GOW_RUNTIME_SOURCES}
    "${CMAKE_CURRENT_SOURCE_DIR}/src/nx_compat.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/glfw_egl.cpp")
# switch/gow/compat: <xmmintrin.h> and friends on sse2neon, <GLFW/glfw3.h> on EGL.
target_include_directories(ps2_runtime PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/compat")
target_compile_options(ps2_runtime PUBLIC "$<$<COMPILE_LANGUAGE:C,CXX>:SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/compat/prelude.h>")
target_include_directories(ps2_runtime PUBLIC
    "${PS2X_RUNTIME_DIR}/include"
    "${PS2X_RUNTIME_DIR}/src/lib"
    "${PS2X_RUNTIME_DIR}/src/lib/Kernel"
    "${PS2X_RUNTIME_DIR}/src/lib/ee_ref"
    "${raylib_SOURCE_DIR}/src"
    "${xxhash_SOURCE_DIR}")
target_include_directories(ps2_runtime SYSTEM PUBLIC
    "${sse2neon_SOURCE_DIR}"
    "${DEVKITPRO}/portlibs/switch/include")
target_compile_definitions(ps2_runtime
    PUBLIC PS2X_ENABLE_IOP_RPC_TRACE=0
    PRIVATE PS2X_HAS_FFMPEG=0)
target_link_libraries(ps2_runtime PUBLIC ps2_iop libmpeg2)

# Two files upstream's CMakeLists.txt embeds in the runtime as byte arrays,
# the same way here: the game profile's start-up artwork and the icon font.
function(gow_embed target file symbol size_symbol)
    set(cpp "${CMAKE_CURRENT_BINARY_DIR}/${symbol}.cpp")
    if(EXISTS "${file}")
        file(READ "${file}" hex HEX)
        string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
        set(content "#include <cstddef>\nextern const unsigned char ${symbol}[] = {${bytes}};\nextern const std::size_t ${size_symbol} = sizeof(${symbol});\n")
    else()
        set(content "#include <cstddef>\nextern const unsigned char ${symbol}[] = {0};\nextern const std::size_t ${size_symbol} = 0;\n")
    endif()
    file(CONFIGURE OUTPUT "${cpp}" CONTENT "${content}" @ONLY)
    target_sources(${target} PRIVATE "${cpp}")
endfunction()
gow_embed(ps2_runtime "${GOW_RUNTIME_DIR}/../../games/gow1/assets/ratone/ratone-original-corrected.png"
    gowBrandImage gowBrandImageSize)
gow_embed(ps2_runtime "${GOW_RUNTIME_DIR}/assets/fuentes/Cinzel.ttf" gowFuenteIconos gowFuenteIconosTam)

# SDL3: devkitPro's port onto 3.4, the same commit as the GH build
# (switch/cmake/deps.cmake, where the precompiled-header note is explained).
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
set_target_properties(SDL3-static PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)
target_compile_options(SDL3-static PRIVATE "$<$<COMPILE_LANGUAGE:C>:SHELL:-include SDL_internal.h>")

# raylib 5.5 itself on its SDL platform (SDL3 on the Switch) with the GL 3.3
# renderer: window, input, shapes, textures, text. Its audio module
# (miniaudio) has no Switch backend; the runtime's audio calls are
# implemented over SDL3 in switch/gow/src/raylib_nx.cpp instead.
set(RAYLIB_SRC "${raylib_SOURCE_DIR}/src")
add_library(raylib_nx STATIC
    "${RAYLIB_SRC}/rcore.c"
    "${RAYLIB_SRC}/rshapes.c"
    "${RAYLIB_SRC}/rtextures.c"
    "${RAYLIB_SRC}/rtext.c"
    "${RAYLIB_SRC}/utils.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/raylib_nx.cpp")
target_compile_definitions(raylib_nx PUBLIC PLATFORM_DESKTOP_SDL GRAPHICS_API_OPENGL_33)
target_include_directories(raylib_nx PUBLIC "${RAYLIB_SRC}")
# raylib includes "SDL.h" without the SDL3/ prefix.
target_include_directories(raylib_nx PRIVATE "${sdl3_SOURCE_DIR}/include/SDL3")
target_compile_options(raylib_nx PRIVATE -w)
target_link_libraries(raylib_nx PUBLIC SDL3::SDL3-static)
target_link_libraries(ps2_runtime PUBLIC raylib_nx)

# GL on EGL, for the GS renderer (switch/gow/src/glfw_egl.cpp).
target_include_directories(ps2_runtime SYSTEM PUBLIC "${DEVKITPRO}/portlibs/switch/include")
target_link_directories(ps2_runtime PUBLIC "${DEVKITPRO}/portlibs/switch/lib")
target_link_libraries(ps2_runtime PUBLIC EGL glapi drm_nouveau)

# The precompiled VU1 code the PC build generates from the recorded
# microcode (vu1n_part*.cpp, vu1n_fast*.cpp, tools/vu1/vu1n_gen.py). Without
# it the VU1 runs in the interpreter.
set(GOW_VU1N_DIR "" CACHE PATH "Generated VU1 native code (the PC build's vu1n_generado folder)")
set(GOW_VU1N_SOURCES "")
if(GOW_VU1N_DIR)
    file(GLOB GOW_VU1N_SOURCES CONFIGURE_DEPENDS "${GOW_VU1N_DIR}/vu1n_*.cpp")
    list(LENGTH GOW_VU1N_SOURCES GOW_VU1N_COUNT)
    message(STATUS "VU1 native code: ${GOW_VU1N_COUNT} files from ${GOW_VU1N_DIR}")
endif()
# Regions: the same blocks, joined along their loops (switch/gow/tools/vu1_regions.py,
# vu1n-regions.patch). Used over GOW_VU1N_DIR's blocks, never instead of them.
set(GOW_VU1N_REGION_DIR "" CACHE PATH "Generated VU1 regions (vu1_regions.py's output folder)")
if(GOW_VU1N_REGION_DIR)
    file(GLOB GOW_VU1N_REGION_SOURCES CONFIGURE_DEPENDS "${GOW_VU1N_REGION_DIR}/vu1n_region*.cpp")
    list(APPEND GOW_VU1N_SOURCES ${GOW_VU1N_REGION_SOURCES})
endif()

# VU1 benchmark: upstream's isolated task replay (gow-native-pc
# tools/test/vu1_tasks.cpp) on the console. Arguments as on the PC:
#   --replay <corpus> [hybrid|exact] [repetitions]
set(GOW_PC_DIR "${GOW_RUNTIME_DIR}/../..")
add_executable(gow_vu1_tasks EXCLUDE_FROM_ALL "${GOW_PC_DIR}/tools/test/vu1_tasks.cpp" ${GOW_VU1N_SOURCES}
    "${CMAKE_CURRENT_SOURCE_DIR}/src/nx_bench_clock.cpp")
target_link_libraries(gow_vu1_tasks PRIVATE ps2_runtime)
if(GOW_VU1N_SOURCES)
    target_include_directories(gow_vu1_tasks PRIVATE "${PS2X_RUNTIME_DIR}/src/lib/vu")
endif()
nx_generate_nacp(gow_vu1_tasks.nacp NAME "GoW VU1 bench" AUTHOR "ps2-iso-switch-port" VERSION "0.0.1")
# The bench does not link the GS shader variants, so it is built by name only.

# The game: the generated C++ and the overrides the PC pipeline's sync stage
# put in the runner folder. In unity batches, as upstream builds it, through
# the GH build's helper (switch/cmake/unity.cmake): CMake's own UNITY_BUILD
# writes /c/... paths under MSYS2, which devkitA64's GCC cannot open.
# register_functions.cpp is one huge constructor that fills the address
# table: unoptimised, as for GH (GCC takes over 20 minutes to optimise it).
include("${REPO_DIR}/switch/cmake/unity.cmake")
file(GLOB GOW_RUNNER_SOURCES CONFIGURE_DEPENDS "${PS2X_RUNTIME_DIR}/src/runner/*.cpp")
set(GOW_REGISTER_SOURCE "${PS2X_RUNTIME_DIR}/src/runner/register_functions.cpp")
list(REMOVE_ITEM GOW_RUNNER_SOURCES "${GOW_REGISTER_SOURCE}")
# Their function-local statics are getenv settings and counters (idempotent) or
# registries filled before main: the guard (an acquire load each) ran tens of
# thousands of times per second in the VU1 thread.
set_source_files_properties("${PS2X_RUNTIME_DIR}/src/lib/vu/ps2_vu1_core.cpp"
    "${PS2X_RUNTIME_DIR}/src/lib/ps2_vif1_interpreter.cpp" PROPERTIES COMPILE_OPTIONS "-fno-threadsafe-statics")

set_source_files_properties("${GOW_REGISTER_SOURCE}" PROPERTIES COMPILE_OPTIONS "-O0")
list(LENGTH GOW_RUNNER_SOURCES GOW_RUNNER_SOURCE_COUNT)
message(STATUS "GoW game code: ${GOW_RUNNER_SOURCE_COUNT} sources + register_functions.cpp")
ghc_unity_batches(GOW_GAME_BATCHES 32 ${GOW_RUNNER_SOURCES})
add_library(gow_game STATIC ${GOW_GAME_BATCHES} "${GOW_REGISTER_SOURCE}")
target_link_libraries(gow_game PRIVATE ps2_runtime)
target_include_directories(gow_game PRIVATE "${PS2X_RUNTIME_DIR}/src/runner")

# The older compiled-VU1 path (tools/vu1/generar_vu1.cpp's programa*.cpp),
# generated by the PC build next to vu1n_generado. Optional, as there.
set(GOW_VU1_PROGRAM_DIR "" CACHE PATH "Generated VU1 programs (the PC build's vu1_generado folder)")
set(GOW_VU1_PROGRAM_SOURCES "")
if(GOW_VU1_PROGRAM_DIR)
    file(GLOB GOW_VU1_PROGRAM_SOURCES CONFIGURE_DEPENDS "${GOW_VU1_PROGRAM_DIR}/programa*.cpp")
endif()

# Wraps of the generated code, by God of War II's own addresses.
set(GOW_GAME_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/frame_cap.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/pool_watch.cpp")
set(GOW_GAME_WRAPS
    _Z21FUN_00186d38_0x186d38PhP12R5900ContextP10PS2Runtime
    _Z21FUN_0018ad10_0x18ad10PhP12R5900ContextP10PS2Runtime
    _Z21FUN_0014ae10_0x14ae10PhP12R5900ContextP10PS2Runtime)

# The game executable: upstream's main, the game code, the precompiled VU1
# code, and the Switch's start-up (switch/gow/src/gow_nx_startup.cpp) and
# thread placement (the GH build's switch/src/nx_threads.cpp: 4 MB stacks,
# worker threads on cores 1-2).
add_executable(gow
    "${PS2X_RUNTIME_DIR}/src/main.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/gow_nx_startup.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/gow_nx_paths.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/gl_lock.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/gs_readback.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/fsr1_scaler.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/dynamic_scale.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/gs_upload.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/audio_jitter.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/gl_state_cache.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/gs_shader_variants.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/gow_nx_io.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/gow_nx_busy.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/present_on_flip.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/gow_nx_profile.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/gl_lock_thunks.S"
    "${REPO_DIR}/switch/src/nx_threads.cpp"
    "${REPO_DIR}/switch/src/nx_audren_watchdog.cpp"
    "${REPO_DIR}/switch/src/nx_malloc.cpp"
    "${REPO_DIR}/switch/src/nx_paths.cpp"
    "${REPO_DIR}/switch/src/nx_posix.c"
    ${GOW_GAME_SOURCES}
    ${GOW_VU1N_SOURCES}
    ${GOW_VU1_PROGRAM_SOURCES})
target_include_directories(gow PRIVATE "${PS2X_RUNTIME_DIR}/src/lib/vu" "${REPO_DIR}/switch/src") 
target_include_directories(gow SYSTEM PRIVATE "${sdl3_SOURCE_DIR}/include" "${DEVKITPRO}/portlibs/switch/include")
# The game code and the runtime refer to each other (the address table is
# in register_functions.cpp, the runtime reads it): one group, rescanned.
target_link_libraries(gow PRIVATE -Wl,--start-group gow_game ps2_runtime -Wl,--end-group)
# gow_nx_paths.cpp takes the call to PS2Runtime::loadELF (memory cards to the SD).
# From the GH build: std::filesystem::absolute that keeps romfs:/ and sdmc:/
# paths (switch/src/nx_paths.cpp); getcwd without the device name, rename over
# a file, pthread_detach (switch/src/nx_posix.c).
target_link_options(gow PRIVATE -Wl,--wrap=pthread_create
    -Wl,--wrap=_ZNSt10filesystem8absoluteERKNS_7__cxx114pathERSt10error_code
    -Wl,--wrap=getcwd -Wl,--wrap=rename -Wl,--wrap=pthread_detach
    # gl_lock.cpp: one GL call at a time across threads (nouveau of Mesa 20.1).
    -Wl,--wrap=SDL_GL_GetProcAddress -Wl,--wrap=eglMakeCurrent -Wl,--wrap=eglSwapBuffers -Wl,--wrap=eglSwapInterval
    -Wl,--wrap=eglCreateContext -Wl,--wrap=eglDestroyContext -Wl,--wrap=nvFenceWait -Wl,--wrap=nwindowDequeueBuffer -Wl,--wrap=_ZN2GS26latchHostPresentationFrameEv -Wl,--wrap=_ZNK2GS22usesSharedPresentationEv
    -Wl,--wrap=LoadShaderFromMemory -Wl,--wrap=_ZN18GSHostPresentation11renderFrameER2GSmRKSt8functionIFvvEE
    -Wl,--wrap=_ZN10PS2Runtime7loadELFERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE
    -Wl,--wrap=_ZN4ps2x3iop12IopSubsystem10drainAudioEPsmm
    -Wl,--wrap=fsStorageRead -Wl,--wrap=fsFileRead -Wl,--wrap=audrvVoiceAddWaveBuf -Wl,--wrap=audrenWaitFrame
    # From the GH build: small blocks from size classes in front of newlib's
    # malloc (switch/src/nx_malloc.cpp). The EE scheduler builds a std::deque
    # on every pass, and the threads met on newlib's one lock.
    -Wl,--wrap=_malloc_r -Wl,--wrap=_free_r -Wl,--wrap=_realloc_r -Wl,--wrap=_calloc_r
    -Wl,--wrap=_memalign_r -Wl,--wrap=_malloc_usable_size_r)
target_compile_definitions(gow PRIVATE ${GOW_GAME_DEFINES})
foreach(name IN LISTS GOW_GAME_WRAPS)
    target_link_options(gow PRIVATE "-Wl,--wrap=${name}")
endforeach()
if(GOW_PGO STREQUAL "generate")
    # libgcov joins the folder and the file name with the host's '\', which
    # the SD's FAT refuses: gow_pgo.cpp turns it into '/' (and dumps on time).
    target_sources(gow PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/gow_pgo.cpp")
    # Code that runs before the main thread's TLS is set up (the allocator from
    # newlib's start-up on, the start-up itself) stays uninstrumented: with it
    # instrumented the build hung on a black screen before userAppInit.
    set_source_files_properties(
        "${CMAKE_CURRENT_SOURCE_DIR}/src/gow_pgo.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/gow_nx_startup.cpp"
        "${REPO_DIR}/switch/src/nx_threads.cpp"
        "${REPO_DIR}/switch/src/nx_malloc.cpp"
        "${REPO_DIR}/switch/src/nx_paths.cpp"
        "${REPO_DIR}/switch/src/nx_posix.c"
        PROPERTIES COMPILE_OPTIONS "-fno-profile-arcs;-fno-profile-values;-fno-test-coverage")
    target_link_options(gow PRIVATE -Wl,--wrap=fopen)
endif()
nx_generate_nacp(gow.nacp NAME "${GOW_GAME_NAME}" AUTHOR "ps2-iso-switch-port" VERSION "0.1.0")
nx_create_nro(gow NACP gow.nacp)
