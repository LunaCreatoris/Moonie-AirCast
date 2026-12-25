/*
 * Annex B access unit helpers for the MediaCodec renderer: walks the NAL units of one access unit and tells
 * parameter sets and random access pictures apart, for H.264 and H.265. Pure C, no platform call.
 */
#ifndef AIRCAST_ANDROID_ANNEXB_H
#define AIRCAST_ANDROID_ANNEXB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* What an access unit holds. */
typedef struct ac_annexb_info {
    bool has_params;  /* SPS or PPS (H.264); VPS, SPS or PPS (H.265) */
    bool has_random_access; /* IDR (H.264); IRAP, NAL types 16..23 (H.265) */
    size_t nal_count;
} ac_annexb_info;

/* Scans an access unit. codec is an ac_codec value. A unit with no start code counts as no NAL unit. */
ac_annexb_info ac_annexb_scan(int32_t codec, const uint8_t *data, size_t len);

/*
 * Copies every parameter set NAL unit of the access unit into out, each behind a 4-byte start code, and returns
 * the bytes written; 0 when there is none or when they do not fit in capacity.
 */
size_t ac_annexb_extract_params(int32_t codec, const uint8_t *data, size_t len, uint8_t *out, size_t capacity);

#endif
