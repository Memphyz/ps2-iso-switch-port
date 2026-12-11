cmake_minimum_required(VERSION 3.25)

# nxagent-restart.nro: restarts the agent from the SD card (docs/guia/12-agente.md).
#   cmake -S nxagent/restart -B build/nxagent-restart -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake

project(nxagent_restart LANGUAGES C)

add_executable(nxagent-restart main.c)
target_compile_options(nxagent-restart PRIVATE -Wall -Wextra -O2)
nx_generate_nacp(nxagent-restart.nacp NAME "nxagent restart" AUTHOR "ps2-iso-switch-port" VERSION "0.3.0")
nx_create_nro(nxagent-restart NACP nxagent-restart.nacp)
