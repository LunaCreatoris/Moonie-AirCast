/* The stream volume: AirPlay volume table, invalid values, gain ramp, mute ramp, saturation. */
#include <math.h>

#include "aircast/aircast.h"
#include "ac_volume.h"
#include "check.h"

#define RATE 44100u

static void volume_table(void) {
    /* AirPlay dB -> dB x 100 with the default -30..0 range (flat mapping: the same dB). */
    static const struct {
        float airplay;
        int32_t db_x100;
    } k_table[] = {
        {0.0f, 0},       {-0.5f, -50},   {-3.75f, -375}, {-7.5f, -750},  {-15.0f, -1500},
        {-22.5f, -2250}, {-29.0f, -2900}, {-29.99f, -2999}, {-30.0f, AC_VOLUME_MUTE_DB_X100},
        {-144.0f, AC_VOLUME_MUTE_DB_X100},
    };
    for (size_t i = 0; i < sizeof(k_table) / sizeof(k_table[0]); i++) {
        float gain = -1.0f;
        int32_t db = 1;
        CHECK_INT(ac_volume_from_airplay(k_table[i].airplay, AC_VOLUME_DB_LOW, AC_VOLUME_DB_HIGH, &gain, &db), AC_OK);
        CHECK_INT(db, k_table[i].db_x100);
        if (db == AC_VOLUME_MUTE_DB_X100) {
            CHECK(gain == 0.0f);
        } else {
            CHECK(fabs((double) gain - pow(10.0, db / 2000.0)) < 1e-4);
        }
    }
    float gain = 0.0f;
    CHECK_INT(ac_volume_from_airplay(0.0f, AC_VOLUME_DB_LOW, AC_VOLUME_DB_HIGH, &gain, NULL), AC_OK);
    CHECK(gain == 1.0f);
    /* A narrower range: -15 AirPlay is half way, -10 dB in -20..0. */
    int32_t db = 0;
    CHECK_INT(ac_volume_from_airplay(-15.0f, -20.0f, 0.0f, NULL, &db), AC_OK);
    CHECK_INT(db, -1000);
}

static void volume_invalid(void) {
    float gain = 0.25f;
    int32_t db = 7;
    CHECK_INT(ac_volume_from_airplay(NAN, AC_VOLUME_DB_LOW, AC_VOLUME_DB_HIGH, &gain, &db), AC_ERR_INVALID);
    CHECK_INT(ac_volume_from_airplay(0.5f, AC_VOLUME_DB_LOW, AC_VOLUME_DB_HIGH, &gain, &db), AC_ERR_INVALID);
    CHECK_INT(ac_volume_from_airplay(-31.0f, AC_VOLUME_DB_LOW, AC_VOLUME_DB_HIGH, &gain, &db), AC_ERR_INVALID);
    CHECK_INT(ac_volume_from_airplay(-143.0f, AC_VOLUME_DB_LOW, AC_VOLUME_DB_HIGH, &gain, &db), AC_ERR_INVALID);
    CHECK_INT(ac_volume_from_airplay(INFINITY, AC_VOLUME_DB_LOW, AC_VOLUME_DB_HIGH, &gain, &db), AC_ERR_INVALID);
    CHECK_INT(ac_volume_from_airplay(-10.0f, 0.0f, -30.0f, &gain, &db), AC_ERR_INVALID);
    /* Nothing written on failure. */
    CHECK(gain == 0.25f);
    CHECK_INT(db, 7);
    CHECK_INT(ac_volume_gain_to_db_x100(0.0f), AC_VOLUME_MUTE_DB_X100);
    CHECK_INT(ac_volume_gain_to_db_x100(NAN), AC_VOLUME_MUTE_DB_X100);
    CHECK_INT(ac_volume_gain_to_db_x100(1.0f), 0);
    CHECK_INT(ac_volume_gain_to_db_x100(0.5f), -602);
}

static void fill(int16_t *pcm, size_t frames, int16_t value) {
    for (size_t i = 0; i < frames * 2; i++) {
        pcm[i] = value;
    }
}

static void unity_is_untouched(void) {
    ac_gain g;
    ac_gain_init(&g);
    int16_t pcm[64 * 2];
    for (int i = 0; i < 128; i++) {
        pcm[i] = (int16_t) (i * 511 - 32768);
    }
    ac_gain_apply(&g, pcm, 64, 2, RATE);
    for (int i = 0; i < 128; i++) {
        CHECK_INT(pcm[i], i * 511 - 32768);
    }
}

static void mute_ramp(void) {
    ac_gain g;
    ac_gain_init(&g);
    const size_t ramp = RATE * AC_GAIN_RAMP_MS / 1000; /* 882 frames */
    static int16_t pcm[2048 * 2];
    ac_gain_set_muted(&g, true);
    CHECK(ac_gain_muted(&g));
    fill(pcm, 2048, 10000);
    ac_gain_apply(&g, pcm, 2048, 2, RATE);
    /* Falls monotonically, never jumps more than one ramp step, silent after 20 ms. */
    int prev = 10000;
    for (size_t f = 0; f < 2048; f++) {
        CHECK_INT(pcm[2 * f], pcm[2 * f + 1]);
        CHECK(pcm[2 * f] <= prev);
        CHECK(prev - pcm[2 * f] <= 10000 / (int) ramp + 2);
        prev = pcm[2 * f];
        if (f + 1 >= ramp) {
            CHECK_INT(pcm[2 * f], 0);
        }
    }
    CHECK(pcm[2 * (ramp / 2)] > 4000 && pcm[2 * (ramp / 2)] < 6000);
    /* Unmute ramps up again, across several pulls. */
    ac_gain_set_muted(&g, false);
    int last = 0;
    for (int block = 0; block < 10; block++) {
        fill(pcm, 100, 10000);
        ac_gain_apply(&g, pcm, 100, 2, RATE);
        for (size_t f = 0; f < 100; f++) {
            CHECK(pcm[2 * f] >= last);
            last = pcm[2 * f];
        }
    }
    CHECK_INT(last, 10000);
}

static void gain_ramp_and_settle(void) {
    ac_gain g;
    ac_gain_init(&g);
    ac_gain_set(&g, 0.5f);
    CHECK(ac_gain_get(&g) == 0.5f);
    static int16_t pcm[1024 * 2];
    fill(pcm, 1024, 20000);
    ac_gain_apply(&g, pcm, 1024, 2, RATE);
    CHECK(pcm[0] < 20000 && pcm[0] > 19900);
    CHECK_INT(pcm[2 * 1023], 10000);
    /* settle jumps: a fresh stream starts at its level. */
    ac_gain_set(&g, 0.25f);
    ac_gain_settle(&g);
    fill(pcm, 4, 20000);
    ac_gain_apply(&g, pcm, 4, 2, RATE);
    CHECK_INT(pcm[0], 5000);
    /* Clamped. */
    ac_gain_set(&g, 7.0f);
    CHECK(ac_gain_get(&g) == 1.0f);
    ac_gain_set(&g, -1.0f);
    CHECK(ac_gain_get(&g) == 0.0f);
    ac_gain_set(&g, NAN);
    CHECK(ac_gain_get(&g) == 0.0f);
    ac_gain_settle(&g);
    fill(pcm, 4, 20000);
    ac_gain_apply(&g, pcm, 4, 2, RATE);
    CHECK_INT(pcm[7], 0);
}

static void saturation_and_mono(void) {
    ac_gain g;
    ac_gain_init(&g);
    ac_gain_set(&g, 0.999f);
    ac_gain_settle(&g);
    int16_t pcm[4] = {32767, -32768, 0, 1};
    ac_gain_apply(&g, pcm, 4, 1, RATE);
    CHECK_INT(pcm[0], 32734);
    CHECK_INT(pcm[1], -32735);
    CHECK_INT(pcm[2], 0);
    CHECK_INT(pcm[3], 1);
    /* Zero frames or channels: nothing happens. */
    ac_gain_apply(&g, pcm, 0, 2, RATE);
    ac_gain_apply(&g, pcm, 4, 0, RATE);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"volume_table", volume_table},
        {"volume_invalid", volume_invalid},
        {"unity_is_untouched", unity_is_untouched},
        {"mute_ramp", mute_ramp},
        {"gain_ramp_and_settle", gain_ramp_and_settle},
        {"saturation_and_mono", saturation_and_mono},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
