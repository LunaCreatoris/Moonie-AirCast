/*
 * Tests of the AMediaCodec AAC decoder (native/src/android/audio_aac_mediacodec.c) against the fake audio NDK:
 * the decoder pick order by name, the csd-0 golden bytes, PCM out of the decoder's delay, PCM kept for the next call,
 * channel conversion, and the error paths.
 */
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "aircast/aircast.h"
#include "audio_aac_mediacodec.h"
#include "check.h"
#include "fake_audio_ndk.h"
#include "media/NdkMediaError.h"

#define C2 "c2.android.aac.decoder"
#define OMX "OMX.google.aac.decoder"
#define BOTH C2 "," OMX

static const uint8_t UNIT[] = {0x8c, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07};

static void setup(const char *names) {
    fake_audio_reset();
    fake_audio_codec_names(names);
    check_on_failure = fake_audio_dump;
}

static ac_aac_mc *open_decoder(int32_t codec, uint32_t channels) {
    ac_aac_mc *d = ac_aac_mc_create(NULL);
    CHECK(d != NULL);
    const ac_audio_decoder *port = ac_aac_mc_decoder(d);
    CHECK_EQ_INT(port->open(port->ctx, codec, NULL, 0, 44100, channels), AC_OK);
    return d;
}

static int decode(ac_aac_mc *d, int16_t *pcm, size_t cap, size_t *frames) {
    const ac_audio_decoder *port = ac_aac_mc_decoder(d);
    return port->decode(port->ctx, UNIT, sizeof UNIT, pcm, cap, frames);
}

static void test_pick_c2_first(void) {
    setup(BOTH);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    CHECK_EQ_STR(ac_aac_mc_name(d), C2);
    CHECK(fake_audio_find("codec-by-name " C2, 0) >= 0);
    CHECK(fake_audio_find("start " C2, 0) > fake_audio_find("configure " C2, 0));
    CHECK_EQ_INT(fake_audio_count_prefix("codec-by-name " OMX), 0);
    CHECK_EQ_INT(fake_audio_count_prefix("codec-by-type"), 0);
    CHECK_EQ_INT(fake_audio_codecs_alive(), 1);
    ac_aac_mc_destroy(d);
    CHECK_EQ_INT(fake_audio_codecs_alive(), 0);
}

static void test_pick_omx_second(void) {
    setup(OMX);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    CHECK_EQ_STR(ac_aac_mc_name(d), OMX);
    int missing = fake_audio_find("codec-by-name-missing " C2, 0);
    CHECK(missing >= 0);
    CHECK(fake_audio_find("codec-by-name " OMX, 0) > missing);
    CHECK_EQ_INT(fake_audio_count_prefix("codec-by-type"), 0);
    ac_aac_mc_destroy(d);
}

static void test_pick_by_type_last(void) {
    setup("");
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_LC, 2);
    CHECK_EQ_STR(ac_aac_mc_name(d), "audio/mp4a-latm");
    int omx = fake_audio_find("codec-by-name-missing " OMX, 0);
    CHECK(omx > fake_audio_find("codec-by-name-missing " C2, 0));
    CHECK(fake_audio_find("codec-by-type audio/mp4a-latm", 0) > omx);
    ac_aac_mc_destroy(d);
}

static void test_refused_candidate_skipped(void) {
    setup(BOTH);
    fake_audio_codec_refuse(C2, "configure");
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    CHECK_EQ_STR(ac_aac_mc_name(d), OMX);
    CHECK(fake_audio_find("delete " C2, 0) > fake_audio_find("configure-refused " C2, 0));
    CHECK_EQ_INT(fake_audio_codecs_alive(), 1);
    ac_aac_mc_destroy(d);

    setup(BOTH);
    fake_audio_codec_refuse(C2, "start");
    fake_audio_codec_refuse(OMX, "start");
    d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    CHECK_EQ_STR(ac_aac_mc_name(d), "audio/mp4a-latm");
    CHECK_EQ_INT(fake_audio_count_prefix("start-refused"), 2);
    CHECK_EQ_INT(fake_audio_codecs_alive(), 1);
    ac_aac_mc_destroy(d);
}

static void test_no_decoder(void) {
    setup("");
    fake_audio_codec_by_type(false);
    ac_aac_mc *d = ac_aac_mc_create(NULL);
    const ac_audio_decoder *port = ac_aac_mc_decoder(d);
    CHECK_EQ_INT(port->open(port->ctx, AC_AUDIO_AAC_ELD, NULL, 0, 44100, 2), AC_ERR_UNSUPPORTED);
    CHECK_EQ_INT(fake_audio_codecs_alive(), 0);
    CHECK_EQ_STR(ac_aac_mc_name(d), "");
    int16_t pcm[16];
    size_t frames = 99;
    CHECK_EQ_INT(decode(d, pcm, 8, &frames), AC_ERR_STATE);
    CHECK_EQ_INT(frames, 0);
    CHECK(fake_audio_find("log 0 audio: no AAC decoder for AAC-ELD", 0) >= 0);
    ac_aac_mc_destroy(d);
}

static void test_csd_golden_eld(void) {
    setup(BOTH);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    CHECK(fake_audio_find("format mime=audio/mp4a-latm", 0) >= 0);
    CHECK(fake_audio_find("format csd-0=f8e85000", 0) >= 0);
    CHECK(fake_audio_find("format aac-profile=39", 0) >= 0);
    CHECK(fake_audio_find("format sample-rate=44100", 0) >= 0);
    CHECK(fake_audio_find("format channel-count=2", 0) >= 0);
    CHECK(fake_audio_find("format is-adts=0", 0) >= 0);
    CHECK(fake_audio_find("format pcm-encoding=2", 0) >= 0);
    /* The format is complete before the decoder is configured. */
    CHECK(fake_audio_find("format csd-0", 0) < fake_audio_find("configure " C2, 0));
    ac_aac_mc_destroy(d);
}

static void test_csd_golden_lc(void) {
    setup(BOTH);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_LC, 2);
    CHECK(fake_audio_find("format csd-0=1210", 0) >= 0);
    CHECK(fake_audio_find("format aac-profile=2", 0) >= 0);
    ac_aac_mc_destroy(d);
}

static void test_asc_given_passed_through(void) {
    setup(BOTH);
    ac_aac_mc *d = ac_aac_mc_create(NULL);
    const ac_audio_decoder *port = ac_aac_mc_decoder(d);
    static const uint8_t asc[] = {0x12, 0x08};
    CHECK_EQ_INT(port->open(port->ctx, AC_AUDIO_AAC_LC, asc, sizeof asc, 44100, 1), AC_OK);
    CHECK(fake_audio_find("format csd-0=1208", 0) >= 0);
    ac_aac_mc_destroy(d);
}

static void check_asc(int32_t codec, uint32_t rate, uint32_t channels, const uint8_t *want, size_t want_len) {
    uint8_t out[8];
    size_t len = 0;
    CHECK_EQ_INT(ac_aac_build_asc(codec, rate, channels, out, sizeof out, &len), AC_OK);
    CHECK_EQ_INT(len, want_len);
    CHECK(memcmp(out, want, want_len) == 0);
}

static void test_build_asc(void) {
    static const uint8_t eld_44k_2[] = {0xF8, 0xE8, 0x50, 0x00};
    static const uint8_t eld_48k_2[] = {0xF8, 0xE6, 0x50, 0x00};
    static const uint8_t lc_44k_2[] = {0x12, 0x10};
    static const uint8_t lc_48k_1[] = {0x11, 0x88};
    check_asc(AC_AUDIO_AAC_ELD, 44100, 2, eld_44k_2, sizeof eld_44k_2);
    check_asc(AC_AUDIO_AAC_ELD, 48000, 2, eld_48k_2, sizeof eld_48k_2);
    check_asc(AC_AUDIO_AAC_LC, 44100, 2, lc_44k_2, sizeof lc_44k_2);
    check_asc(AC_AUDIO_AAC_LC, 48000, 1, lc_48k_1, sizeof lc_48k_1);
    uint8_t out[4];
    size_t len = 0;
    CHECK_EQ_INT(ac_aac_build_asc(AC_AUDIO_AAC_LC, 12345, 2, out, sizeof out, &len), AC_ERR_INVALID);
    CHECK_EQ_INT(ac_aac_build_asc(AC_AUDIO_AAC_LC, 44100, 0, out, sizeof out, &len), AC_ERR_INVALID);
    CHECK_EQ_INT(ac_aac_build_asc(AC_AUDIO_AAC_LC, 44100, 8, out, sizeof out, &len), AC_ERR_INVALID);
    CHECK_EQ_INT(ac_aac_build_asc(AC_AUDIO_AAC_ELD, 44100, 2, out, 3, &len), AC_ERR_INVALID);
    CHECK_EQ_INT(ac_aac_build_asc(AC_AUDIO_ALAC, 44100, 2, out, sizeof out, &len), AC_ERR_INVALID);
    CHECK_EQ_INT(ac_aac_build_asc(AC_AUDIO_AAC_LC, 44100, 2, NULL, 4, &len), AC_ERR_INVALID);
    CHECK_EQ_INT(ac_aac_build_asc(AC_AUDIO_AAC_LC, 44100, 2, out, sizeof out, NULL), AC_ERR_INVALID);
}

static void test_decode_frames(void) {
    setup(BOTH);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    int16_t pcm[2 * 1024];
    size_t frames = 0;
    CHECK_EQ_INT(decode(d, pcm, 1024, &frames), AC_OK);
    CHECK_EQ_INT(frames, 480);
    for (int i = 0; i < 480; i++) {
        CHECK_EQ_INT(pcm[2 * i], fake_audio_sample(0, i, 0));
        CHECK_EQ_INT(pcm[2 * i + 1], fake_audio_sample(0, i, 1));
    }
    uint8_t in[16];
    CHECK_EQ_INT(fake_audio_last_input(in, sizeof in), sizeof UNIT);
    CHECK(memcmp(in, UNIT, sizeof UNIT) == 0);
    CHECK(fake_audio_find("queue-input size=8 pts=0", 0) >= 0);
    CHECK_EQ_INT(decode(d, pcm, 1024, &frames), AC_OK);
    CHECK_EQ_INT(pcm[0], fake_audio_sample(1, 0, 0));
    /* 480 samples at 44.1 kHz. */
    CHECK(fake_audio_find("queue-input size=8 pts=10884", 0) >= 0);
    CHECK_EQ_INT(fake_audio_count_prefix("release-output"), 2);
    ac_aac_mc_stats s;
    ac_aac_mc_get_stats(d, &s);
    CHECK_EQ_INT(s.units, 2);
    CHECK_EQ_INT(s.frames_out, 960);
    ac_aac_mc_destroy(d);
}

static void test_decoder_delay(void) {
    setup(BOTH);
    fake_audio_codec_output(1024, 2, 2);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_LC, 2);
    int16_t pcm[2 * 2048];
    size_t frames = 7;
    CHECK_EQ_INT(decode(d, pcm, 2048, &frames), AC_OK);
    CHECK_EQ_INT(frames, 0);
    CHECK_EQ_INT(decode(d, pcm, 2048, &frames), AC_OK);
    CHECK_EQ_INT(frames, 0);
    CHECK_EQ_INT(decode(d, pcm, 2048, &frames), AC_OK);
    CHECK_EQ_INT(frames, 1024);
    CHECK_EQ_INT(pcm[2 * 5], fake_audio_sample(0, 5, 0));
    ac_aac_mc_destroy(d);
}

static void test_pending_kept_in_order(void) {
    setup(BOTH);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    int16_t all[2 * 4 * 480];
    size_t total = 0;
    for (int unit = 0; unit < 4; unit++) {
        int16_t pcm[2 * 300];
        size_t frames = 0;
        CHECK_EQ_INT(decode(d, pcm, 300, &frames), AC_OK);
        CHECK(frames <= 300);
        memcpy(all + 2 * total, pcm, sizeof(int16_t) * 2 * frames);
        total += frames;
    }
    CHECK_EQ_INT(total, 1200);
    for (size_t f = 0; f < total; f++) {
        int output = (int)(f / 480);
        int frame = (int)(f % 480);
        CHECK_EQ_INT(all[2 * f], fake_audio_sample(output, frame, 0));
        CHECK_EQ_INT(all[2 * f + 1], fake_audio_sample(output, frame, 1));
    }
    ac_aac_mc_destroy(d);
}

static void test_pending_overflow_dropped(void) {
    setup(BOTH);
    fake_audio_codec_output(3000, 2, 0);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_LC, 2);
    int16_t pcm[2];
    size_t frames = 0;
    CHECK_EQ_INT(decode(d, pcm, 1, &frames), AC_OK);
    CHECK_EQ_INT(decode(d, pcm, 1, &frames), AC_OK);
    CHECK_EQ_INT(frames, 1);
    ac_aac_mc_stats s;
    ac_aac_mc_get_stats(d, &s);
    /* 6000 decoded, 2 returned, AC_AAC_MC_PENDING_FRAMES kept. */
    CHECK_EQ_INT(s.frames_dropped, 6000 - 2 - AC_AAC_MC_PENDING_FRAMES);
    ac_aac_mc_destroy(d);
}

static void test_mono_to_stereo(void) {
    setup(BOTH);
    fake_audio_codec_output(480, 1, 0);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    int16_t pcm[2 * 480];
    size_t frames = 0;
    CHECK_EQ_INT(decode(d, pcm, 480, &frames), AC_OK);
    CHECK_EQ_INT(frames, 480);
    for (int i = 0; i < 480; i++) {
        CHECK_EQ_INT(pcm[2 * i], fake_audio_sample(0, i, 0));
        CHECK_EQ_INT(pcm[2 * i + 1], fake_audio_sample(0, i, 0));
    }
    ac_aac_mc_destroy(d);
}

static void test_stereo_to_mono(void) {
    setup(BOTH);
    fake_audio_codec_output(480, 2, 0);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_LC, 1);
    int16_t pcm[480];
    size_t frames = 0;
    CHECK_EQ_INT(decode(d, pcm, 480, &frames), AC_OK);
    CHECK_EQ_INT(frames, 480);
    for (int i = 0; i < 480; i++) {
        CHECK_EQ_INT(pcm[i], (fake_audio_sample(0, i, 0) + fake_audio_sample(0, i, 1)) / 2);
    }
    ac_aac_mc_destroy(d);
}

static void test_six_channels_keep_first_two(void) {
    setup(BOTH);
    fake_audio_codec_output(100, 6, 0);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_LC, 2);
    int16_t pcm[2 * 100];
    size_t frames = 0;
    CHECK_EQ_INT(decode(d, pcm, 100, &frames), AC_OK);
    CHECK_EQ_INT(frames, 100);
    CHECK_EQ_INT(pcm[2 * 7], fake_audio_sample(0, 7, 0));
    CHECK_EQ_INT(pcm[2 * 7 + 1], fake_audio_sample(0, 7, 1));
    ac_aac_mc_destroy(d);
}

static void test_input_timeout(void) {
    setup(BOTH);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    fake_audio_codec_input_timeouts(1);
    int16_t pcm[2 * 480];
    size_t frames = 9;
    CHECK_EQ_INT(decode(d, pcm, 480, &frames), AC_ERR_TIMEOUT);
    CHECK_EQ_INT(frames, 0);
    CHECK_EQ_INT(fake_audio_count_prefix("queue-input"), 0);
    ac_aac_mc_stats s;
    ac_aac_mc_get_stats(d, &s);
    CHECK_EQ_INT(s.input_timeouts, 1);
    CHECK_EQ_INT(decode(d, pcm, 480, &frames), AC_OK);
    CHECK_EQ_INT(frames, 480);
    ac_aac_mc_destroy(d);
}

static void test_unit_too_large(void) {
    setup(BOTH);
    fake_audio_codec_input_size(4);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    int16_t pcm[2 * 480];
    size_t frames = 0;
    CHECK_EQ_INT(decode(d, pcm, 480, &frames), AC_ERR_INVALID);
    /* The input buffer goes back empty, so the decoder does not lose it. */
    CHECK(fake_audio_find("queue-input size=0", 0) >= 0);
    CHECK_EQ_INT(frames, 0);
    ac_aac_mc_destroy(d);
}

static void test_output_error(void) {
    setup(BOTH);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    fake_audio_codec_output_error(AMEDIA_ERROR_UNKNOWN);
    int16_t pcm[2 * 480];
    size_t frames = 0;
    CHECK_EQ_INT(decode(d, pcm, 480, &frames), AC_ERR_IO);
    ac_aac_mc_destroy(d);
}

static void test_flush_drops_pending(void) {
    setup(BOTH);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    int16_t pcm[2 * 480];
    size_t frames = 0;
    CHECK_EQ_INT(decode(d, pcm, 100, &frames), AC_OK); /* 380 frames kept */
    const ac_audio_decoder *port = ac_aac_mc_decoder(d);
    port->flush(port->ctx);
    CHECK(fake_audio_find("flush " C2, 0) >= 0);
    CHECK_EQ_INT(decode(d, pcm, 480, &frames), AC_OK);
    CHECK_EQ_INT(frames, 480);
    CHECK_EQ_INT(pcm[0], fake_audio_sample(1, 0, 0));
    ac_aac_mc_destroy(d);
}

static void test_close_and_reopen(void) {
    setup(BOTH);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    const ac_audio_decoder *port = ac_aac_mc_decoder(d);
    port->close(port->ctx);
    CHECK(fake_audio_find("delete " C2, 0) > fake_audio_find("stop " C2, 0));
    CHECK_EQ_STR(ac_aac_mc_name(d), "");
    CHECK_EQ_INT(fake_audio_codecs_alive(), 0);
    int16_t pcm[2 * 480];
    size_t frames = 0;
    CHECK_EQ_INT(decode(d, pcm, 480, &frames), AC_ERR_STATE);
    port->close(port->ctx); /* twice is harmless */
    port->flush(port->ctx); /* with no decoder too */
    CHECK_EQ_INT(port->open(port->ctx, AC_AUDIO_AAC_LC, NULL, 0, 44100, 2), AC_OK);
    /* Opening again replaces the running decoder. */
    CHECK_EQ_INT(port->open(port->ctx, AC_AUDIO_AAC_ELD, NULL, 0, 44100, 2), AC_OK);
    CHECK_EQ_INT(fake_audio_codecs_alive(), 1);
    CHECK_EQ_INT(decode(d, pcm, 480, &frames), AC_OK);
    ac_aac_mc_destroy(d);
    CHECK_EQ_INT(fake_audio_codecs_alive(), 0);
}

static void test_invalid_arguments(void) {
    setup(BOTH);
    CHECK(ac_aac_mc_decoder(NULL) == NULL);
    CHECK_EQ_STR(ac_aac_mc_name(NULL), "");
    ac_aac_mc_destroy(NULL);
    ac_aac_mc_get_stats(NULL, NULL);
    ac_aac_mc_options options = {sizeof options, 500, 100};
    ac_aac_mc *d = ac_aac_mc_create(&options);
    const ac_audio_decoder *port = ac_aac_mc_decoder(d);
    CHECK_EQ_INT(port->size, sizeof(ac_audio_decoder));
    CHECK(port->ctx == d);
    static const uint8_t asc[] = {0x12, 0x10};
    CHECK_EQ_INT(port->open(port->ctx, AC_AUDIO_ALAC, NULL, 0, 44100, 2), AC_ERR_INVALID);
    CHECK_EQ_INT(port->open(port->ctx, AC_AUDIO_AAC_LC, NULL, 0, 0, 2), AC_ERR_INVALID);
    CHECK_EQ_INT(port->open(port->ctx, AC_AUDIO_AAC_LC, NULL, 0, 44100, 0), AC_ERR_INVALID);
    CHECK_EQ_INT(port->open(port->ctx, AC_AUDIO_AAC_LC, NULL, 0, 44100, 3), AC_ERR_INVALID);
    CHECK_EQ_INT(port->open(port->ctx, AC_AUDIO_AAC_LC, NULL, 2, 44100, 2), AC_ERR_INVALID);
    /* No asc and a rate AAC cannot signal. */
    CHECK_EQ_INT(port->open(port->ctx, AC_AUDIO_AAC_LC, NULL, 0, 12345, 2), AC_ERR_INVALID);
    CHECK_EQ_INT(fake_audio_codecs_alive(), 0);
    CHECK_EQ_INT(port->open(port->ctx, AC_AUDIO_AAC_LC, asc, sizeof asc, 44100, 2), AC_OK);
    int16_t pcm[8];
    size_t frames = 3;
    CHECK_EQ_INT(port->decode(port->ctx, NULL, 4, pcm, 4, &frames), AC_ERR_INVALID);
    CHECK_EQ_INT(frames, 0);
    CHECK_EQ_INT(port->decode(port->ctx, UNIT, 0, pcm, 4, &frames), AC_ERR_INVALID);
    CHECK_EQ_INT(port->decode(port->ctx, UNIT, sizeof UNIT, NULL, 4, &frames), AC_ERR_INVALID);
    CHECK_EQ_INT(port->decode(port->ctx, UNIT, sizeof UNIT, pcm, 0, &frames), AC_ERR_INVALID);
    CHECK_EQ_INT(port->decode(port->ctx, UNIT, sizeof UNIT, pcm, 4, NULL), AC_ERR_INVALID);
    CHECK_EQ_INT(fake_audio_count_prefix("queue-input"), 0);
    ac_aac_mc_destroy(d);
}

static void *flush_loop(void *arg) {
    const ac_audio_decoder *port = arg;
    for (int i = 0; i < 200; i++) {
        port->flush(port->ctx);
    }
    return NULL;
}

static void test_concurrent_flush(void) {
    setup(BOTH);
    ac_aac_mc *d = open_decoder(AC_AUDIO_AAC_ELD, 2);
    pthread_t t;
    CHECK_EQ_INT(pthread_create(&t, NULL, flush_loop, (void *)ac_aac_mc_decoder(d)), 0);
    int16_t pcm[2 * 480];
    for (int i = 0; i < 200; i++) {
        size_t frames = 0;
        CHECK_EQ_INT(decode(d, pcm, 480, &frames), AC_OK);
        CHECK(frames <= 480);
    }
    pthread_join(t, NULL);
    ac_aac_mc_destroy(d);
    CHECK_EQ_INT(fake_audio_codecs_alive(), 0);
}

static const test_case cases[] = {
    {"pick_c2_first", test_pick_c2_first},
    {"pick_omx_second", test_pick_omx_second},
    {"pick_by_type_last", test_pick_by_type_last},
    {"refused_candidate_skipped", test_refused_candidate_skipped},
    {"no_decoder", test_no_decoder},
    {"csd_golden_eld", test_csd_golden_eld},
    {"csd_golden_lc", test_csd_golden_lc},
    {"asc_given_passed_through", test_asc_given_passed_through},
    {"build_asc", test_build_asc},
    {"decode_frames", test_decode_frames},
    {"decoder_delay", test_decoder_delay},
    {"pending_kept_in_order", test_pending_kept_in_order},
    {"pending_overflow_dropped", test_pending_overflow_dropped},
    {"mono_to_stereo", test_mono_to_stereo},
    {"stereo_to_mono", test_stereo_to_mono},
    {"six_channels_keep_first_two", test_six_channels_keep_first_two},
    {"input_timeout", test_input_timeout},
    {"unit_too_large", test_unit_too_large},
    {"output_error", test_output_error},
    {"flush_drops_pending", test_flush_drops_pending},
    {"close_and_reopen", test_close_and_reopen},
    {"invalid_arguments", test_invalid_arguments},
    {"concurrent_flush", test_concurrent_flush},
};

CHECK_MAIN(cases)
