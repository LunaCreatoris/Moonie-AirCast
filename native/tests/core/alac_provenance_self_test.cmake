# Self test of alac_provenance.cmake: it passes on an unchanged copy of the vendored folder and fails when a
# file is changed, added or removed.
# Usage: cmake -DALAC_DIR=<dir> -DCHECK=<alac_provenance.cmake> -DWORK=<scratch dir> -P alac_provenance_self_test.cmake
cmake_minimum_required(VERSION 3.22)
if(NOT ALAC_DIR OR NOT CHECK OR NOT WORK)
    message(FATAL_ERROR "usage: cmake -DALAC_DIR=<dir> -DCHECK=<file> -DWORK=<dir> -P alac_provenance_self_test.cmake")
endif()

# Runs the check on a fresh copy of the folder after edit (a CMake snippet using ${copy}); expect is 0 or 1.
function(provenance_case name edit expect)
    set(copy ${WORK}/${name})
    # The scratch copy is emptied and refilled in place, never removed and recreated (see the share rules).
    file(MAKE_DIRECTORY ${copy})
    file(GLOB_RECURSE old LIST_DIRECTORIES false ${copy}/*)
    if(old)
        file(REMOVE ${old})
    endif()
    file(GLOB_RECURSE sources LIST_DIRECTORIES false RELATIVE ${ALAC_DIR} ${ALAC_DIR}/*)
    list(FILTER sources EXCLUDE REGEX "(^|/)(\\.DS_Store|\\._[^/]*|\\.smbdelete[^/]*)$")
    foreach(f IN LISTS sources)
        get_filename_component(dir ${copy}/${f} DIRECTORY)
        file(MAKE_DIRECTORY ${dir})
        file(COPY_FILE ${ALAC_DIR}/${f} ${copy}/${f})
    endforeach()
    cmake_language(EVAL CODE "${edit}")
    execute_process(COMMAND ${CMAKE_COMMAND} -DALAC_DIR=${copy} -P ${CHECK}
                    RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
    if(result EQUAL 0)
        set(got 0)
    else()
        set(got 1)
    endif()
    if(NOT got EQUAL expect)
        message(FATAL_ERROR "provenance case ${name}: exit ${result}, expected failure=${expect}")
    endif()
endfunction()

provenance_case(unchanged "" 0)
provenance_case(our_files_ignored "file(APPEND \${copy}/NOTICE \"x\")" 0)
provenance_case(changed "file(APPEND \${copy}/codec/ALACDecoder.cpp \"// x\\n\")" 1)
provenance_case(added "file(WRITE \${copy}/codec/extra.c \"\")" 1)
provenance_case(removed "file(REMOVE \${copy}/codec/ag_dec.c)" 1)
provenance_case(no_record "file(REMOVE \${copy}/PROVENANCE.txt)" 1)
message(STATUS "alac_provenance.cmake self test passed")
