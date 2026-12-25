/* Fake of the NDK's <android/rect.h> for host tests. */
#ifndef FAKE_ANDROID_RECT_H
#define FAKE_ANDROID_RECT_H

#include <stdint.h>

typedef struct ARect {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
} ARect;

#endif
