/*
 * Moonie AirCast breaker: hostile Annex B access units against native/src/android/annexb.c, as a seeded
 * property loop (fixed seed: the same units on every machine). Units are built from start codes (3 and 4
 * bytes), zero-length NAL units, runs of zeros, parameter sets and random bytes, cut at random lengths.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "aircast/aircast.h"
#include "annexb.h"
#include "check.h"

static uint64_t g_state = 0x5EEDu;

static uint32_t next_u32(void) {
    uint64_t z = (g_state += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return (uint32_t)((z ^ (z >> 31)) >> 16);
}

/* Fills buf with a hostile unit of at most cap bytes; returns its length. */
static size_t hostile_unit(uint8_t *buf, size_t cap) {
    size_t len = 0;
    while (len < cap && next_u32() % 16 != 0) {
        uint32_t pick = next_u32() % 6;
        const uint8_t sc4[] = {0, 0, 0, 1};
        const uint8_t *piece = sc4;
        size_t n = 0;
        uint8_t tmp[8];
        switch (pick) {
        case 0: piece = sc4; n = 4; break;                         /* 4-byte start code */
        case 1: piece = sc4 + 1; n = 3; break;                     /* 3-byte start code */
        case 2: memset(tmp, 0, sizeof tmp); piece = tmp; n = 1 + next_u32() % 8; break; /* zeros */
        case 3: tmp[0] = (uint8_t)(next_u32() % 2 ? 0x67 : 0x68); piece = tmp; n = 1; break; /* SPS/PPS */
        case 4: tmp[0] = (uint8_t)((32 + next_u32() % 3) << 1); piece = tmp; n = 1; break;  /* VPS/SPS/PPS */
        default:
            for (size_t i = 0; i < sizeof tmp; i++) {
                tmp[i] = (uint8_t)next_u32();
            }
            piece = tmp;
            n = 1 + next_u32() % 8;
            break;
        }
        if (len + n > cap) {
            n = cap - len;
        }
        memcpy(buf + len, piece, n);
        len += n;
    }
    return len;
}

/* Held: scan and extract never read or write out of bounds (exact-size heap buffers, ASan), extract never writes
 * more than its capacity, and what it writes is parameter sets only, each behind a 4-byte start code. */
static void test_hostile_units_stay_in_bounds(void) {
    for (int round = 0; round < 20000; round++) {
        size_t cap = 1 + next_u32() % 96;
        uint8_t scratch[96];
        size_t len = hostile_unit(scratch, cap);
        uint8_t *unit = malloc(len ? len : 1);
        CHECK(unit != NULL);
        memcpy(unit, scratch, len);
        int32_t codec = next_u32() % 2 ? AC_CODEC_H264 : AC_CODEC_H265;
        ac_annexb_info info = ac_annexb_scan(codec, unit, len);
        CHECK(info.nal_count <= len);
        size_t out_cap = next_u32() % 128;
        uint8_t *out = malloc(out_cap ? out_cap : 1);
        CHECK(out != NULL);
        size_t n = ac_annexb_extract_params(codec, unit, len, out, out_cap);
        CHECK(n <= out_cap);
        if (n > 0) {
            CHECK(info.has_params);
            ac_annexb_info back = ac_annexb_scan(codec, out, n);
            CHECK(back.has_params);
            CHECK(!back.has_random_access || info.has_random_access);
            CHECK(memcmp(out, "\0\0\0\1", 4) == 0);
        }
        free(out);
        free(unit);
    }
}

static const test_case cases[] = {
    {"hostile_units_stay_in_bounds", test_hostile_units_stay_in_bounds},
};

CHECK_MAIN(cases)
