# Finds the two libraries UxPlay's lib/ needs: OpenSSL 3 (libcrypto) and libplist 2.x.
#
# AIRCAST_DEPS_PREFIX, when set, is searched first and only: a prefix with include/ and lib/ as installed by the
# deps builder (native/deps), one per ABI. It is added to CMAKE_FIND_ROOT_PATH too, so that the Android
# toolchain, which only searches its own sysroot and the find root, sees it as well. Static libraries are preferred
# there. Without a prefix, the system's (the native host image's) are used.
#
# Defines OpenSSL::Crypto (CMake's own FindOpenSSL), aircast::plist, and AIRCAST_PLIST_DEFINITIONS: the PLIST_210
# and PLIST_230 switches that lib/CMakeLists.txt derives from the libplist version.
include_guard(GLOBAL)
include(CheckSymbolExists)

if(AIRCAST_DEPS_PREFIX)
    get_filename_component(AIRCAST_DEPS_PREFIX ${AIRCAST_DEPS_PREFIX} ABSOLUTE)
    list(PREPEND CMAKE_PREFIX_PATH ${AIRCAST_DEPS_PREFIX})
    list(PREPEND CMAKE_FIND_ROOT_PATH ${AIRCAST_DEPS_PREFIX})
    # Point FindOpenSSL at the prefix's files directly: no search, so no re-rooting by the toolchain.
    set(OPENSSL_ROOT_DIR ${AIRCAST_DEPS_PREFIX})
    set(OPENSSL_USE_STATIC_LIBS TRUE)
    set(OPENSSL_INCLUDE_DIR ${AIRCAST_DEPS_PREFIX}/include CACHE PATH "OpenSSL headers")
    set(OPENSSL_CRYPTO_LIBRARY ${AIRCAST_DEPS_PREFIX}/lib/libcrypto.a CACHE FILEPATH "OpenSSL libcrypto")
    set(aircast_plist_hints NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH PATHS ${AIRCAST_DEPS_PREFIX})
    set(aircast_plist_names libplist-2.0.a plist-2.0)
else()
    set(aircast_plist_hints)
    set(aircast_plist_names plist-2.0)
endif()

find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)

find_path(AIRCAST_PLIST_INCLUDE_DIR plist/plist.h ${aircast_plist_hints} PATH_SUFFIXES include)
find_library(AIRCAST_PLIST_LIBRARY NAMES ${aircast_plist_names} ${aircast_plist_hints} PATH_SUFFIXES lib)
if(NOT AIRCAST_PLIST_INCLUDE_DIR OR NOT AIRCAST_PLIST_LIBRARY)
    message(FATAL_ERROR "libplist 2.x not found (include: ${AIRCAST_PLIST_INCLUDE_DIR}, "
                        "library: ${AIRCAST_PLIST_LIBRARY}); set AIRCAST_DEPS_PREFIX")
endif()
add_library(aircast_plist UNKNOWN IMPORTED GLOBAL)
set_target_properties(aircast_plist PROPERTIES
    IMPORTED_LOCATION ${AIRCAST_PLIST_LIBRARY}
    INTERFACE_INCLUDE_DIRECTORIES ${AIRCAST_PLIST_INCLUDE_DIR})
add_library(aircast::plist ALIAS aircast_plist)

# lib/ switches on the libplist version: PLIST_210 (plist_get_data_ptr, 2.1.0) and PLIST_230 (plist_mem_free,
# 2.3.0). Read them from the header rather than from pkg-config, which the Android prefix need not carry; the
# checks only compile (no link), so they work the same when cross-compiling.
set(CMAKE_REQUIRED_INCLUDES ${AIRCAST_PLIST_INCLUDE_DIR})
set(aircast_saved_try_type ${CMAKE_TRY_COMPILE_TARGET_TYPE})
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
check_symbol_exists(plist_get_data_ptr plist/plist.h AIRCAST_PLIST_HAS_DATA_PTR)
check_symbol_exists(plist_mem_free plist/plist.h AIRCAST_PLIST_HAS_MEM_FREE)
set(CMAKE_TRY_COMPILE_TARGET_TYPE ${aircast_saved_try_type})
unset(CMAKE_REQUIRED_INCLUDES)
set(AIRCAST_PLIST_DEFINITIONS)
if(AIRCAST_PLIST_HAS_DATA_PTR)
    list(APPEND AIRCAST_PLIST_DEFINITIONS PLIST_210)
endif()
if(AIRCAST_PLIST_HAS_MEM_FREE)
    list(APPEND AIRCAST_PLIST_DEFINITIONS PLIST_230)
endif()
message(STATUS "aircast: OpenSSL ${OPENSSL_VERSION}, libplist ${AIRCAST_PLIST_LIBRARY} (${AIRCAST_PLIST_DEFINITIONS})")
