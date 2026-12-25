# Moonie AirCast native core: the engine behind native/include/aircast/aircast.h, over UxPlay's lib/.
#
# Target aircast_core (static, alias aircast::core), added by native/CMakeLists.txt when this file exists. It
# links aircast::uxplay and aircast::dns_sd_shim, and Apple's ALAC decoder (aircast::alac_decoder). Sanitizers
# come from the tree (AIRCAST_SANITIZERS).
# Version values for ac_version_string: AIRCAST_VERSION is the project version, AIRCAST_UXPLAY_TAG a cache
# variable, the OpenSSL and libplist versions are read from config/versions.properties, the ABI comes from the
# toolchain.

set(AIRCAST_UXPLAY_TAG "v1.73.7" CACHE STRING "UxPlay tag of native/third_party/UxPlay")
set(AIRCAST_CORE_REPO_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../..)

# Reads key from config/versions.properties into out.
function(aircast_core_property key out)
    file(STRINGS "${AIRCAST_CORE_REPO_ROOT}/config/versions.properties" lines REGEX "^${key}=")
    if(NOT lines)
        message(FATAL_ERROR "config/versions.properties has no ${key}")
    endif()
    list(GET lines 0 line)
    string(REGEX REPLACE "^${key}=" "" value "${line}")
    set(${out} "${value}" PARENT_SCOPE)
endfunction()

aircast_core_property("openssl.version" aircast_core_openssl_version)
aircast_core_property("libplist.version" aircast_core_libplist_version)
if(ANDROID_ABI)
    set(aircast_core_abi "${ANDROID_ABI}")
else()
    set(aircast_core_abi "${CMAKE_SYSTEM_PROCESSOR}")
endif()

add_library(aircast_core STATIC
    ac_audio_pipeline.c
    ac_alac.cpp
    ac_backend_uxplay.c
    ac_device_id.c
    ac_dmap.c
    ac_engine.c
    ac_media_api.c
    ac_media_clock.c
    ac_pin.c
    ac_queue.c
    ac_raop_adapter.c
    ac_store_file.c
    ac_util.c
    ac_version.c
    ac_volume.c
)
target_include_directories(aircast_core PUBLIC ${CMAKE_CURRENT_LIST_DIR})
find_package(Threads REQUIRED)
target_link_libraries(aircast_core PUBLIC aircast::headers aircast::uxplay aircast::dns_sd_shim Threads::Threads)
# The volume mapping uses pow and log10: libm where the C library keeps it apart.
find_library(AIRCAST_CORE_LIBM m)
if(AIRCAST_CORE_LIBM)
    target_link_libraries(aircast_core PUBLIC ${AIRCAST_CORE_LIBM})
endif()
# The ALAC decoder (ac_alac.cpp) is C++ without exceptions or RTTI, so the core needs no C++ runtime library: the
# app builds with ANDROID_STL=c++_static for the C++ headers only (<new>), and nothing of libc++ is linked in.
target_link_libraries(aircast_core PRIVATE aircast::alac_decoder)
target_compile_options(aircast_core PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti>)
aircast_strict_warnings(aircast_core)
target_compile_options(aircast_core PRIVATE -Wshadow)
target_compile_definitions(aircast_core PRIVATE
    AIRCAST_VERSION="${PROJECT_VERSION}"
    AIRCAST_UXPLAY_TAG="${AIRCAST_UXPLAY_TAG}"
    AIRCAST_OPENSSL_VERSION="${aircast_core_openssl_version}"
    AIRCAST_LIBPLIST_VERSION="${aircast_core_libplist_version}"
    AIRCAST_ABI="${aircast_core_abi}")
add_library(aircast::core ALIAS aircast_core)
