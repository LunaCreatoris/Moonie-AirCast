# libaircast.so for the app: the native tree (native/) built by the NDK toolchain for one ABI, linked into one
# shared library. Gradle runs this once per ABI of config/abis.txt and passes AIRCAST_DEPS_ROOT, the folder that
# holds one prefix of static OpenSSL and libplist per ABI (build/deps/<abi>, made by `just deps`).
cmake_minimum_required(VERSION 3.22)

project(aircast_app LANGUAGES C CXX)

if(NOT ANDROID)
    message(FATAL_ERROR "app/native builds libaircast.so for Android only; host builds use native/ directly")
endif()

set(aircast_app_deps "${AIRCAST_DEPS_ROOT}/${ANDROID_ABI}")
foreach(f lib/libcrypto.a lib/libplist-2.0.a include/openssl/ssl.h include/plist/plist.h)
    if(NOT EXISTS "${aircast_app_deps}/${f}")
        message(FATAL_ERROR "Native dependencies for ${ANDROID_ABI} are missing (${aircast_app_deps}/${f}): "
                            "run `just deps` to build them into build/deps/<abi>")
    endif()
endforeach()
set(AIRCAST_DEPS_PREFIX "${aircast_app_deps}" CACHE PATH "Prefix holding OpenSSL and libplist for this ABI" FORCE)

add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../../native ${CMAKE_BINARY_DIR}/native)

# The objects of aircast_android (the JNI bridge and the Android adapters) go into the library itself; the engine
# core, UxPlay's lib/ and the shim are pulled in as needed; static OpenSSL and libplist come with lib/ (their
# imported targets are scoped to native/, so they are not named here).
add_library(aircast SHARED)
target_link_libraries(aircast PRIVATE
    aircast_android
    aircast::core
    aircast::uxplay
    aircast::dns_sd_shim)
# Only JNI_OnLoad is exported (it registers every native method); 16 KB pages for Android 15+ devices.
target_link_options(aircast PRIVATE
    -Wl,-z,max-page-size=16384
    -Wl,--no-undefined
    -Wl,--gc-sections
    -Wl,--version-script=${CMAKE_CURRENT_LIST_DIR}/exports.map)
set_target_properties(aircast PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/exports.map)
