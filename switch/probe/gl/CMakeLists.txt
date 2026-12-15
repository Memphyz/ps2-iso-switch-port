# Standalone GL probe (not part of the GH build): reports the desktop OpenGL the
# Switch's mesa gives a homebrew app. Build with the devkitPro toolchain:
#   cmake -G Ninja -S switch/probe/gl -B build/glprobe \
#     -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake
#   ninja -C build/glprobe
cmake_minimum_required(VERSION 3.20)
project(glprobe CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(glprobe main.cpp)
target_compile_options(glprobe PRIVATE -Wall -Wextra -O2)
target_include_directories(glprobe PRIVATE ${DEVKITPRO}/portlibs/switch/include)
target_link_directories(glprobe PRIVATE ${DEVKITPRO}/portlibs/switch/lib)
target_link_libraries(glprobe PRIVATE glad EGL glapi drm_nouveau)
nx_generate_nacp(glprobe.nacp NAME "GL probe" AUTHOR "ps2-iso-switch-port" VERSION "0.0.1")
nx_create_nro(glprobe NACP glprobe.nacp)
