/*
 * Fake of the NDK's <media/NdkImageReader.h> for host tests: same names, values and signatures as the real header
 * (the subset the Android adapters use), implemented by native/tests/fakes/fake_ndk.c, which records every call.
 */
#ifndef FAKE_NDK_IMAGE_READER_H
#define FAKE_NDK_IMAGE_READER_H

#include <stdint.h>

#include "android/hardware_buffer.h"
#include "android/native_window.h"
#include "media/NdkMediaError.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AImageReader AImageReader;

enum {
    AIMAGE_FORMAT_PRIVATE = 0x22
};

media_status_t AImageReader_newWithUsage(int32_t width, int32_t height, int32_t format, uint64_t usage,
                                         int32_t maxImages, AImageReader **reader);
void AImageReader_delete(AImageReader *reader);
media_status_t AImageReader_getWindow(AImageReader *reader, ANativeWindow **window);

#ifdef __cplusplus
}
#endif

#endif
