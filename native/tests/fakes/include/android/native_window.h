/*
 * Fake of the NDK's <android/native_window.h> for host tests: same names, values and signatures as the real
 * header (the subset the Android adapters use), implemented by native/tests/fakes/fake_ndk.c.
 */
#ifndef FAKE_ANDROID_NATIVE_WINDOW_H
#define FAKE_ANDROID_NATIVE_WINDOW_H

#include <stdint.h>

#include "android/rect.h"

#ifdef __cplusplus
extern "C" {
#endif

enum ANativeWindow_LegacyFormat {
    WINDOW_FORMAT_RGBA_8888 = 1,
    WINDOW_FORMAT_RGBX_8888 = 2,
    WINDOW_FORMAT_RGB_565 = 4
};

typedef struct ANativeWindow ANativeWindow;

typedef struct ANativeWindow_Buffer {
    int32_t width;
    int32_t height;
    int32_t stride; /* in pixels */
    int32_t format;
    void *bits;
    uint32_t reserved[6];
} ANativeWindow_Buffer;

void ANativeWindow_acquire(ANativeWindow *window);
void ANativeWindow_release(ANativeWindow *window);
int32_t ANativeWindow_getWidth(ANativeWindow *window);
int32_t ANativeWindow_getHeight(ANativeWindow *window);
int32_t ANativeWindow_getFormat(ANativeWindow *window);
int32_t ANativeWindow_setBuffersGeometry(ANativeWindow *window, int32_t width, int32_t height, int32_t format);
int32_t ANativeWindow_lock(ANativeWindow *window, ANativeWindow_Buffer *outBuffer, ARect *inOutDirtyBounds);
int32_t ANativeWindow_unlockAndPost(ANativeWindow *window);

#ifdef __cplusplus
}
#endif

#endif
