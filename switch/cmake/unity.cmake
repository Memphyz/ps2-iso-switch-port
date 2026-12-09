# Unity batches for the generated code, made here instead of by CMake's
# UNITY_BUILD: under MSYS2 CMake writes its batch files with /c/... paths,
# which devkitA64's GCC (a native Windows program) cannot open. These batches
# name each source as C:/..., and are rewritten only when their contents
# change, so a reconfigure does not rebuild them all.
#
#   ghc_unity_batches(<out_var> <batch_size> <sources>...)
#
# sets <out_var> to the batch files to compile in place of the sources.

function(ghc_native_path out path)
    if(path MATCHES "^/([a-zA-Z])/(.*)$")
        set(path "${CMAKE_MATCH_1}:/${CMAKE_MATCH_2}")
    endif()
    set(${out} "${path}" PARENT_SCOPE)
endfunction()

function(ghc_unity_batches out batch_size)
    set(dir "${CMAKE_BINARY_DIR}/unity")
    file(MAKE_DIRECTORY "${dir}")
    set(batches "")
    set(content "")
    set(count 0)
    set(index 0)
    foreach(source IN LISTS ARGN)
        ghc_native_path(native "${source}")
        string(APPEND content "#include \"${native}\"\n")
        math(EXPR count "${count} + 1")
        if(count EQUAL batch_size)
            file(CONFIGURE OUTPUT "${dir}/generated_${index}.cpp" CONTENT "${content}" @ONLY)
            list(APPEND batches "${dir}/generated_${index}.cpp")
            set(content "")
            set(count 0)
            math(EXPR index "${index} + 1")
        endif()
    endforeach()
    if(count GREATER 0)
        file(CONFIGURE OUTPUT "${dir}/generated_${index}.cpp" CONTENT "${content}" @ONLY)
        list(APPEND batches "${dir}/generated_${index}.cpp")
    endif()
    set(${out} "${batches}" PARENT_SCOPE)
endfunction()
