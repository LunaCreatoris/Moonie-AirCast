# Moonie AirCast: the native build (UxPlay's lib/, the dns_sd shim, the engine core, the Android adapters).
#
# One tree for the host (tests, in the native host image) and for Android (the NDK toolchain, one build per ABI
# of config/abis.txt). Configure with:
#   host:    cmake -S native -B <dir> -DAIRCAST_BUILD_TESTS=ON
#   Android: cmake -S native -B <dir> -DCMAKE_TOOLCHAIN_FILE=<ndk>/build/cmake/android.toolchain.cmake
#            -DANDROID_ABI=<abi> -DANDROID_PLATFORM=android-<minSdk> -DAIRCAST_DEPS_PREFIX=<deps prefix of abi>
#
# Hooks for the other parts of the native tree (each is discovered, never listed by hand):
#   src/core/CMakeLists.txt       added when present (the engine core).
#   src/android/CMakeLists.txt    added when present and building for Android (the Android adapters, libaircast).
#   tests/<suite>/CMakeLists.txt  added when present and AIRCAST_BUILD_TESTS is ON; tests/fakes first.
# Each of them may use these targets and helpers, defined before they are added:
#   aircast::headers       the frozen public headers (native/include): aircast/aircast.h, aircast/events.h.
#   aircast::uxplay        UxPlay's lib/ (target airplay) with its llhttp and playfair parts, OpenSSL, libplist.
#                          Include its headers as "raop.h", "dnssd.h", "logger.h", ... (lib/ is on the path).
#   aircast::dns_sd_shim   the seven DNS-SD calls of lib/dnssd.c over ac_mdns_port; aircast/dns_sd_shim.h.
#   aircast::alac_decoder  Apple's ALAC decoder (third_party/alac, cmake/alac.cmake); aircast::alac_encoder in
#                          test builds only.
#   OpenSSL::Crypto, aircast::plist
#   aircast_strict_warnings(<target>)   -Wall -Wextra -Werror (our own code only, never lib/).
#   aircast_add_test(<name> SOURCES <files...> [LIBS <targets...>] [LABELS <labels...>])
#                          one test executable registered with CTest; tests run in parallel (ctest -j JOBS).
cmake_minimum_required(VERSION 3.22)

project(aircast VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

option(AIRCAST_BUILD_TESTS "Build the native test suites (host builds)" OFF)
set(AIRCAST_SANITIZERS "" CACHE STRING "Comma-separated -fsanitize list for every target, e.g. address,undefined")
set(AIRCAST_DEPS_PREFIX "" CACHE PATH "Prefix holding OpenSSL and libplist (include/, lib/) for this target")

set(AIRCAST_NATIVE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(AIRCAST_UXPLAY_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/UxPlay CACHE PATH "UxPlay checkout (submodule)")

if(AIRCAST_SANITIZERS)
    add_compile_options(-fsanitize=${AIRCAST_SANITIZERS} -fno-omit-frame-pointer -fno-sanitize-recover=all)
    add_link_options(-fsanitize=${AIRCAST_SANITIZERS})
endif()

function(aircast_strict_warnings target)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
endfunction()

add_library(aircast_headers INTERFACE)
target_include_directories(aircast_headers INTERFACE ${AIRCAST_NATIVE_DIR}/include)
add_library(aircast::headers ALIAS aircast_headers)

include(cmake/aircast_deps.cmake)
add_subdirectory(src/dns_sd_shim)
include(cmake/uxplay_lib.cmake)
include(cmake/alac.cmake)

if(EXISTS ${AIRCAST_NATIVE_DIR}/src/core/CMakeLists.txt)
    add_subdirectory(src/core)
endif()
if(ANDROID AND EXISTS ${AIRCAST_NATIVE_DIR}/src/android/CMakeLists.txt)
    add_subdirectory(src/android)
endif()

if(AIRCAST_BUILD_TESTS)
    enable_testing()

    function(aircast_add_test name)
        cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "SOURCES;LIBS;LABELS")
        add_executable(${name} ${ARG_SOURCES})
        target_link_libraries(${name} PRIVATE ${ARG_LIBS})
        add_test(NAME ${name} COMMAND ${name})
        # Each test gets its own scratch folder, so tests never share files and can run in parallel.
        set(scratch ${CMAKE_CURRENT_BINARY_DIR}/scratch/${name})
        file(MAKE_DIRECTORY ${scratch})
        set_tests_properties(${name} PROPERTIES WORKING_DIRECTORY ${scratch} TIMEOUT 120)
        if(ARG_LABELS)
            set_tests_properties(${name} PROPERTIES LABELS "${ARG_LABELS}")
        endif()
    endfunction()

    file(GLOB aircast_test_suites RELATIVE ${AIRCAST_NATIVE_DIR}/tests ${AIRCAST_NATIVE_DIR}/tests/*/CMakeLists.txt)
    list(TRANSFORM aircast_test_suites REPLACE "/CMakeLists.txt$" "")
    list(SORT aircast_test_suites)
    # Fakes are shared by the other suites: add them first.
    if("fakes" IN_LIST aircast_test_suites)
        list(REMOVE_ITEM aircast_test_suites fakes)
        list(PREPEND aircast_test_suites fakes)
    endif()
    foreach(suite IN LISTS aircast_test_suites)
        add_subdirectory(tests/${suite})
    endforeach()
endif()
