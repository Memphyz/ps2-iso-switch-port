# What the Switch build takes from upstream/GHClassic/CMakeLists.txt as it
# stands, so a bump of the submodule brings its new sources and embedded data
# along without copying them here by hand:
#
#   GHC_GAME_SOURCES  the game layer's sources, absolute
#   GHC_DTA_DIR       the headers its embedded data is written into
#
# Every anchor below is checked; when upstream moves one, configuring stops
# and names it.

file(READ "${GHC_DIR}/CMakeLists.txt" GHC_UPSTREAM_CMAKE)

function(ghc_upstream_slice out begin end)
    string(FIND "${GHC_UPSTREAM_CMAKE}" "${begin}" from)
    if(from EQUAL -1)
        message(FATAL_ERROR "upstream CMakeLists.txt: no '${begin}'; switch/cmake/upstream.cmake needs updating")
    endif()
    string(SUBSTRING "${GHC_UPSTREAM_CMAKE}" ${from} -1 rest)
    string(FIND "${rest}" "${end}" to)
    if(to EQUAL -1)
        message(FATAL_ERROR "upstream CMakeLists.txt: no '${end}' after '${begin}'")
    endif()
    string(SUBSTRING "${rest}" 0 ${to} slice)
    set(${out} "${slice}" PARENT_SCOPE)
endfunction()

# The source list: set(GHC_GAME_SOURCES ...), one path a line.
ghc_upstream_slice(GHC_SOURCE_BLOCK "set(GHC_GAME_SOURCES" ")")
string(REGEX MATCHALL "src/[^ \t\r\n)]+\\.cpp" GHC_UPSTREAM_SOURCES "${GHC_SOURCE_BLOCK}")
list(LENGTH GHC_UPSTREAM_SOURCES GHC_UPSTREAM_SOURCE_COUNT)
if(GHC_UPSTREAM_SOURCE_COUNT LESS 100)
    message(FATAL_ERROR "upstream CMakeLists.txt: only ${GHC_UPSTREAM_SOURCE_COUNT} sources found in GHC_GAME_SOURCES")
endif()
set(GHC_GAME_SOURCES "")
foreach(source IN LISTS GHC_UPSTREAM_SOURCES)
    list(APPEND GHC_GAME_SOURCES "${GHC_DIR}/${source}")
endforeach()

# The embedded data: scripts, the settings template, fonts and bitmaps, the
# release table. Upstream writes them with paths relative to its own source
# directory; here they are made absolute, and what touches its target goes.
ghc_upstream_slice(GHC_DATA_BLOCK "set(GHC_DTA_DIR" "# The window icons")
string(REPLACE "\${CMAKE_CURRENT_SOURCE_DIR}" "\${GHC_DIR}" GHC_DATA_BLOCK "${GHC_DATA_BLOCK}")
string(REGEX REPLACE "file\\(READ ([a-z])" "file(READ \${GHC_DIR}/\\1" GHC_DATA_BLOCK "${GHC_DATA_BLOCK}")
string(REGEX REPLACE "file\\(STRINGS ([a-z])" "file(STRINGS \${GHC_DIR}/\\1" GHC_DATA_BLOCK "${GHC_DATA_BLOCK}")
string(REGEX REPLACE "configure_file\\(([a-z])" "configure_file(\${GHC_DIR}/\\1" GHC_DATA_BLOCK "${GHC_DATA_BLOCK}")
# A cross build's find_package looks only in the Switch's sysroot; the host
# Python comes in as Python3_EXECUTABLE instead.
string(REGEX REPLACE "find_package\\(Python3[^)]*\\)" "" GHC_DATA_BLOCK "${GHC_DATA_BLOCK}")
if(NOT EXISTS "${Python3_EXECUTABLE}")
    message(FATAL_ERROR "Python3_EXECUTABLE (${Python3_EXECUTABLE}) does not exist: pass a Python 3.11+")
endif()
string(REGEX REPLACE "COMMAND \"\\\${Python3_EXECUTABLE}\" tools/" "COMMAND \"\${Python3_EXECUTABLE}\" \${GHC_DIR}/tools/"
    GHC_DATA_BLOCK "${GHC_DATA_BLOCK}")
# Lines that name upstream's target or its build-info sources, and the
# reconfigure hints, whose relative paths would point into this tree.
string(REGEX REPLACE "set_property\\(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS[^)]*\\)" ""
    GHC_DATA_BLOCK "${GHC_DATA_BLOCK}")
string(REGEX REPLACE "target_[a-z_]+\\(GHClassic[^)]*\\)" "" GHC_DATA_BLOCK "${GHC_DATA_BLOCK}")
string(REGEX REPLACE "set_source_files_properties\\([^)]*\\)" "" GHC_DATA_BLOCK "${GHC_DATA_BLOCK}")
string(REGEX REPLACE "set_target_properties\\([^)]*\\)" "" GHC_DATA_BLOCK "${GHC_DATA_BLOCK}")
string(REGEX REPLACE "add_dependencies\\([^)]*\\)" "" GHC_DATA_BLOCK "${GHC_DATA_BLOCK}")
set(GHC_DATA_SCRIPT "${CMAKE_BINARY_DIR}/upstream_data.cmake")
file(WRITE "${GHC_DATA_SCRIPT}" "${GHC_DATA_BLOCK}")
include("${GHC_DATA_SCRIPT}")
if(NOT EXISTS "${GHC_DTA_DIR}/dta.h" OR NOT EXISTS "${GHC_DTA_DIR}/releases.inc")
    message(FATAL_ERROR "upstream data: ${GHC_DTA_DIR} lacks dta.h or releases.inc")
endif()
