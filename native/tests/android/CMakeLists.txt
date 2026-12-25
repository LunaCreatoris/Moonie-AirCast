# Host tests of the Android adapters (native/src/android) against fake NDK headers and a recording fake NDK
# (native/tests/fakes). Run with `just test-native-android`. One CTest test per case, so `ctest -j` runs them in
# parallel, each in its own process. AIRCAST_SANITIZERS, the native tree's own option, picks the sanitizers: built on
# their own (run.sh), address,undefined by default, thread for a ThreadSanitizer build, empty for none; built inside
# the native tree, the tree's AIRCAST_SANITIZERS already applies to every target.
cmake_minimum_required(VERSION 3.22)
project(aircast_android_tests C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)


set(NATIVE_DIR ${CMAKE_CURRENT_LIST_DIR}/../..)
set(FAKES_DIR ${NATIVE_DIR}/tests/fakes)
include(${NATIVE_DIR}/src/android/CMakeLists.txt)

add_compile_options(-Wall -Wextra -Werror -Wshadow -Wstrict-prototypes -g -O1 -D_POSIX_C_SOURCE=200809L)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    set(AIRCAST_SANITIZERS "address,undefined" CACHE STRING "Comma-separated -fsanitize list for the host tests")
    if(AIRCAST_SANITIZERS)
        add_compile_options(-fsanitize=${AIRCAST_SANITIZERS} -fno-omit-frame-pointer -fno-sanitize-recover=all)
        add_link_options(-fsanitize=${AIRCAST_SANITIZERS})
    endif()
endif()

find_package(Threads REQUIRED)

# The fake NDK and the adapters under test, built against the fake headers.
add_library(fake_ndk STATIC ${FAKES_DIR}/fake_ndk.c)
target_include_directories(fake_ndk PUBLIC ${FAKES_DIR} ${FAKES_DIR}/include)
target_link_libraries(fake_ndk PUBLIC Threads::Threads)

add_library(android_under_test STATIC ${AIRCAST_ANDROID_PORTABLE_SOURCES})
target_include_directories(android_under_test PUBLIC ${AIRCAST_ANDROID_DIR} ${AIRCAST_INCLUDE_DIR})
target_link_libraries(android_under_test PUBLIC fake_ndk)

# The audio ports against their own fake (AMediaCodec as an AAC decoder sees it, AAudio, the log), never linked
# with fake_ndk: both define the AMediaCodec functions.
add_library(fake_audio_ndk STATIC ${CMAKE_CURRENT_LIST_DIR}/fakes/fake_audio_ndk.c)
target_include_directories(fake_audio_ndk PUBLIC ${CMAKE_CURRENT_LIST_DIR}/fakes ${CMAKE_CURRENT_LIST_DIR}/fakes/include
                           ${FAKES_DIR}/include ${AIRCAST_ANDROID_DIR} ${AIRCAST_INCLUDE_DIR})
target_link_libraries(fake_audio_ndk PUBLIC Threads::Threads)

add_library(android_audio_under_test STATIC ${AIRCAST_ANDROID_AUDIO_SOURCES})
target_include_directories(android_audio_under_test PUBLIC ${AIRCAST_ANDROID_DIR} ${AIRCAST_INCLUDE_DIR})
target_link_libraries(android_audio_under_test PUBLIC fake_audio_ndk)

# test_<name>.c holds the cases of SUITE_<name>.
set(SUITE_video
    configure_submit_flush_clear_order flush_keeps_decoder_and_references format_keys surface_detach_mid_stream surface_detach_without_placeholder
    detach_without_decoder_needs_no_placeholder configure_while_detached size_change_mid_stream
    watchdog_clear_keeps_params trace_counts_blind_and_offscreen surface_replaced_mid_stream
    h264_to_h265_switch configure_same_is_noop dequeue_timeout_drops_and_counts input_timeout_option
    backpressure_never_drops_units input_wait_hands_over_lock render_ahead_capped
    trace_counts_drop_reasons undecryptable_unit_dropped input_buffer_too_small stats_for_nerd_strip
    output_format_display_size
    clear_with_no_window clear_paints_black_without_decoder second_session_after_clear
    clear_failure_leaves_window_free configure_refused_by_connected_window
    render_timeline av_offset drain_thread concurrent_window_changes invalid_arguments decoder_missing
    default_options timed_invalid_units timed_present_honoured timed_late_shown_and_counted
    timed_far_ahead_not_trusted timed_zero_falls_back_to_timeline timed_discontinuity_resets_anchor
    timed_keyframe_flag_kept timed_present_survives_flush timed_backpressure_never_drops_units
    timed_hostile_times_shown_now)
set(SUITE_annexb h264_scan h265_scan no_start_code extract_params)
set(SUITE_jni_text
    ascii_and_bmp supplementary_to_surrogates malformed_becomes_replacement capacity_never_splits_a_pair
    utf16_to_utf8 utf16_to_utf8_cuts_on_boundary round_trip)
set(SUITE_log priorities level_filter clamped parse_level property_overrides_level backend_line)
set(SUITE_jni_bridge
    create_passes_no_policy decide_forwards_to_ac_decide decide_refuses_null_handle video_stats_pass_through
    video_stats_clamps_counters video_stats_zero_without_stream video_stats_null_handle dropped_events_pass_through
    dropped_events_null_handle log_level_from_flags log_level_from_property onload_installs_log_handler
    create_wires_audio_ports start_looks_up_listener_methods audio_metadata_strings cover_art_bytes
    audio_stats_pass_through
    pin_cancel_forwards)
set(SUITE_audio_aac
    pick_c2_first pick_omx_second pick_by_type_last refused_candidate_skipped no_decoder csd_golden_eld csd_golden_lc
    asc_given_passed_through build_asc decode_frames decoder_delay pending_kept_in_order pending_overflow_dropped
    mono_to_stereo stereo_to_mono six_channels_keep_first_two input_timeout unit_too_large output_error
    flush_drops_pending close_and_reopen invalid_arguments concurrent_flush)
set(SUITE_audio_aaudio
    open_settings pull_fills_callback first_ns_from_timestamp first_ns_fallback buffer_growth_on_underrun
    buffer_growth_capped_by_capacity route_change_restarts restart_while_stopped_stays_stopped
    restart_retries_failed_reopen restart_start_failure_retried restart_thread restart_thread_retries
    close_cancels_restart rate_mismatch_refused open_and_start_failures invalid_and_state)
set(SUITE_break_annexb hostile_units_stay_in_bounds)
set(SUITES video annexb jni_text log break_annexb)
set(AUDIO_SUITES audio_aac audio_aaudio)

# The JNI bridge suite needs the JDK's jni.h (AIRCAST_JNI_INCLUDE, mounted at /jni by `just test-native-android`).
set(AIRCAST_JNI_INCLUDE "/jni" CACHE PATH "Folder holding the JDK's jni.h")
set(JNI_FOUND FALSE)
if(EXISTS ${AIRCAST_JNI_INCLUDE}/jni.h)
    set(JNI_FOUND TRUE)
endif()

enable_testing()
set(REGISTERED "")
foreach(name IN LISTS SUITES)
    add_executable(test_${name} ${CMAKE_CURRENT_LIST_DIR}/test_${name}.c)
    target_link_libraries(test_${name} PRIVATE android_under_test)
    foreach(case IN LISTS SUITE_${name})
        add_test(NAME android.${name}.${case} COMMAND test_${name} ${case})
        set_tests_properties(android.${name}.${case} PROPERTIES TIMEOUT 60)
    endforeach()
    list(JOIN SUITE_${name} "," joined)
    list(APPEND REGISTERED "${name}:${joined}")
endforeach()

foreach(name IN LISTS AUDIO_SUITES)
    add_executable(test_${name} ${CMAKE_CURRENT_LIST_DIR}/test_${name}.c)
    target_link_libraries(test_${name} PRIVATE android_audio_under_test)
    foreach(case IN LISTS SUITE_${name})
        add_test(NAME android.${name}.${case} COMMAND test_${name} ${case})
        set_tests_properties(android.${name}.${case} PROPERTIES TIMEOUT 60)
    endforeach()
    list(JOIN SUITE_${name} "," joined)
    list(APPEND REGISTERED "${name}:${joined}")
endforeach()

# The bridge against a fake JavaVM and a fake engine (defined in the test). Without jni.h every case is reported
# as skipped (CTest return code 77), never dropped silently.
foreach(case IN LISTS SUITE_jni_bridge)
    if(JNI_FOUND)
        if(NOT TARGET test_jni_bridge)
            add_executable(test_jni_bridge ${CMAKE_CURRENT_LIST_DIR}/test_jni_bridge.c ${AIRCAST_ANDROID_DIR}/jni_bridge.c)
            target_include_directories(test_jni_bridge PRIVATE ${AIRCAST_JNI_INCLUDE} ${AIRCAST_JNI_INCLUDE}/linux)
            target_link_libraries(test_jni_bridge PRIVATE android_under_test m)
        endif()
        add_test(NAME android.jni_bridge.${case} COMMAND test_jni_bridge ${case})
    else()
        add_test(NAME android.jni_bridge.${case}
                 COMMAND ${CMAKE_COMMAND} -E echo "skipped: no jni.h under ${AIRCAST_JNI_INCLUDE}")
        set_tests_properties(android.jni_bridge.${case} PROPERTIES SKIP_REGULAR_EXPRESSION "skipped: no jni.h")
    endif()
    set_tests_properties(android.jni_bridge.${case} PROPERTIES TIMEOUT 60)
endforeach()
list(JOIN SUITE_jni_bridge "," joined)
list(APPEND REGISTERED "jni_bridge:${joined}")

# Every case of every test_*.c is registered above: a case missing from SUITES fails this check.
add_test(NAME android.cases_registered
         COMMAND ${CMAKE_COMMAND} -DTESTS_DIR=${CMAKE_CURRENT_LIST_DIR} "-DREGISTERED=${REGISTERED}"
                 -P ${CMAKE_CURRENT_LIST_DIR}/check_cases.cmake)
