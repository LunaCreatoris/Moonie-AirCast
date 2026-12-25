# Android adapters of the native engine: the MediaCodec video sink, the AAC decoder and the AAudio output, logcat
# logging, the text converters and the JNI bridge. Built by the NDK toolchain as the object library aircast_android, to be
# linked into libaircast.so together with the engine core (the integration step wires that). The host tests build
# the same sources against fake NDK headers instead (native/tests/android).
cmake_minimum_required(VERSION 3.22)

set(AIRCAST_ANDROID_DIR ${CMAKE_CURRENT_LIST_DIR})
set(AIRCAST_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../include)

# Sources that only need POSIX and the NDK media, window, EGL and GLES APIs (host-testable with the fakes).
set(AIRCAST_ANDROID_PORTABLE_SOURCES
    ${AIRCAST_ANDROID_DIR}/annexb.c
    ${AIRCAST_ANDROID_DIR}/jni_text.c
    ${AIRCAST_ANDROID_DIR}/log_android.c
    ${AIRCAST_ANDROID_DIR}/video_mediacodec.c)

# The audio ports (AMediaCodec AAC decoder, AAudio PCM output). Host-tested against their own fake
# (native/tests/android/fakes), apart from the video sink's.
set(AIRCAST_ANDROID_AUDIO_SOURCES
    ${AIRCAST_ANDROID_DIR}/audio_aac_mediacodec.c
    ${AIRCAST_ANDROID_DIR}/audio_aaudio.c)

if(ANDROID)
    add_library(aircast_android OBJECT ${AIRCAST_ANDROID_PORTABLE_SOURCES} ${AIRCAST_ANDROID_AUDIO_SOURCES}
                ${AIRCAST_ANDROID_DIR}/jni_bridge.c)
    target_include_directories(aircast_android PUBLIC ${AIRCAST_ANDROID_DIR} ${AIRCAST_INCLUDE_DIR})
    target_compile_features(aircast_android PUBLIC c_std_11)
    target_compile_options(aircast_android PRIVATE -Wall -Wextra -Werror)
    set_target_properties(aircast_android PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_link_libraries(aircast_android PUBLIC mediandk aaudio android log EGL GLESv2)
endif()
