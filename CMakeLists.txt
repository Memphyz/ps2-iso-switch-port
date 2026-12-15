cmake_minimum_required(VERSION 3.25)

# The Switch build of GH Classic. Configure with devkitPro's toolchain:
#   cmake -S . -B build/switch -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
# upstream/GHClassic stays untouched; what the Switch needs lives in switch/.

project(GHClassicNX LANGUAGES C CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    message(FATAL_ERROR "Configure with $DEVKITPRO/cmake/Switch.cmake as the toolchain file")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# The game links ~400 objects: past Windows' 32k command line, so the linker
# reads them from a response file. Not CMAKE_NINJA_FORCE_RESPONSE_FILE: that
# moves every compile's flags into one too, /c/... include paths and all,
# which devkitA64's GCC cannot open.
set(CMAKE_CXX_USE_RESPONSE_FILE_FOR_OBJECTS ON)

set(GHC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/upstream/GHClassic")
set(PS2X_DIR "${GHC_DIR}/lib/PS2Recomp")
set(PS2X_RUNTIME_DIR "${PS2X_DIR}/ps2xRuntime")

# Same as upstream: a dev unit's 128MB of EE RAM.
set(PS2X_EE_RAM_MB 128)

include(FetchContent)

# SSE intrinsics in the runtime and the generated code, on NEON.
FetchContent_Declare(sse2neon
    GIT_REPOSITORY https://github.com/DLTcollab/sse2neon.git
    GIT_TAG v1.9.1
    GIT_SHALLOW TRUE)
# raylib's header only, for now: the runtime includes it for types and a few
# calls, which switch/ provides.
FetchContent_Declare(raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 5.5
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(sse2neon raylib)

# Cortex-A57: armv8-a with crc and crypto.
add_compile_options(-march=armv8-a+crc+crypto -mtune=cortex-a57 -fPIE)
# Frame records on every function, for switch/src/nx_profile.cpp to walk
# the game thread's callers by (costs one register).
add_compile_options(-fno-omit-frame-pointer)
add_compile_definitions(USE_SSE2NEON PLATFORM_SWITCH)

include(switch/cmake/deps.cmake)

# The IOP: R3000A modules, the virtual IOP kernel.
add_library(ps2_iop STATIC
    ${PS2X_DIR}/ps2xIOP/src/ps2_path.cpp
    ${PS2X_DIR}/ps2xIOP/src/iop_module_manager.cpp
    ${PS2X_DIR}/ps2xIOP/src/iop_subsystem.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/iop_emulator.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/core/iop_cpu.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/core/iop_kernel.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/core/iop_memory.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/services/iop_module_loader.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/services/iop_rpc.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/imports/iop_cdvd.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/imports/iop_heaplib.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/imports/iop_imports.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/imports/iop_intrman.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/imports/iop_ioman.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/imports/iop_loadcore.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/imports/iop_stdio.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/imports/iop_sysclib.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/imports/iop_sysmem.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/imports/iop_timrman.cpp
    ${PS2X_DIR}/ps2xIOP/src/emulator/imports/iop_vblank.cpp
    ${PS2X_DIR}/ps2xIOP/src/modules/dbcman.cpp
    ${PS2X_DIR}/ps2xIOP/src/modules/libsd.cpp
    ${PS2X_DIR}/ps2xIOP/src/modules/mcserv.cpp
)
target_include_directories(ps2_iop
    PUBLIC ${PS2X_DIR}/ps2xIOP/include
    PRIVATE ${PS2X_DIR}/ps2xIOP/src)

# The EE runtime: memory, syscalls, kernel, the GS/VIF/VU pieces it still keeps.
file(GLOB_RECURSE PS2X_KERNEL_SOURCES CONFIGURE_DEPENDS "${PS2X_RUNTIME_DIR}/src/lib/Kernel/*.cpp")
add_library(ps2_runtime STATIC
    ${PS2X_RUNTIME_DIR}/src/lib/game_overrides.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/gs/ps2_gif_arbiter.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/ps2_audio.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/ps2_audio_vag.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/ps2_disc_image.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/gs/ps2_gs_memory.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/gs/gs_frontend.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/gs/gs_cpu_backend.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/ps2_iop_host.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/ps2_memory.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/ps2_pad.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/ps2_rom_device.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/ps2_vfs.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/ps2_runtime.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/ps2_vif1_interpreter.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/vu/ps2_vu1_core.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/vu/ps2_vu1_upper.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/vu/ps2_vu1_lower.cpp
    ${PS2X_RUNTIME_DIR}/src/lib/games_database.cpp
    ${PS2X_KERNEL_SOURCES}
)
# switch/shadow first: its ps2_runtime_macros.h replaces upstream's GPR
# writes, which GCC miscompiles on AArch64 through sse2neon.
target_include_directories(ps2_runtime BEFORE PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/switch/shadow")
target_include_directories(ps2_runtime PUBLIC
    ${PS2X_RUNTIME_DIR}/include
    ${PS2X_RUNTIME_DIR}/src/lib/Kernel
    ${sse2neon_SOURCE_DIR}
    ${raylib_SOURCE_DIR}/src)
target_compile_definitions(ps2_runtime PUBLIC
    PS2X_EE_RAM_MB=${PS2X_EE_RAM_MB}
    PS2X_ENABLE_IOP_RPC_TRACE=0
    PRIVATE PS2X_HAS_FFMPEG=0 PS2X_HAS_CHD=1)
target_link_libraries(ps2_runtime PUBLIC ps2_iop PRIVATE chdr-static)

# Phase 0's probe: the runtime's memory, the CPU, exceptions, threads and the
# SD, measured on the console.
add_executable(ghc_probe switch/probe/main.cpp switch/src/nx_threads.cpp)
target_link_libraries(ghc_probe PRIVATE ps2_runtime)
target_link_options(ghc_probe PRIVATE -Wl,--wrap=pthread_create)
nx_generate_nacp(ghc_probe.nacp NAME "GHC NX probe" AUTHOR "ps2-iso-switch-port" VERSION "0.0.1")
nx_create_nro(ghc_probe NACP ghc_probe.nacp)

# The game layer: upstream's sources and embedded data (switch/cmake/upstream.cmake).
# find_package(Python3) only looks in the Switch's sysroot when cross-compiling,
# so the Windows Python is looked for where winget and python.org put it.
if(NOT Python3_EXECUTABLE)
    file(GLOB GHC_PYTHON_FOUND
        "/c/Users/*/AppData/Local/Programs/Python/Python31[1-9]/python.exe"
        "/c/Program Files/Python31[1-9]/python.exe")
    if(GHC_PYTHON_FOUND)
        list(SORT GHC_PYTHON_FOUND ORDER DESCENDING)
        list(GET GHC_PYTHON_FOUND 0 GHC_PYTHON_DEFAULT)
        # The MSYS2 CMake globs /c/...; the native tools want C:/...
        string(REGEX REPLACE "^/([a-zA-Z])/" "\\1:/" GHC_PYTHON_DEFAULT "${GHC_PYTHON_DEFAULT}")
    endif()
endif()
set(Python3_EXECUTABLE "${GHC_PYTHON_DEFAULT}" CACHE FILEPATH
    "A Python 3.11+ for upstream's build scripts")
if(NOT EXISTS "${Python3_EXECUTABLE}")
    message(FATAL_ERROR "Python 3.11+ do Windows nÃ£o encontrado. Instale (winget install --id Python.Python.3.12 --scope user) "
        "ou passe -DPython3_EXECUTABLE=C:/caminho/python.exe")
endif()
include(switch/cmake/upstream.cmake)

# Upstream's Vulkan host, which the Switch replaces.
set(GHC_VULKAN_SOURCES
    "${GHC_DIR}/src/host/vulkan_frontend.cpp"
    "${GHC_DIR}/src/host/scene_renderer.cpp"
    "${GHC_DIR}/src/host/vma.cpp")
list(REMOVE_ITEM GHC_GAME_SOURCES ${GHC_VULKAN_SOURCES})

# The recompiled game: tools/generate.py's output, from the player's disc.
set(GHC_GENERATED_DIR "${GHC_DIR}/build/recomp/output" CACHE PATH "The recompiler's generated C++")
file(GLOB GHC_GENERATED_SOURCES CONFIGURE_DEPENDS "${GHC_GENERATED_DIR}/*.cpp")

# The Switch's own: what runs before main(), and the frontend upstream's
# main.cpp makes (host/vulkan_frontend.h), without Vulkan.
set(GHC_SWITCH_SOURCES
    switch/src/nx_startup.cpp
    switch/src/nx_threads.cpp
    switch/src/host/nx_frontend.cpp
    switch/src/host/nx_gpu.cpp
    switch/src/host/nx_scene_renderer.cpp
    switch/src/raylib_nx.cpp
    switch/src/raylib_codecs.c
    switch/src/nx_posix.c
    switch/src/nx_paths.cpp
    switch/src/nx_build_id.cpp
    switch/src/nx_joystick.c
    switch/src/nx_log.cpp
    switch/src/nx_profile.cpp
    switch/src/nx_settings_watch.cpp
    switch/src/nx_diag.cpp
    switch/src/nx_disc_cache.cpp
    switch/src/nx_malloc.cpp
    switch/src/nx_ee_fast.cpp
    switch/src/nx_edition.cpp
    switch/src/host/nx_loading.cpp
    switch/src/nx_backtrace.cpp
    switch/src/nx_trace.cpp
    switch/src/nx_audren_watchdog.cpp)

# Upstream's shaders for deko3d (switch/cmake/dksh.cmake), as headers
# the renderer embeds.
find_program(GHC_UAM uam HINTS "$ENV{DEVKITPRO}/tools/bin" "C:/devkitPro/tools/bin" REQUIRED)
set(GHC_SHADER_DIR "${CMAKE_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${GHC_SHADER_DIR}")
set(GHC_SHADER_HEADERS "")
# Upstream's, then the port's own (switch/shaders: the loading screen).
set(GHC_SHADER_SOURCES "")
foreach(shader mesh.vert mesh.frag x360.vert x360.frag post.vert post.frag)
    list(APPEND GHC_SHADER_SOURCES "${GHC_DIR}/src/host/shaders/${shader}")
endforeach()
list(APPEND GHC_SHADER_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/switch/shaders/loading.vert"
    "${CMAKE_CURRENT_SOURCE_DIR}/switch/shaders/loading.frag")
foreach(source IN LISTS GHC_SHADER_SOURCES)
    get_filename_component(shader "${source}" NAME)
    string(REPLACE "." "_" stem "${shader}")
    string(REGEX REPLACE "\\.(vert|frag)$" "" name "${shader}")
    string(REGEX MATCH "(vert|frag)$" stage "${shader}")
    string(SUBSTRING "${name}" 0 1 first)
    string(TOUPPER "${first}" first)
    string(SUBSTRING "${name}" 1 -1 rest)
    string(SUBSTRING "${stage}" 0 1 stageFirst)
    string(TOUPPER "${stageFirst}" stageFirst)
    string(SUBSTRING "${stage}" 1 -1 stageRest)
    set(symbol "k${first}${rest}${stageFirst}${stageRest}Dksh")
    set(header "${GHC_SHADER_DIR}/${stem}_dksh.h")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${CMAKE_COMMAND}" -DUAM=${GHC_UAM} "-DSRC=${source}" -DSTAGE=${stage}
            "-DOUT=${header}" -DNAME=${symbol} "-DWORK=${GHC_SHADER_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/switch/cmake/dksh.cmake"
        DEPENDS "${source}" "${CMAKE_CURRENT_SOURCE_DIR}/switch/cmake/dksh.cmake"
        COMMENT "uam ${shader}")
    list(APPEND GHC_SHADER_HEADERS "${header}")
endforeach()
add_custom_target(ghc_shaders DEPENDS ${GHC_SHADER_HEADERS})

# What every game-side target compiles with. switch/src first: its headers
# shadow upstream's (host/scene_renderer.h); switch/compat stands in for what
# newlib lacks (execinfo.h, sys/utsname.h); the prelude covers GCC's
# differences from clang (switch/compat/prelude.h).
function(ghc_game_settings target)
    target_include_directories(${target} BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/switch/shadow"
        "${CMAKE_CURRENT_SOURCE_DIR}/switch/src" "${CMAKE_CURRENT_SOURCE_DIR}/switch/compat")
    target_include_directories(${target} PRIVATE "${GHC_GENERATED_DIR}" "${GHC_DIR}/src" "${GHC_DTA_DIR}"
        "${GHC_DIR}/lib/libchdr/deps/miniz-3.1.2")
    target_compile_options(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/switch/compat/prelude.h>")
    target_include_directories(${target} SYSTEM PRIVATE "${stb_SOURCE_DIR}" "${raylib_SOURCE_DIR}/src/external")
    target_compile_definitions(${target} PRIVATE GHC_RETAIL_SHA1="${GHC_RETAIL_SHA1}")
    target_link_libraries(${target} PRIVATE ps2_runtime SDL3::SDL3 miniz mpeg2 vorbisfile opusfile
        signalsmith-stretch)
endfunction()

# What upstream sets on build_info.cpp alone.
string(TIMESTAMP GHC_BUILT "%Y-%m-%d %H:%M")
set_source_files_properties("${GHC_DIR}/src/build_info.cpp" PROPERTIES COMPILE_DEFINITIONS
    "GHC_VERSION=\"nx-dev\";GHC_BUILT=\"${GHC_BUILT}\";GHC_EXPERIMENTAL=0")

if(NOT GHC_GENERATED_SOURCES)
    # No disc's code yet: the game layer compiles on its own, to check it.
    message(STATUS "No generated code in ${GHC_GENERATED_DIR}; run switch/tools/generate.py. Only ghc_layer builds.")
    set(GHC_RETAIL_SHA1 "unknown")
    add_library(ghc_layer OBJECT ${GHC_GAME_SOURCES} ${GHC_SWITCH_SOURCES})
    ghc_game_settings(ghc_layer)
    add_dependencies(ghc_layer ghc_shaders)
    target_include_directories(ghc_layer PRIVATE "${GHC_SHADER_DIR}")
    return()
endif()

# The game runs the executable off the player's disc, which must be the one
# the generated code came from (disc/disc.cpp).
file(SHA1 "${GHC_GENERATED_DIR}/../retail.elf" GHC_RETAIL_SHA1)

# Three targets, so no command line passes Windows' 32k (MSYS2's CMake thinks
# it has Linux's room and never switches to response files): the recompiled
# game and upstream's game layer as static libraries, each archived on its
# own line, and the executable linking both whole.
#
# ghc_game, the recompiled game: in unity batches as upstream builds it
# (switch/cmake/unity.cmake). register_functions.cpp fills the address table
# with ~230k assignments in one constructor (26 MB), run once at boot: GCC
# optimising a function that size takes over 20 minutes, unoptimised it is
# linear.
include(switch/cmake/unity.cmake)
set(GHC_REGISTER_SOURCE "${GHC_GENERATED_DIR}/register_functions.cpp")
list(REMOVE_ITEM GHC_GENERATED_SOURCES "${GHC_REGISTER_SOURCE}")
set_source_files_properties("${GHC_REGISTER_SOURCE}" PROPERTIES COMPILE_OPTIONS "-O0")
ghc_unity_batches(GHC_GENERATED_BATCHES 32 ${GHC_GENERATED_SOURCES})
add_library(ghc_game STATIC ${GHC_GENERATED_BATCHES} "${GHC_REGISTER_SOURCE}")
ghc_game_settings(ghc_game)

# ghc_layer, upstream's game layer (src/), each file on its own.
add_library(ghc_layer STATIC ${GHC_GAME_SOURCES})
ghc_game_settings(ghc_layer)

# ghclassic: the Switch's own and both, whole: their static constructors
# (the address table, hook registrations) are what links them in.
add_executable(ghclassic ${GHC_SWITCH_SOURCES})
ghc_game_settings(ghclassic)
add_dependencies(ghclassic ghc_shaders)
target_include_directories(ghclassic PRIVATE "${GHC_SHADER_DIR}")
# deko3dd checks every call and reports misuse through the device's debug
# callback (the log's [gpu] lines); deko3d is the release build.
# A benchmark build (switch/bench/): run as the installed GH II edition with
# this build's code put in its place through Atmosphère's exefs override, it
# keeps its data in /switch/ghc-bench, never the player's, and plays
# /switch/ghc-bench/bench/song.dta. Never for an NSP that is kept.
option(GHC_BENCH "Benchmark build: data in /switch/ghc-bench, runs the bench scenario" OFF)
if(GHC_BENCH)
    set_source_files_properties(switch/src/nx_startup.cpp switch/src/nx_edition.cpp PROPERTIES COMPILE_DEFINITIONS GHC_BENCH)
    # The scenario's stall watchdog (8 s without a UI poll) would end the
    # run in the Switch's long boot and song loads: it waits out a movie.
    target_link_options(ghclassic PRIVATE -Wl,--wrap=_ZN3gh212moviePlayingEv)
endif()
option(GHC_DEKO3D_DEBUG "Link the checked deko3d build (slower: its argument checks on every call)" OFF)
target_link_libraries(ghclassic PRIVATE $<IF:$<BOOL:${GHC_DEKO3D_DEBUG}>,deko3dd,deko3d>)
target_link_libraries(ghclassic PRIVATE -Wl,--whole-archive ghc_game ghc_layer -Wl,--no-whole-archive)
# Every thread with a desktop-sized stack (switch/src/nx_threads.cpp); paths
# without the sdmc: device name and rename over an existing file
# (switch/src/nx_posix.c); std::filesystem::absolute that keeps a device path
# (romfs:/, sdmc:/) as it is (switch/src/nx_paths.cpp).
target_link_options(ghclassic PRIVATE -Wl,--wrap=pthread_create -Wl,--wrap=getcwd -Wl,--wrap=rename
    -Wl,--wrap=_ZNSt10filesystem8absoluteERKNS_7__cxx114pathERSt10error_code
    -Wl,--wrap=pthread_detach -Wl,--wrap=__cxa_throw -Wl,--wrap=pthread_cond_timedwait
    -Wl,--wrap=SDL_PutAudioStreamData -Wl,--wrap=SDL_GetJoystickPath -Wl,--wrap=SDL_InitSubSystem -Wl,--wrap=SDL_OpenAudioDeviceStream
    -Wl,--wrap=setvbuf -Wl,--wrap=_Exit
    -Wl,--wrap=_ZNSt10filesystem12read_symlinkERKNS_7__cxx114pathERSt10error_code -Wl,--wrap=fflush -Wl,--wrap=audrvVoiceAddWaveBuf -Wl,--wrap=audrenWaitFrame
    -Wl,--wrap=_ZN3gh28settings14rereadGraphicsEv
    -Wl,--wrap=_read_r -Wl,--wrap=_write_r -Wl,--wrap=_open_r -Wl,--wrap=_stat_r -Wl,--wrap=pthread_mutex_lock
    -Wl,--wrap=_lseek_r -Wl,--wrap=_close_r -Wl,--wrap=_ZN3gh25input15ownsControllersEv
    -Wl,--wrap=_malloc_r -Wl,--wrap=_free_r -Wl,--wrap=_realloc_r -Wl,--wrap=_calloc_r -Wl,--wrap=_memalign_r
    -Wl,--wrap=_malloc_usable_size_r
    -Wl,--wrap=main -Wl,--wrap=_ZN3gh24save8lastGameB5cxx11Ev)
# The EE's bookkeeping in batches, and guest calls without the runtime's
# detour (switch/src/nx_ee_fast.cpp, docs/guia/09-desempenho.md).
set(GHC_EE_BATCH_CYCLES 1024 CACHE STRING
    "EE cycles the timers and the IOP take at a time (1: upstream's, each charge as it comes)")
set_source_files_properties(switch/src/nx_ee_fast.cpp PROPERTIES
    COMPILE_DEFINITIONS "NX_EE_BATCH_CYCLES=${GHC_EE_BATCH_CYCLES}")
target_link_options(ghclassic PRIVATE
    -Wl,--wrap=_ZN9PS2Memory15advanceEeTimersEm -Wl,--wrap=_ZNK9PS2Memory31cyclesUntilNextEeTimerInterruptEv
    -Wl,--wrap=_ZN9PS2Memory13resetEeTimersEv -Wl,--wrap=_ZN4ps2x3iop12IopSubsystem11runEeCyclesEm
    -Wl,--wrap=_ZN9PS2Memory5read8Ej -Wl,--wrap=_ZN9PS2Memory6read16Ej -Wl,--wrap=_ZN9PS2Memory6read32Ej
    -Wl,--wrap=_ZN9PS2Memory6read64Ej -Wl,--wrap=_ZN9PS2Memory7read128Ej
    -Wl,--wrap=_ZN9PS2Memory6write8Ejh -Wl,--wrap=_ZN9PS2Memory7write16Ejt -Wl,--wrap=_ZN9PS2Memory7write32Ejj
    -Wl,--wrap=_ZN9PS2Memory7write64Ejm -Wl,--wrap=_ZN9PS2Memory8write128Ej11__Int64x2_t
    -Wl,--wrap=_ZN10PS2Runtime19dispatchGuestBranchEPhP12R5900ContextjjjNS_15GuestBranchKindEPKc)

# Two ways to ship the same ELF (README, "Escolha o formato"):
#   ghclassic_nro  an NRO, opened from the hbmenu (title takeover for the
#                  full memory), nothing else needed;
#   ghclassic_nsp  an installed title (docs/guia/08-nsp.md): needs the console's
#                  prod.keys and hacbrewpack (switch/tools/get_hacbrewpack.sh);
#   ghclassic_nsp_<game>, ghclassic_nsp_complete  the same with the discs
#                  inside, one NSP a game (gh2, gh1, gh80s).
set(GHC_PORT_VERSION "0.9.2")
nx_generate_nacp(ghclassic.nacp NAME "GH Classic" AUTHOR "ps2-iso-switch-port" VERSION "${GHC_PORT_VERSION}")
nx_create_nro(ghclassic NACP ghclassic.nacp)

# Empty: make_nsp.sh looks in the Windows user's .switch/ (USERPROFILE).
set(GHC_PROD_KEYS "" CACHE FILEPATH "The console's prod.keys, for the NSP (never committed)")
add_custom_target(ghclassic_nsp
    COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/switch/tools/make_nsp.sh" "${CMAKE_BINARY_DIR}" "${GHC_PROD_KEYS}"
    DEPENDS ghclassic
    COMMENT "NSP: build/nsp/GHClassic.nsp"
    VERBATIM USES_TERMINAL)
# The complete editions: one NSP a game, its discs inside (ISOS/), opening
# as that game, keeping its things in sdmc:/switch/ghclassic-<game>.
set(GHC_EDITIONS gh2 gh1 gh80s)
foreach(edition IN LISTS GHC_EDITIONS)
    add_custom_target(ghclassic_nsp_${edition}
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/switch/tools/make_nsp.sh" "${CMAKE_BINARY_DIR}" "${GHC_PROD_KEYS}"
            "${edition}"
        DEPENDS ghclassic
        COMMENT "NSP completo: ${edition}"
        VERBATIM USES_TERMINAL)
endforeach()
add_custom_target(ghclassic_nsp_complete DEPENDS ghclassic_nsp_gh2 ghclassic_nsp_gh1 ghclassic_nsp_gh80s)
