# Adds this repository's sources to upstream's target without editing it:
# build.sh passes this file as CMAKE_PROJECT_mcdub3_INCLUDE, and the calls wait
# until upstream's CMakeLists.txt has created the target. Deferred arguments are
# expanded then, so paths are taken here, while this file is the current one.
file(GLOB MC3_NX_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/../src/*.c")
get_filename_component(MC3_NX_HEADERS "${CMAKE_CURRENT_LIST_DIR}/../../../build/mc3/nx" ABSOLUTE)
cmake_language(DEFER CALL target_sources mcdub3 PRIVATE ${MC3_NX_SOURCES})
cmake_language(DEFER CALL target_include_directories mcdub3 PRIVATE ${MC3_NX_HEADERS})
cmake_language(DEFER CALL target_link_options mcdub3 PRIVATE "-Wl,--wrap=nv2a_gl_load,--wrap=thrd_create,--wrap=eglSwapBuffers,--wrap=xbox_gil_mark_main,--wrap=util_queue_add_job,--wrap=envGetOwnProcessHandle,--wrap=nouveau_bo_new,--wrap=_mesa_glthread_finish,--wrap=_mesa_glthread_finish_before")

# Upstream files with patches/*.patch, made by build.sh, in place of the originals.
get_filename_component(MC3_NX_PATCHED "${CMAKE_CURRENT_LIST_DIR}/../../../build/mc3/patched" ABSOLUTE)
get_filename_component(MC3_NX_SRC "${CMAKE_CURRENT_LIST_DIR}/../src" ABSOLUTE)
function(mc3_nx_swap target file)
    get_target_property(sources ${target} SOURCES)
    get_target_property(dir ${target} SOURCE_DIR)
    list(FIND sources ${file} at)
    if(at EQUAL -1)
        message(FATAL_ERROR "${target} has no ${file} to replace")
    endif()
    list(REMOVE_AT sources ${at})
    list(APPEND sources "${MC3_NX_PATCHED}/${file}")
    set_target_properties(${target} PROPERTIES SOURCES "${sources}")
    target_include_directories(${target} PRIVATE "${MC3_NX_SRC}" "${dir}")
endfunction()
cmake_language(DEFER CALL mc3_nx_swap xbox_kernel kernel_bridge.c)
cmake_language(DEFER CALL mc3_nx_swap xbox_kernel nv2a_pb_exec.c)
cmake_language(DEFER CALL mc3_nx_swap xbox_nv2a_gl nv2a_gl.c)

# The lifted code: the thread pointer read in place (src/nx_lifted.h), and the
# functions the profile found busy next to each other (src/hot_functions.h).
function(mc3_nx_lifted_flags)
    set_property(SOURCE ${MC3_GEN_SOURCES} APPEND PROPERTY COMPILE_OPTIONS "-include;${MC3_NX_SRC}/nx_lifted.h")
    set_property(SOURCE ${MC3_GEN_SOURCES} APPEND PROPERTY OBJECT_DEPENDS "${MC3_NX_SRC}/nx_lifted.h;${MC3_NX_SRC}/hot_functions.h")
endfunction()
cmake_language(DEFER CALL mc3_nx_lifted_flags)
