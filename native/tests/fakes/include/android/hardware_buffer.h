/* Fake of the NDK's <android/hardware_buffer.h> for host tests: the usage flags the Android adapters use. */
#ifndef FAKE_ANDROID_HARDWARE_BUFFER_H
#define FAKE_ANDROID_HARDWARE_BUFFER_H

#include <stdint.h>

enum {
    AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE = 1UL << 8
};

#endif
