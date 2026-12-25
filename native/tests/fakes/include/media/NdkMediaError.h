/*
 * Fake of the NDK's <media/NdkMediaError.h> for host tests. Same names and values as the real header, only the
 * subset the Android adapters use.
 */
#ifndef FAKE_NDK_MEDIA_ERROR_H
#define FAKE_NDK_MEDIA_ERROR_H

typedef enum {
    AMEDIA_OK = 0,
    AMEDIA_ERROR_BASE = -10000,
    AMEDIA_ERROR_UNKNOWN = AMEDIA_ERROR_BASE,
    AMEDIA_ERROR_MALFORMED = AMEDIA_ERROR_BASE - 1,
    AMEDIA_ERROR_UNSUPPORTED = AMEDIA_ERROR_BASE - 2,
    AMEDIA_ERROR_INVALID_OBJECT = AMEDIA_ERROR_BASE - 3,
    AMEDIA_ERROR_INVALID_PARAMETER = AMEDIA_ERROR_BASE - 4,
    AMEDIA_ERROR_INVALID_OPERATION = AMEDIA_ERROR_BASE - 5
} media_status_t;

#endif
