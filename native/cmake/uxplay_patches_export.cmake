# Regenerates native/patches/uxplay/*.patch from upstream UxPlay, as listed in native/patches/uxplay/upstream.txt.
# Usage (through `just uxplay-patches-export`): cmake -DUXPLAY_DIR=<UxPlay checkout with upstream history> -P this
# Each upstream line of the list becomes one `git format-patch` file, numbered in list order, limited to its
# pathspecs. A `local <file>` line names a local fix kept as it is: its file must exist and carry its number.
if(NOT UXPLAY_DIR)
    message(FATAL_ERROR "usage: cmake -DUXPLAY_DIR=<UxPlay checkout> -P uxplay_patches_export.cmake")
endif()
set(patches_dir ${CMAKE_CURRENT_LIST_DIR}/../patches/uxplay)
cmake_path(NORMAL_PATH patches_dir)
find_program(GIT git REQUIRED)

file(STRINGS ${patches_dir}/upstream.txt lines REGEX "^([0-9a-f]|local[ \t])")
# The local fixes stay; every other patch file is emptied in place (the folder itself stays).
set(local_patches "")
foreach(line IN LISTS lines)
    if(line MATCHES "^local[ \t]+([^ \t]+)$")
        list(APPEND local_patches ${patches_dir}/${CMAKE_MATCH_1})
    endif()
endforeach()
file(GLOB old_patches ${patches_dir}/*.patch)
if(local_patches)
    list(REMOVE_ITEM old_patches ${local_patches})
endif()
if(old_patches)
    file(REMOVE ${old_patches})
endif()

set(number 0)
foreach(line IN LISTS lines)
    math(EXPR number "${number} + 1")
    if(line MATCHES "^local[ \t]+([^ \t]+)$")
        set(name ${CMAKE_MATCH_1})
        string(LENGTH "000${number}" digits)
        math(EXPR start "${digits} - 4")
        string(SUBSTRING "000${number}" ${start} 4 prefix)
        if(NOT EXISTS ${patches_dir}/${name} OR NOT name MATCHES "^${prefix}-.+\\.patch$")
            message(FATAL_ERROR "local patch ${name}: missing, or not numbered ${prefix} (its place in upstream.txt)")
        endif()
        continue()
    endif()
    string(REGEX REPLACE "[ \t]+" ";" fields "${line}")
    list(POP_FRONT fields commit)
    execute_process(
        COMMAND ${GIT} -C ${UXPLAY_DIR} format-patch -1 ${commit} --no-signature --start-number ${number}
                -o ${patches_dir} -- ${fields}
        RESULT_VARIABLE result
        ERROR_VARIABLE error)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "git format-patch ${commit} failed (fetch UxPlay's upstream history first):\n${error}")
    endif()
endforeach()
list(LENGTH local_patches kept)
math(EXPR written "${number} - ${kept}")
message(STATUS "${written} upstream patch(es) written to ${patches_dir}, ${kept} local one(s) kept")
