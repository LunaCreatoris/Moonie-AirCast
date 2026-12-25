/*
 * Moonie AirCast native core tests: Apple's vendored ALAC encoder behind a C interface, for the round-trip tests
 * of ac_alac. Test builds only; the encoder never ships in the app.
 */
#ifndef AIRCAST_TESTS_ALAC_ENCODER_H
#define AIRCAST_TESTS_ALAC_ENCODER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct test_alac_encoder test_alac_encoder;

/* A 16-bit encoder for channels (1 or 2) at sample_rate, frame_length frames per packet; NULL on failure. */
test_alac_encoder *test_alac_encoder_create(uint32_t channels, uint32_t sample_rate, uint32_t frame_length,
                                            int fast);

/* Encodes frames (at most frame_length) interleaved frames into out. Returns 0 and sets *len, or -1. */
int test_alac_encode(test_alac_encoder *enc, const int16_t *pcm, uint32_t frames, uint8_t *out, size_t cap,
                     size_t *len);

/* Largest packet the encoder may write. */
size_t test_alac_max_packet(const test_alac_encoder *enc);

/* Copies the encoder's magic cookie (ALACSpecificConfig) into out; returns its size, or 0 when cap is short. */
size_t test_alac_cookie(test_alac_encoder *enc, uint8_t *out, size_t cap);

void test_alac_encoder_destroy(test_alac_encoder *enc);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_TESTS_ALAC_ENCODER_H */
