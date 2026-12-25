# Proves the drift test fails on drift: one pinned file missing from lib/, one unexpected file added.
# Usage: cmake -DLIB_DIR=<UxPlay/lib> -DEXPECTED=<uxplay_lib_files.txt> -DDRIFT=<drift.cmake> -DWORK=<dir>
#        -P drift_self_test.cmake
file(REMOVE_RECURSE ${WORK}/lib)
file(MAKE_DIRECTORY ${WORK}/lib)
file(STRINGS ${EXPECTED} expected REGEX "^[^#]")
list(POP_FRONT expected dropped)
foreach(name IN LISTS expected)
    file(WRITE ${WORK}/lib/${name} "")
endforeach()
file(WRITE ${WORK}/lib/unexpected.c "")

execute_process(COMMAND ${CMAKE_COMMAND} -DLIB_DIR=${WORK}/lib -DEXPECTED=${EXPECTED} -P ${DRIFT}
                RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(result EQUAL 0)
    message(FATAL_ERROR "drift test passed on a drifted lib/")
endif()
if(NOT err MATCHES "added: unexpected\\.c" OR NOT err MATCHES "removed: ${dropped}")
    message(FATAL_ERROR "drift test failed without naming the drift:\n${err}")
endif()

# And it passes on an exact copy.
file(REMOVE ${WORK}/lib/unexpected.c)
file(WRITE ${WORK}/lib/${dropped} "")
execute_process(COMMAND ${CMAKE_COMMAND} -DLIB_DIR=${WORK}/lib -DEXPECTED=${EXPECTED} -P ${DRIFT}
                RESULT_VARIABLE result ERROR_VARIABLE err)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "drift test failed on a matching lib/:\n${err}")
endif()
message(STATUS "drift test catches drift and passes on a match")
