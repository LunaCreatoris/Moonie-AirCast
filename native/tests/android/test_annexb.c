/* Tests of the Annex B helpers (native/src/android/annexb.c). */
#include <stdint.h>
#include <string.h>

#include "aircast/aircast.h"
#include "annexb.h"
#include "check.h"

static void test_h264_scan(void) {
    const uint8_t key[] = {0, 0, 0, 1, 0x67, 1, 0, 0, 1, 0x68, 2, 0, 0, 0, 1, 0x65, 3};
    ac_annexb_info info = ac_annexb_scan(AC_CODEC_H264, key, sizeof key);
    CHECK(info.has_params);
    CHECK(info.has_random_access);
    CHECK_EQ_INT(info.nal_count, 3);
    const uint8_t p[] = {0, 0, 1, 0x41, 9, 9};
    info = ac_annexb_scan(AC_CODEC_H264, p, sizeof p);
    CHECK(!info.has_params);
    CHECK(!info.has_random_access);
    CHECK_EQ_INT(info.nal_count, 1);
    /* The NAL ref bits do not matter: 0x25 and 0x05 are IDR too. */
    const uint8_t idr[] = {0, 0, 1, 0x25, 1, 0, 0, 1, 0x05, 2};
    CHECK(ac_annexb_scan(AC_CODEC_H264, idr, sizeof idr).has_random_access);
}

static void test_h265_scan(void) {
    const uint8_t key[] = {0, 0, 0, 1, 0x40, 0x01, 7, 0, 0, 0, 1, 0x42, 0x01, 7, 0, 0, 0, 1, 0x44, 0x01, 7,
                           0, 0, 0, 1, 0x26, 0x01, 7};
    ac_annexb_info info = ac_annexb_scan(AC_CODEC_H265, key, sizeof key);
    CHECK(info.has_params);
    CHECK(info.has_random_access);
    CHECK_EQ_INT(info.nal_count, 4);
    /* CRA (21) is a random access picture; TRAIL_R (1) is not. */
    const uint8_t cra[] = {0, 0, 1, 21 << 1, 0x01, 7};
    CHECK(ac_annexb_scan(AC_CODEC_H265, cra, sizeof cra).has_random_access);
    const uint8_t trail[] = {0, 0, 1, 1 << 1, 0x01, 7};
    info = ac_annexb_scan(AC_CODEC_H265, trail, sizeof trail);
    CHECK(!info.has_random_access);
    CHECK(!info.has_params);
    /* An H.264 SPS byte read as H.265 is not a parameter set. */
    const uint8_t sps264[] = {0, 0, 1, 0x67, 1};
    CHECK(!ac_annexb_scan(AC_CODEC_H265, sps264, sizeof sps264).has_params);
}

static void test_no_start_code(void) {
    const uint8_t raw[] = {0x65, 1, 2, 3};
    ac_annexb_info info = ac_annexb_scan(AC_CODEC_H264, raw, sizeof raw);
    CHECK_EQ_INT(info.nal_count, 0);
    CHECK(!info.has_random_access);
    CHECK_EQ_INT(ac_annexb_scan(AC_CODEC_H264, NULL, 0).nal_count, 0);
    /* A start code at the very end carries no NAL unit. */
    const uint8_t tail[] = {1, 2, 0, 0, 1};
    CHECK_EQ_INT(ac_annexb_scan(AC_CODEC_H264, tail, sizeof tail).nal_count, 0);
    uint8_t out[16];
    CHECK_EQ_INT(ac_annexb_extract_params(AC_CODEC_H264, raw, sizeof raw, out, sizeof out), 0);
    CHECK_EQ_INT(ac_annexb_extract_params(AC_CODEC_H264, NULL, 0, out, sizeof out), 0);
}

static void test_extract_params(void) {
    /* 3-byte start codes in, 4-byte start codes out; the zero byte of a 4-byte start code is not payload. */
    const uint8_t key[] = {0, 0, 1, 0x67, 0xAA, 0xBB, 0, 0, 0, 1, 0x68, 0xCC, 0, 0, 1, 0x65, 0xDD};
    uint8_t out[64];
    size_t n = ac_annexb_extract_params(AC_CODEC_H264, key, sizeof key, out, sizeof out);
    const uint8_t want[] = {0, 0, 0, 1, 0x67, 0xAA, 0xBB, 0, 0, 0, 1, 0x68, 0xCC};
    CHECK_EQ_INT(n, sizeof want);
    CHECK(memcmp(out, want, sizeof want) == 0);
    /* Too small: nothing, rather than a cut parameter set. */
    CHECK_EQ_INT(ac_annexb_extract_params(AC_CODEC_H264, key, sizeof key, out, sizeof want - 1), 0);
    /* None. */
    const uint8_t p[] = {0, 0, 1, 0x41, 1};
    CHECK_EQ_INT(ac_annexb_extract_params(AC_CODEC_H264, p, sizeof p, out, sizeof out), 0);
}

static const test_case cases[] = {
    {"h264_scan", test_h264_scan},
    {"h265_scan", test_h265_scan},
    {"no_start_code", test_no_start_code},
    {"extract_params", test_extract_params},
};

CHECK_MAIN(cases)
