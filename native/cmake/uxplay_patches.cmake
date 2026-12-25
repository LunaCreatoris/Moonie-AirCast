# Applies the upstream fixes in native/patches/uxplay to a copy of UxPlay's lib/, never to the submodule.
#
# aircast_uxplay_patched_lib(<lib dir> <work dir> <out var> [PATCHES <files...>])
#   Copies <lib dir> to <work dir>/lib and applies the patches, in the order given, with `git apply` (run
#   outside any repository, so it patches plain files). <out var> gets <work dir>/lib. Without PATCHES, every
#   native/patches/uxplay/*.patch is applied, sorted by name (their number prefix). The copy is redone only when
#   a patch or a file of <lib dir> changed (a stamp holds the hash of both). A patch that does not apply stops
#   with FATAL_ERROR, naming the patch and git's message.
#
# In a build tree, both file lists are globbed with CONFIGURE_DEPENDS and every file is a configure dependency,
# so the next build (ninja, make, and the Gradle/NDK build, which only runs ninja) configures again, and so
# checks the stamp again, when a patch is added, removed, renamed or changed, or a lib/ file is added, removed
# or changed. Without it, a patch added to the folder went unseen until a configure by hand.
#
# Works at configure time (the build, host and Android) and in script mode (cmake -P, the tests in tests/lib).
# The work folder is emptied and refilled in place, never deleted and recreated (see the network share rules).
if(CMAKE_SCRIPT_MODE_FILE)
    cmake_minimum_required(VERSION 3.22)
endif()
include_guard(GLOBAL)

set(AIRCAST_UXPLAY_PATCHES_DIR ${CMAKE_CURRENT_LIST_DIR}/../patches/uxplay)
cmake_path(NORMAL_PATH AIRCAST_UXPLAY_PATCHES_DIR)

# Leftovers of the file share and of macOS are never part of the copy.
set(AIRCAST_UXPLAY_JUNK_REGEX "(^|/)(\\.DS_Store|\\._[^/]*|\\.smbdelete[^/]*)$")

function(aircast_uxplay_patched_lib lib_dir work_dir out_var)
    cmake_parse_arguments(PARSE_ARGV 3 ARG "" "" "PATCHES")
    # CONFIGURE_DEPENDS has no meaning in script mode (there is no build to check the globs).
    set(configure_depends CONFIGURE_DEPENDS)
    if(CMAKE_SCRIPT_MODE_FILE)
        set(configure_depends "")
    endif()
    if(NOT ARG_PATCHES AND NOT "PATCHES" IN_LIST ARGN)
        file(GLOB ARG_PATCHES ${configure_depends} ${AIRCAST_UXPLAY_PATCHES_DIR}/*.patch)
        list(SORT ARG_PATCHES COMPARE STRING)
    endif()
    if(NOT EXISTS ${lib_dir}/raop.c)
        message(FATAL_ERROR "UxPlay's lib/ not found in ${lib_dir}: run `git submodule update --init`")
    endif()

    # The stamp: every lib/ file (path and hash), then every patch (name and hash), in order.
    file(GLOB_RECURSE lib_files ${configure_depends} LIST_DIRECTORIES false RELATIVE ${lib_dir} ${lib_dir}/*)
    list(FILTER lib_files EXCLUDE REGEX "${AIRCAST_UXPLAY_JUNK_REGEX}")
    list(SORT lib_files COMPARE STRING)
    set(stamp_text "")
    foreach(file IN LISTS lib_files)
        file(SHA256 ${lib_dir}/${file} hash)
        string(APPEND stamp_text "lib/${file} ${hash}\n")
    endforeach()
    foreach(patch IN LISTS ARG_PATCHES)
        file(SHA256 ${patch} hash)
        cmake_path(GET patch FILENAME name)
        string(APPEND stamp_text "patch ${name} ${hash}\n")
    endforeach()
    string(SHA256 stamp "${stamp_text}")

    if(NOT CMAKE_SCRIPT_MODE_FILE)
        # Configure again when a patch or a file of the submodule's lib/ changes (the globs above catch a file
        # added, removed or renamed).
        set(depends ${ARG_PATCHES})
        list(TRANSFORM lib_files PREPEND ${lib_dir}/ OUTPUT_VARIABLE lib_paths)
        list(APPEND depends ${lib_paths})
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${depends})
    endif()

    set(stamp_file ${work_dir}/aircast-patches.stamp)
    set(${out_var} ${work_dir}/lib PARENT_SCOPE)
    if(EXISTS ${stamp_file})
        file(READ ${stamp_file} old_stamp)
        if(old_stamp STREQUAL stamp)
            return()
        endif()
    endif()

    # Empty the work folder in place, then copy lib/ again.
    file(MAKE_DIRECTORY ${work_dir})
    file(GLOB old_entries LIST_DIRECTORIES true ${work_dir}/* ${work_dir}/.*)
    foreach(entry IN LISTS old_entries)
        file(REMOVE_RECURSE ${entry})
    endforeach()
    file(COPY ${lib_dir} DESTINATION ${work_dir}
         PATTERN ".DS_Store" EXCLUDE PATTERN "._*" EXCLUDE PATTERN ".smbdelete*" EXCLUDE)

    find_program(AIRCAST_GIT git)
    if(NOT AIRCAST_GIT)
        message(FATAL_ERROR "git is needed to apply native/patches/uxplay to UxPlay's lib/")
    endif()
    # git apply patches plain files only outside a repository: stop its search for one at the work folder.
    cmake_path(GET work_dir PARENT_PATH work_parent)
    foreach(patch IN LISTS ARG_PATCHES)
        cmake_path(GET patch FILENAME name)
        execute_process(
            COMMAND ${CMAKE_COMMAND} -E env GIT_CEILING_DIRECTORIES=${work_parent}
                    ${AIRCAST_GIT} apply --whitespace=nowarn -p1 ${patch}
            WORKING_DIRECTORY ${work_dir}
            RESULT_VARIABLE result
            OUTPUT_VARIABLE output
            ERROR_VARIABLE output)
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "UxPlay patch ${name} does not apply to ${lib_dir}:\n${output}"
                                "Rebase it on the pinned submodule (native/patches/README.md), or drop it.")
        endif()
    endforeach()
    list(LENGTH ARG_PATCHES count)
    file(WRITE ${stamp_file} "${stamp}")
    if(NOT CMAKE_SCRIPT_MODE_FILE)
        message(STATUS "UxPlay lib/: ${count} upstream patch(es) applied in ${work_dir}/lib")
    endif()
endfunction()

# Script mode: cmake -DLIB_DIR=<lib> -DWORK=<dir> [-DPATCHES=<a;b;...> | -DPATCH_COUNT=<n>] -P uxplay_patches.cmake
# PATCH_COUNT applies the first n patches of native/patches/uxplay (the still-applies tests).
if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    if(NOT LIB_DIR OR NOT WORK)
        message(FATAL_ERROR "usage: cmake -DLIB_DIR=<lib> -DWORK=<dir> [-DPATCHES=<files> | -DPATCH_COUNT=<n>] "
                            "-P uxplay_patches.cmake")
    endif()
    if(DEFINED PATCH_COUNT)
        file(GLOB all ${AIRCAST_UXPLAY_PATCHES_DIR}/*.patch)
        list(SORT all COMPARE STRING)
        list(SUBLIST all 0 ${PATCH_COUNT} PATCHES)
    endif()
    if(DEFINED PATCHES)
        aircast_uxplay_patched_lib(${LIB_DIR} ${WORK} patched PATCHES ${PATCHES})
    else()
        aircast_uxplay_patched_lib(${LIB_DIR} ${WORK} patched)
    endif()
    message(STATUS "patched copy: ${patched}")
endif()
