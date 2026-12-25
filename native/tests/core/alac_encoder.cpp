/* Moonie AirCast native core tests: the vendored ALAC encoder behind a C interface (see alac_encoder.h). */
#include "alac_encoder.h"

#include <string.h>

#include "ALACEncoder.h"

struct test_alac_encoder {
    ALACEncoder encoder;
    AudioFormatDescription input;
    AudioFormatDescription output;
    uint32_t channels;
    uint32_t frame_length;
};

extern "C" {

test_alac_encoder *test_alac_encoder_create(uint32_t channels, uint32_t sample_rate, uint32_t frame_length,
                                            int fast) {
    test_alac_encoder *enc = new test_alac_encoder();
    enc->channels = channels;
    enc->frame_length = frame_length;

    memset(&enc->input, 0, sizeof(enc->input));
    enc->input.mSampleRate = sample_rate;
    enc->input.mFormatID = kALACFormatLinearPCM;
    enc->input.mFormatFlags = kALACFormatFlagIsSignedInteger | kALACFormatFlagIsPacked;
    enc->input.mBytesPerPacket = 2 * channels;
    enc->input.mFramesPerPacket = 1;
    enc->input.mBytesPerFrame = 2 * channels;
    enc->input.mChannelsPerFrame = channels;
    enc->input.mBitsPerChannel = 16;

    memset(&enc->output, 0, sizeof(enc->output));
    enc->output.mSampleRate = sample_rate;
    enc->output.mFormatID = kALACFormatAppleLossless;
    enc->output.mFormatFlags = 1; /* 16-bit source data */
    enc->output.mFramesPerPacket = frame_length;
    enc->output.mChannelsPerFrame = channels;

    enc->encoder.SetFastMode(fast != 0);
    enc->encoder.SetFrameSize(frame_length);
    if (enc->encoder.InitializeEncoder(enc->output) != 0) {
        delete enc;
        return NULL;
    }
    return enc;
}

size_t test_alac_max_packet(const test_alac_encoder *enc) {
    /* InitializeEncoder: frame size * channels * ((10 + 32) / 8) + 1. */
    return (size_t)enc->frame_length * enc->channels * 5u + 1u;
}

int test_alac_encode(test_alac_encoder *enc, const int16_t *pcm, uint32_t frames, uint8_t *out, size_t cap,
                     size_t *len) {
    if (frames == 0 || frames > enc->frame_length || cap < test_alac_max_packet(enc)) {
        return -1;
    }
    int32_t bytes = (int32_t)(frames * enc->input.mBytesPerPacket);
    if (enc->encoder.Encode(enc->input, enc->input, (unsigned char *)pcm, out, &bytes) != 0 || bytes <= 0) {
        return -1;
    }
    *len = (size_t)bytes;
    return 0;
}

size_t test_alac_cookie(test_alac_encoder *enc, uint8_t *out, size_t cap) {
    uint32_t size = (uint32_t)cap;
    enc->encoder.GetMagicCookie(out, &size);
    return size;
}

void test_alac_encoder_destroy(test_alac_encoder *enc) {
    delete enc;
}

} // extern "C"
