# Tests of UxPlay's lib/ build and of the dns_sd shim (host only). Run with ctest -j JOBS; label "lib".
add_library(aircast_tests_lib_support STATIC fake_mdns.c pair_client.c uxplay_harness.c)
target_include_directories(aircast_tests_lib_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(aircast_tests_lib_support PUBLIC aircast::uxplay aircast::dns_sd_shim aircast::headers)
aircast_strict_warnings(aircast_tests_lib_support)

aircast_add_test(lib_dns_sd_shim SOURCES test_dns_sd_shim.c LIBS aircast_tests_lib_support LABELS lib)
aircast_strict_warnings(lib_dns_sd_shim)

aircast_add_test(lib_txt_golden SOURCES test_txt_golden.c LIBS aircast_tests_lib_support LABELS lib)
target_compile_definitions(lib_txt_golden PRIVATE AIRCAST_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/goldens")
aircast_strict_warnings(lib_txt_golden)

aircast_add_test(lib_loopback SOURCES test_loopback.c LIBS aircast_tests_lib_support LABELS lib)
aircast_strict_warnings(lib_loopback)

aircast_add_test(lib_pin_pairing SOURCES test_pin_pairing.c LIBS aircast_tests_lib_support LABELS lib)
aircast_strict_warnings(lib_pin_pairing)

aircast_add_test(lib_pin_set_threads SOURCES test_pin_set_threads.c LIBS aircast_tests_lib_support LABELS lib)
aircast_strict_warnings(lib_pin_set_threads)

aircast_add_test(lib_pair_verify SOURCES test_pair_verify.c LIBS aircast_tests_lib_support LABELS lib)
aircast_strict_warnings(lib_pair_verify)

aircast_add_test(lib_pairing_identity SOURCES test_pairing_identity.c LIBS aircast_tests_lib_support LABELS lib)
aircast_strict_warnings(lib_pairing_identity)

aircast_add_test(lib_break_dns_sd_shim SOURCES test_break_dns_sd_shim.c LIBS aircast_tests_lib_support LABELS lib)
aircast_strict_warnings(lib_break_dns_sd_shim)

aircast_add_test(lib_http_body_cap SOURCES test_http_body_cap.c LIBS aircast_tests_lib_support LABELS lib)
aircast_strict_warnings(lib_http_body_cap)

# Breaker repros: pair-setup-pin steps out of order against the real lib/, one CTest test per case (each case
# runs its server in a child process, so a crash fails that case only).
add_executable(lib_break_pairing_order test_break_pairing_order.c)
target_link_libraries(lib_break_pairing_order PRIVATE aircast_tests_lib_support)
aircast_strict_warnings(lib_break_pairing_order)
set(lib_break_scratch ${CMAKE_CURRENT_BINARY_DIR}/scratch/lib_break_pairing_order)
file(MAKE_DIRECTORY ${lib_break_scratch})
foreach(case step2_first step3_first step2_retried_after_refusal step3_after_refused_step2
             step3_forged_after_step1)
    add_test(NAME lib_break_pairing_order.${case} COMMAND lib_break_pairing_order ${case})
    set_tests_properties(lib_break_pairing_order.${case} PROPERTIES LABELS lib TIMEOUT 120
                         WORKING_DIRECTORY ${lib_break_scratch})
endforeach()

add_test(NAME lib_drift
         COMMAND ${CMAKE_COMMAND} -DLIB_DIR=${AIRCAST_UXPLAY_SOURCE_LIB_DIR}
                 -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/uxplay_lib_files.txt -P ${CMAKE_CURRENT_SOURCE_DIR}/drift.cmake)
set_tests_properties(lib_drift PROPERTIES LABELS lib)

add_test(NAME lib_drift_self_test
         COMMAND ${CMAKE_COMMAND} -DLIB_DIR=${AIRCAST_UXPLAY_SOURCE_LIB_DIR}
                 -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/uxplay_lib_files.txt
                 -DDRIFT=${CMAKE_CURRENT_SOURCE_DIR}/drift.cmake -DWORK=${CMAKE_CURRENT_BINARY_DIR}/drift_self_test
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/drift_self_test.cmake)
set_tests_properties(lib_drift_self_test PROPERTIES LABELS lib)

# The upstream fixes carried in native/patches/uxplay: each one still applies on top of the ones before it, on
# the submodule's own lib/ (one test per patch, discovered), and the patch step itself behaves.
file(GLOB aircast_uxplay_patch_files ${AIRCAST_UXPLAY_PATCHES_DIR}/*.patch)
list(SORT aircast_uxplay_patch_files COMPARE STRING)
set(patch_count 0)
foreach(patch IN LISTS aircast_uxplay_patch_files)
    math(EXPR patch_count "${patch_count} + 1")
    cmake_path(GET patch FILENAME patch_name)
    string(REGEX MATCH "^[0-9]+" patch_number "${patch_name}")
    add_test(NAME lib_patch_applies_${patch_number}
             COMMAND ${CMAKE_COMMAND} -DLIB_DIR=${AIRCAST_UXPLAY_SOURCE_LIB_DIR} -DPATCH_COUNT=${patch_count}
                     -DWORK=${CMAKE_CURRENT_BINARY_DIR}/patch_applies/${patch_number}
                     -P ${AIRCAST_NATIVE_DIR}/cmake/uxplay_patches.cmake)
    set_tests_properties(lib_patch_applies_${patch_number} PROPERTIES LABELS lib)
endforeach()

add_test(NAME lib_patches_self_test
         COMMAND ${CMAKE_COMMAND} -DLIB_DIR=${AIRCAST_UXPLAY_SOURCE_LIB_DIR}
                 -DPATCHES_DIR=${AIRCAST_UXPLAY_PATCHES_DIR} -DSTEP=${AIRCAST_NATIVE_DIR}/cmake/uxplay_patches.cmake
                 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/patches_self_test
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/patches_self_test.cmake)
set_tests_properties(lib_patches_self_test PROPERTIES LABELS lib)

# An incremental build (no configure by hand, as the Gradle/NDK build does) redoes the patched copy when a
# patch is added, removed, renamed or changed, or when a file is added to lib/.
add_test(NAME lib_patches_rebuild_test
         COMMAND ${CMAKE_COMMAND} -DLIB_DIR=${AIRCAST_UXPLAY_SOURCE_LIB_DIR}
                 -DPATCHES_DIR=${AIRCAST_UXPLAY_PATCHES_DIR} -DSTEP=${AIRCAST_NATIVE_DIR}/cmake/uxplay_patches.cmake
                 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/patches_rebuild_test "-DGENERATOR=${CMAKE_GENERATOR}"
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/patches_rebuild_test.cmake)
set_tests_properties(lib_patches_rebuild_test PROPERTIES LABELS lib TIMEOUT 300)

# Breaker round 3 repros: the request body cap of native/patches 0010, one CTest test per case.
add_executable(lib_break3_http_body test_break3_http_body.c)
target_link_libraries(lib_break3_http_body PRIVATE aircast_tests_lib_support)
aircast_strict_warnings(lib_break3_http_body)
foreach(case chunked_body_at_the_cap pipelined_request_is_not_counted_in_the_first_ones_cap)
    add_test(NAME lib_break3_http_body.${case} COMMAND lib_break3_http_body ${case})
    set_tests_properties(lib_break3_http_body.${case} PROPERTIES LABELS lib TIMEOUT 120)
endforeach()
