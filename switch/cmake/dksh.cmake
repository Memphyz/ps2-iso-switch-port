# One of upstream's Vulkan GLSL shaders as deko3d code, embedded in a header.
# Run as a script (cmake -P) at build time:
#
#   -DUAM=<uam.exe> -DSRC=<shader> -DSTAGE=vert|frag -DOUT=<header> -DNAME=<symbol> -DWORK=<dir>
#
# uam takes Vulkan GLSL but has no descriptor sets and no push constants: the
# `set = N` qualifiers go (deko3d binds by binding alone, each kind of
# resource numbered on its own; see below) and the push constant block
# becomes uniform buffer 0, which the renderer fills with
# dkCmdBufPushConstants. std140 lays the block
# out as Vulkan's push constants have it for every member upstream uses
# (host/mesh_push.h): no arrays, a vec2 only after a vec4.

file(READ "${SRC}" glsl)
string(REPLACE "layout(push_constant) uniform" "layout(std140, binding = 0) uniform" glsl "${glsl}")
# uam is OpenGL GLSL with Vulkan's layouts: its vertex index is GL's.
string(REPLACE "gl_VertexIndex" "gl_VertexID" glsl "${glsl}")
string(REPLACE "gl_InstanceIndex" "gl_InstanceID" glsl "${glsl}")
# Every set's bindings as one range: deko3d numbers each kind of resource
# per stage, and x360.frag has textures at binding 0 of sets 0, 2 and 3.
# Binding B of set S becomes S * 8 + B (switch/src/host/nx_scene_renderer.cpp
# binds by those numbers).
string(REGEX MATCHALL "set = [0-9]+, binding = [0-9]+" pairs "${glsl}")
list(REMOVE_DUPLICATES pairs)
foreach(pair IN LISTS pairs)
    string(REGEX MATCH "set = ([0-9]+), binding = ([0-9]+)" _ "${pair}")
    math(EXPR flat "${CMAKE_MATCH_1} * 8 + ${CMAKE_MATCH_2}")
    string(REPLACE "${pair}" "binding = ${flat}" glsl "${glsl}")
endforeach()
# No near clip for now. Upstream clips what is nearer than the camera's
# near plane with gl_ClipDistance[0] = (1 - zStart) * w - z. On the console
# that rejected every draw of the menus (camera zRange 0..0.02, depth near
# 1.0), and so did the same test done in the fragment shader, though the
# GPU's own numbers (vertex 0 of each draw written out of the shader) give
# a positive distance, about 12 at w 768, as the CPU does. Without it the
# menus draw. Cause still open. (docs/guia/07-renderer.md)
string(REGEX REPLACE "\nout float gl_ClipDistance\\[1\\];" "" glsl "${glsl}")
string(REGEX REPLACE "\n[^\n]*gl_ClipDistance\\[0\\] =[^\n]*" "" glsl "${glsl}")
# Vulkan's clip space has y down the screen; deko3d's, through uam, has it
# up, which drew every frame upside down. Every vertex shader's position
# goes out with y negated, so what lands where in each image is as under
# Vulkan (render targets, screen copies and the post stage's sampling all
# agree with upstream's).
if(STAGE STREQUAL "vert")
    string(REPLACE "void main()\n{\n" "void ghcMain()\n{\n" glsl "${glsl}")
    string(APPEND glsl "\nvoid main()\n{\n    ghcMain();\n    gl_Position.y = -gl_Position.y;\n}\n")
    if(NOT glsl MATCHES "void ghcMain\\(\\)")
        message(FATAL_ERROR "${SRC}: main was not wrapped")
    endif()
endif()
# The character shadow's filter at a quarter of its taps. Upstream takes the
# 360's eight taps at each quarter turn, each the nearest of 3x3 texels: 288
# fetches a lit pixel, most of the main pass's time on a Tegra X1 where a
# guitarist fills the screen. Here the eight once, each counting four times
# as much: the shadow's edge goes from 33 levels to 9, the 360's own count
# (its comment in x360.frag). (docs/guia/09-desempenho.md)
if(SRC MATCHES "x360\\.frag$")
    string(REPLACE "for (int quarter = 0; quarter < 4; ++quarter)" "for (int quarter = 0; quarter < 1; ++quarter)"
        glsl "${glsl}")
    string(REPLACE "reached += farthest < here ? 0.03125 : 0.0;" "reached += farthest < here ? 0.125 : 0.0;"
        glsl "${glsl}")
    if(NOT glsl MATCHES "quarter < 1" OR NOT glsl MATCHES "here \\? 0\\.125")
        message(FATAL_ERROR "${SRC}: the shadow filter was not cut (upstream changed it?)")
    endif()
endif()
if(glsl MATCHES "gl_ClipDistance")
    message(FATAL_ERROR "${SRC}: gl_ClipDistance left after the rewrite")
endif()
if(glsl MATCHES "push_constant|set = ")
    message(FATAL_ERROR "${SRC}: a push constant or set qualifier left after the rewrite")
endif()
get_filename_component(base "${SRC}" NAME)
set(rewritten "${WORK}/${base}")
set(binary "${WORK}/${base}.dksh")
file(WRITE "${rewritten}" "${glsl}")
execute_process(COMMAND "${UAM}" -s ${STAGE} -o "${binary}" "${rewritten}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "uam ${SRC}: ${output}")
endif()
file(READ "${binary}" hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
file(WRITE "${OUT}" "#pragma once\n// ${base} for deko3d, made by switch/cmake/dksh.cmake: do not edit.\n#include <cstdint>\nalignas(256) static const uint8_t ${NAME}[] = {${bytes}};\n")
