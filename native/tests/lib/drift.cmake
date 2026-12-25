# Drift test: fails when the files of UxPlay's lib/ differ from the pinned list.
# Usage: cmake -DLIB_DIR=<UxPlay/lib> -DEXPECTED=<uxplay_lib_files.txt> -P drift.cmake
if(NOT LIB_DIR OR NOT EXPECTED)
    message(FATAL_ERROR "usage: cmake -DLIB_DIR=<dir> -DEXPECTED=<file> -P drift.cmake")
endif()

file(GLOB_RECURSE actual LIST_DIRECTORIES false RELATIVE ${LIB_DIR} ${LIB_DIR}/*)
# Leftovers of the file share and of macOS are not part of the checkout.
list(FILTER actual EXCLUDE REGEX "(^|/)(\\.DS_Store|\\._[^/]*|\\.smbdelete[^/]*)$")
list(SORT actual COMPARE STRING)

file(STRINGS ${EXPECTED} expected REGEX "^[^#]")
list(SORT expected COMPARE STRING)

set(added ${actual})
list(REMOVE_ITEM added ${expected})
set(removed ${expected})
list(REMOVE_ITEM removed ${actual})

if(added OR removed)
    list(JOIN added ", " added_text)
    list(JOIN removed ", " removed_text)
    message(FATAL_ERROR "UxPlay lib/ drifted from ${EXPECTED}\n"
                        "  added: ${added_text}\n  removed: ${removed_text}\n"
                        "Review native/cmake/uxplay_lib.cmake against the new lib/, then update the list.")
endif()
list(LENGTH actual count)
message(STATUS "UxPlay lib/ matches the pinned list (${count} files)")
