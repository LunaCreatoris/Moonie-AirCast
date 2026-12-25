# Builds UxPlay's lib/ (native/third_party/UxPlay, never modified) as the static target `airplay`.
#
# The sources are a copy of lib/ under the build tree with the upstream fixes of native/patches/uxplay applied
# (uxplay_patches.cmake); the configure step fails if one of them does not apply.
#
# Upstream's lib/CMakeLists.txt is not used: it needs pkg-config, adds -march=native on x86 and finds a system
# dns_sd. This file keeps its sources and its definitions (STANDALONE, NOHOLD, OPENSSL_API_COMPAT, the POSIX and
# large-file switches, PLIST_210 / PLIST_230) and drops the rest: no -march=native, no X11, no HAVE_LIBDL (lib/
# links the dns_sd shim instead of loading libdns_sd at run time).
#
# The source list is globbed, like upstream's aux_source_directory. tests/lib's drift test pins the full file
# list of lib/, so a submodule bump that adds, removes or renames a file fails until this file is reviewed.
include_guard(GLOBAL)
include(${CMAKE_CURRENT_LIST_DIR}/uxplay_patches.cmake)

# The submodule's own lib/ (what the drift test watches) and the patched copy that is built.
set(AIRCAST_UXPLAY_SOURCE_LIB_DIR ${AIRCAST_UXPLAY_DIR}/lib)
aircast_uxplay_patched_lib(${AIRCAST_UXPLAY_SOURCE_LIB_DIR} ${CMAKE_BINARY_DIR}/uxplay-patched AIRCAST_UXPLAY_LIB_DIR)

# Definitions taken from upstream's lib/CMakeLists.txt (Linux branch) and the top-level CMakeLists.txt.
set(AIRCAST_UXPLAY_DEFINITIONS
    STANDALONE
    __STDC_CONSTANT_MACROS
    __STDC_LIMIT_MACROS
    TARGET_POSIX
    _LINUX
    _REENTRANT
    _LARGEFILE64_SOURCE
    _FILE_OFFSET_BITS=64
    NOHOLD
    ${AIRCAST_PLIST_DEFINITIONS})

# lib/ is third-party code: built with upstream's own warning level, never with -Werror.
set(AIRCAST_UXPLAY_OPTIONS -Wall)

file(GLOB aircast_llhttp_sources CONFIGURE_DEPENDS ${AIRCAST_UXPLAY_LIB_DIR}/llhttp/*.c)
add_library(aircast_uxplay_llhttp STATIC ${aircast_llhttp_sources})
target_include_directories(aircast_uxplay_llhttp PUBLIC ${AIRCAST_UXPLAY_LIB_DIR}/llhttp)
target_compile_options(aircast_uxplay_llhttp PRIVATE ${AIRCAST_UXPLAY_OPTIONS})

file(GLOB aircast_playfair_sources CONFIGURE_DEPENDS ${AIRCAST_UXPLAY_LIB_DIR}/playfair/*.c)
add_library(aircast_uxplay_playfair STATIC ${aircast_playfair_sources})
target_include_directories(aircast_uxplay_playfair PUBLIC ${AIRCAST_UXPLAY_LIB_DIR}/playfair)
target_compile_options(aircast_uxplay_playfair PRIVATE ${AIRCAST_UXPLAY_OPTIONS})
# playfair's FairPlay decryption (hand_garble.c, sap_hash.c, ...) is obfuscated integer arithmetic that relies on
# two's complement wrap of signed ints: -fwrapv makes that defined, as it is for the vendored ALAC codec, and the
# matching sanitizer check (signed-integer-overflow) is turned off for this target only. Shifts stay checked (local
# patch 0016 fixed the one that overflowed), and every table index taken from the client is bounded by the local
# patches 0013 and 0015.
target_compile_options(aircast_uxplay_playfair PRIVATE -fwrapv)
if(AIRCAST_SANITIZERS)
    target_compile_options(aircast_uxplay_playfair PRIVATE -fno-sanitize=signed-integer-overflow)
endif()

file(GLOB aircast_uxplay_sources CONFIGURE_DEPENDS ${AIRCAST_UXPLAY_LIB_DIR}/*.c)
add_library(airplay STATIC ${aircast_uxplay_sources})
target_include_directories(airplay PUBLIC ${AIRCAST_UXPLAY_LIB_DIR})
target_compile_definitions(airplay
    PUBLIC OPENSSL_API_COMPAT=0x10101000L
    PRIVATE ${AIRCAST_UXPLAY_DEFINITIONS})
target_compile_options(airplay PRIVATE ${AIRCAST_UXPLAY_OPTIONS})
find_package(Threads REQUIRED)
target_link_libraries(airplay
    PUBLIC aircast_uxplay_playfair aircast_uxplay_llhttp aircast::plist OpenSSL::Crypto Threads::Threads
    PRIVATE aircast_dns_sd_shim)
# lib/ calls libm (pow, log10, ...): its own executable used to get it through GStreamer.
find_library(AIRCAST_LIBM m)
if(AIRCAST_LIBM)
    target_link_libraries(airplay PUBLIC ${AIRCAST_LIBM})
endif()
# The shim is a link dependency of lib/, not part of its public face: consumers that bind the shim link
# aircast::dns_sd_shim themselves. As airplay is static, CMake still carries the shim to the final link.
add_library(aircast::uxplay ALIAS airplay)
