cmake_minimum_required(VERSION 3.22)
# The patched copy of UxPlay's lib/ follows the patch set in a build tree that is only built again, never
# configured again by hand (what an incremental build does, the Gradle/NDK one included): adding, removing or
# renaming a patch, changing a patch's text, or adding a file to lib/ redoes the copy at the next build.
#
# A scratch project lays the patch step out as in native/ (cmake/uxplay_patches.cmake next to
# patches/uxplay/), with a copy of the submodule's lib/ and a few of the real patches, configures it once, then
# changes the set and only runs `cmake --build`.
# Usage: cmake -DLIB_DIR=<UxPlay/lib> -DPATCHES_DIR=<native/patches/uxplay> -DSTEP=<uxplay_patches.cmake>
#              -DWORK=<scratch> [-DGENERATOR=<generator>] -P patches_rebuild_test.cmake
foreach(var LIB_DIR PATCHES_DIR STEP WORK)
    if(NOT ${var})
        message(FATAL_ERROR "patches_rebuild_test: ${var} is not set")
    endif()
endforeach()
if(NOT GENERATOR)
    set(GENERATOR Ninja)
endif()
set(failures 0)
macro(fail text)
    message(SEND_ERROR "${text}")
    math(EXPR failures "${failures} + 1")
endmacro()

file(GLOB all_patches ${PATCHES_DIR}/*.patch)
list(SORT all_patches COMPARE STRING)
list(LENGTH all_patches patch_count)
if(patch_count LESS 2)
    message(FATAL_ERROR "patches_rebuild_test needs at least two patches in ${PATCHES_DIR}")
endif()
list(GET all_patches 0 patch_one)
list(GET all_patches 1 patch_two)
cmake_path(GET patch_one FILENAME patch_one_name)
cmake_path(GET patch_two FILENAME patch_two_name)

# Empty the scratch folder in place (never delete a folder to recreate it: network share rules).
file(MAKE_DIRECTORY ${WORK})
file(GLOB old_entries LIST_DIRECTORIES true ${WORK}/*)
foreach(entry IN LISTS old_entries)
    file(REMOVE_RECURSE ${entry})
endforeach()

set(src ${WORK}/src)
set(bin ${WORK}/bin)
set(patches ${src}/patches/uxplay)
set(lib ${src}/lib)
file(MAKE_DIRECTORY ${src}/cmake ${patches})
file(COPY ${STEP} DESTINATION ${src}/cmake)
file(COPY ${LIB_DIR}/ DESTINATION ${lib})
file(COPY ${patch_one} DESTINATION ${patches})
file(WRITE ${src}/CMakeLists.txt
    "cmake_minimum_required(VERSION 3.22)\n"
    "project(aircast_patches_rebuild_test NONE)\n"
    "include(cmake/uxplay_patches.cmake)\n"
    "aircast_uxplay_patched_lib(${lib} \${CMAKE_BINARY_DIR}/uxplay-patched patched)\n"
    "add_custom_target(probe ALL COMMAND \${CMAKE_COMMAND} -E echo \${patched})\n")

# The tree hash of a folder: every file (relative path and hash), sorted, the stamp left out.
function(tree_hash dir out_var)
    file(GLOB_RECURSE files LIST_DIRECTORIES false RELATIVE ${dir} ${dir}/*)
    list(FILTER files EXCLUDE REGEX "(^|/)aircast-patches\\.stamp$")
    list(SORT files COMPARE STRING)
    set(text "")
    foreach(file IN LISTS files)
        file(SHA256 ${dir}/${file} hash)
        string(APPEND text "${file} ${hash}\n")
    endforeach()
    string(SHA256 sum "${text}")
    set(${out_var} ${sum} PARENT_SCOPE)
endfunction()

# The copy the step makes, in script mode, from the scratch lib/ and the patches given.
function(expected_hash name out_var)
    execute_process(COMMAND ${CMAKE_COMMAND} -DLIB_DIR=${lib} -DWORK=${WORK}/expected/${name}
                            "-DPATCHES=${ARGN}" -P ${STEP}
                    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "patches_rebuild_test: the reference copy ${name} failed:\n${output}")
    endif()
    tree_hash(${WORK}/expected/${name}/lib sum)
    set(${out_var} ${sum} PARENT_SCOPE)
endfunction()

function(build_again step)
    # Coarse file times (one second on some file systems) must not hide a change made right after a build.
    execute_process(COMMAND ${CMAKE_COMMAND} -E sleep 1.1)
    execute_process(COMMAND ${CMAKE_COMMAND} --build ${bin}
                    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "patches_rebuild_test: the build after \"${step}\" failed:\n${output}")
    endif()
endfunction()

macro(check_copy step expected)
    tree_hash(${bin}/uxplay-patched/lib actual)
    if(NOT actual STREQUAL ${expected})
        fail("after \"${step}\", the patched copy was not redone to match the patch set")
    endif()
endmacro()

macro(check_marker_gone step)
    if(EXISTS ${bin}/uxplay-patched/lib/aircast-marker)
        fail("after \"${step}\", the build reused the old patched copy")
    endif()
    file(WRITE ${bin}/uxplay-patched/lib/aircast-marker "kept")
endmacro()

# 1. Configure and build once with the first patch only.
execute_process(COMMAND ${CMAKE_COMMAND} -G ${GENERATOR} -S ${src} -B ${bin}
                RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "patches_rebuild_test: configure failed:\n${output}")
endif()
build_again("first build")
expected_hash(one with_one ${patches}/${patch_one_name})
check_copy("first build" ${with_one})
file(WRITE ${bin}/uxplay-patched/lib/aircast-marker "kept")

# 2. A build with nothing changed reuses the copy.
build_again("nothing changed")
if(NOT EXISTS ${bin}/uxplay-patched/lib/aircast-marker)
    fail("a build with nothing changed redid the patched copy")
endif()

# 3. A patch added to the set.
file(COPY ${patch_two} DESTINATION ${patches})
build_again("a patch added")
expected_hash(two with_two ${patches}/${patch_one_name} ${patches}/${patch_two_name})
check_copy("a patch added" ${with_two})
check_marker_gone("a patch added")

# 4. A patch renamed (same text, new name).
file(RENAME ${patches}/${patch_two_name} ${patches}/0099-renamed.patch)
build_again("a patch renamed")
check_copy("a patch renamed" ${with_two})
check_marker_gone("a patch renamed")

# 5. A patch's text changed (its message only: the files it changes stay the same).
file(READ ${patches}/0099-renamed.patch text)
string(REPLACE "\nSubject: [PATCH] " "\nSubject: [PATCH] changed: " text "${text}")
file(WRITE ${patches}/0099-renamed.patch "${text}")
build_again("a patch changed")
check_marker_gone("a patch changed")

# 6. A patch removed from the set.
file(REMOVE ${patches}/0099-renamed.patch)
build_again("a patch removed")
check_copy("a patch removed" ${with_one})
check_marker_gone("a patch removed")

# 7. A file added to lib/.
file(WRITE ${lib}/aircast-new-file.c "/* added */\n")
build_again("a lib/ file added")
if(NOT EXISTS ${bin}/uxplay-patched/lib/aircast-new-file.c)
    fail("after \"a lib/ file added\", the patched copy does not hold the new file")
endif()

if(failures)
    message(FATAL_ERROR "${failures} rebuild check(s) failed")
endif()
message(STATUS "UxPlay patches: the patched copy follows the patch set across builds")
