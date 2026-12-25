# Tests of the engine core (host only), label "core": pure unit tests on fakes (virtual clock, seeded random,
# fake protocol backend and ports) plus one integration test against the real UxPlay lib/ on 127.0.0.1.
add_library(aircast_tests_core_fakes STATIC fakes.c)
target_include_directories(aircast_tests_core_fakes PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(aircast_tests_core_fakes PUBLIC aircast::core)
aircast_strict_warnings(aircast_tests_core_fakes)

# The suites run one CTest test per case, never as a whole binary: a failing case does not hide the others, and a
# skipped one (no 127.0.0.2 on this host, see check.h SKIP_CASE) shows as skipped on its own. SUITE_<name> lists the
# cases of test_<name>.c; core_cases_registered fails when it misses a case of the binary's table.
set(SUITE_admission
    session_id_mismatch_is_refused second_client_is_refused_at_setup admitted_client_takes_over
    stranger_cannot_start_a_pairing_over_the_owner newcomer_pairs_and_takes_over failed_setup_admits_nobody)
set(SUITE_break2_pairing
    unadmitted_connection_does_not_hold_the_receiver takeover_needs_an_admitted_client
    rejection_limit_holds_past_its_table rejection_limit_holds_far_past_its_table)
set(aircast_core_per_case_suites admission break2_pairing)

# Every other test_<name>.c beside this file is one test executable, core_<name>, run as a whole.
file(GLOB aircast_core_tests RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS test_*.c)
set(aircast_core_registered "")
foreach(source IN LISTS aircast_core_tests)
    string(REGEX REPLACE "^test_(.*)\\.c$" "\\1" suite "${source}")
    set(name core_${suite})
    if(suite IN_LIST aircast_core_per_case_suites)
        add_executable(${name} ${source})
        target_link_libraries(${name} PRIVATE aircast_tests_core_fakes)
        foreach(case IN LISTS SUITE_${suite})
            add_test(NAME ${name}.${case} COMMAND ${name} ${case})
            set(scratch ${CMAKE_CURRENT_BINARY_DIR}/scratch/${name}.${case})
            file(MAKE_DIRECTORY ${scratch})
            set_tests_properties(${name}.${case} PROPERTIES LABELS core TIMEOUT 120 WORKING_DIRECTORY ${scratch}
                                 SKIP_RETURN_CODE 77)
        endforeach()
        list(JOIN SUITE_${suite} "," joined)
        list(APPEND aircast_core_registered "${suite}:${joined}")
    else()
        aircast_add_test(${name} SOURCES ${source} LIBS aircast_tests_core_fakes LABELS core)
    endif()
    aircast_strict_warnings(${name})
endforeach()

# The per-case lists hold every case of their binary's table (the check of the Android host tests, limited to these
# suites), and the check itself fails when a list misses a case.
list(JOIN aircast_core_per_case_suites "," aircast_core_per_case_names)
add_test(NAME core_cases_registered
         COMMAND ${CMAKE_COMMAND} -DTESTS_DIR=${CMAKE_CURRENT_SOURCE_DIR} "-DREGISTERED=${aircast_core_registered}"
                 -DNAMES=${aircast_core_per_case_names} -P ${AIRCAST_NATIVE_DIR}/tests/android/check_cases.cmake)
# The self-test drops the first admission case from the list: the check must name the difference.
set(aircast_core_admission_short ${SUITE_admission})
list(REMOVE_AT aircast_core_admission_short 0)
list(JOIN aircast_core_admission_short "," aircast_core_admission_short)
add_test(NAME core_cases_registered_self_test
         COMMAND ${CMAKE_COMMAND} -DTESTS_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                 "-DREGISTERED=admission:${aircast_core_admission_short}" -DNAMES=admission
                 -P ${AIRCAST_NATIVE_DIR}/tests/android/check_cases.cmake)
set_tests_properties(core_cases_registered_self_test PROPERTIES
                     PASS_REGULAR_EXPRESSION "differ from SUITE_admission")
set_tests_properties(core_cases_registered core_cases_registered_self_test PROPERTIES LABELS core)

# The ALAC decoder test round-trips through Apple's vendored encoder (test builds only), behind a C interface.
add_library(aircast_tests_alac_encoder STATIC alac_encoder.cpp)
target_include_directories(aircast_tests_alac_encoder PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(aircast_tests_alac_encoder PUBLIC aircast::alac_encoder)
aircast_strict_warnings(aircast_tests_alac_encoder)
target_link_libraries(core_alac PRIVATE aircast_tests_alac_encoder)

# The vendored ALAC files match the hashes of native/third_party/alac/PROVENANCE.txt, and a changed, added or
# missing file is caught.
add_test(NAME core_alac_provenance
         COMMAND ${CMAKE_COMMAND} -DALAC_DIR=${AIRCAST_ALAC_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/alac_provenance.cmake)
add_test(NAME core_alac_provenance_self_test
         COMMAND ${CMAKE_COMMAND} -DALAC_DIR=${AIRCAST_ALAC_DIR}
                 -DCHECK=${CMAKE_CURRENT_SOURCE_DIR}/alac_provenance.cmake
                 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/alac_provenance_self_test
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/alac_provenance_self_test.cmake)
set_tests_properties(core_alac_provenance core_alac_provenance_self_test PROPERTIES LABELS core)

# The PIN end-to-end test pairs with the real lib/ through the OpenSSL client of the lib/ tests; the one that checks
# no sent video is offered talks to the real lib/ through the same client helpers.
target_link_libraries(core_pin_e2e PRIVATE aircast_tests_lib_support)
target_link_libraries(core_no_sent_video PRIVATE aircast_tests_lib_support)
target_link_libraries(core_pairing_identity PRIVATE aircast_tests_lib_support)
# The fp-setup audit test sends its FairPlay messages to the real lib/ through the same client helpers.
target_link_libraries(core_audit_fp_setup_mode PRIVATE aircast_tests_lib_support)
# The fp-setup handshake audit test sends its FairPlay messages and SETUP through the same client helpers.
target_link_libraries(core_audit_fp_handshake_mode PRIVATE aircast_tests_lib_support)
# The NTP stop test sets up sessions with the real lib/ through the same client helpers.
target_link_libraries(core_ntp_stop PRIVATE aircast_tests_lib_support)
# The read bounds test talks to the real lib/ through the same client helpers.
target_link_libraries(core_lib_read_bounds PRIVATE aircast_tests_lib_support)
# A device paired earlier, for the engine tests over the real lib/ in PIN mode: a whole PIN pairing (real_pin_seed.h).
add_library(aircast_tests_core_real_pin_seed STATIC real_pin_seed.c)
target_link_libraries(aircast_tests_core_real_pin_seed PUBLIC aircast_tests_core_fakes aircast_tests_lib_support)
aircast_strict_warnings(aircast_tests_core_real_pin_seed)
# Admission against the real lib/ (native/patches 0011): which connection holds the receiver, and takeover.
target_link_libraries(core_admission PRIVATE aircast_tests_lib_support aircast_tests_core_real_pin_seed)

# The round 7 breaker cancels a code while the same OpenSSL client pairs with the real lib/.
target_link_libraries(core_break7_pin_cancel PRIVATE aircast_tests_lib_support)

# The engine's audio test plays real ALAC frames, encoded by the same test-only encoder.
target_link_libraries(core_audio_engine PRIVATE aircast_tests_alac_encoder)

# Breaker round 2 repros for pairing and admission: the engine over the real lib/ (the lib/ tests' OpenSSL client).
target_link_libraries(core_break2_pairing PRIVATE aircast_tests_lib_support aircast_tests_core_real_pin_seed)

# The round 6 breaker makes thread creation fail on demand: its pthread_create calls go through __wrap_pthread_create.
target_link_options(core_break6_create PRIVATE -Wl,--wrap=pthread_create)
