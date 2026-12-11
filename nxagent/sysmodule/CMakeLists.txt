cmake_minimum_required(VERSION 3.25)

# nxagent: the console side of the remote test bridge (docs/guia/12-agente.md).
#   cmake -S nxagent/sysmodule -B build/nxagent -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
#   cmake --build build/nxagent
# Output: build/nxagent/nxagent.nsp, the ExeFS that goes in
# sdmc:/atmosphere/contents/4200000000004E58/exefs.nsp.

project(nxagent LANGUAGES C)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    message(FATAL_ERROR "Configure with $DEVKITPRO/cmake/Switch.cmake as the toolchain file")
endif()

set(CMAKE_C_STANDARD 11)

add_executable(nxagent
    source/main.c
    source/fs_cmds.c
    source/sys_cmds.c
    source/input.c
    source/auth.c
    source/install.c
)
target_compile_options(nxagent PRIVATE -Wall -Wextra -O2 -ffunction-sections)
target_link_options(nxagent PRIVATE -Wl,--gc-sections)

nx_create_exefs(nxagent
    OUTPUT nxagent.nsp
    CONFIG ${CMAKE_CURRENT_SOURCE_DIR}/nxagent.json
)
