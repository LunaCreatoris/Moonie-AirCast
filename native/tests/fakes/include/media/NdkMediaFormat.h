/*
 * Fake of the NDK's <media/NdkMediaFormat.h> for host tests: same signatures as the real header, implemented by
 * native/tests/fakes/fake_ndk.c, which records every call.
 */
#ifndef FAKE_NDK_MEDIA_FORMAT_H
#define FAKE_NDK_MEDIA_FORMAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "media/NdkMediaError.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AMediaFormat AMediaFormat;

AMediaFormat *AMediaFormat_new(void);
media_status_t AMediaFormat_delete(AMediaFormat *format);
void AMediaFormat_setInt32(AMediaFormat *format, const char *name, int32_t value);
void AMediaFormat_setString(AMediaFormat *format, const char *name, const char *value);
void AMediaFormat_setBuffer(AMediaFormat *format, const char *name, const void *data, size_t size);
bool AMediaFormat_getInt32(AMediaFormat *format, const char *name, int32_t *out);
bool AMediaFormat_getRect(AMediaFormat *format, const char *name, int32_t *left, int32_t *top, int32_t *right,
                          int32_t *bottom);

#ifdef __cplusplus
}
#endif

#endif
