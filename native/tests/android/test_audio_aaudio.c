/*
 * Tests of the AAudio PCM output (native/src/android/audio_aaudio.c) against the fake audio NDK: stream settings,
 * the pull from the data callback, the first frame's time from the stream timestamp and its fallback, the stats,
 * buffer growth on underruns, the restart on a route change (disconnect), and the error paths.
 */
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "aircast/aircast.h"
#include "audio_aaudio.h"
#include "check.h"
#include "fake_audio_ndk.h"

#define MS INT64_C(1000000)
#define S INT64_C(1000000000)

static int64_t g_now = 1000 * MS;

static int64_t fake_clock(void *ctx) {
    (void)ctx;
    return __atomic_load_n(&g_now, __ATOMIC_SEQ_CST);
}

/* What the pull saw, for the checks. */
static struct {
    int calls;
    uint32_t frames;
    int64_t first_ns;
    int16_t next; /* next sample value written */
} g_pull;

static uint32_t pull(void *ctx, int16_t *pcm, uint32_t frames, int64_t first_ns) {
    (void)ctx;
    __atomic_add_fetch(&g_pull.calls, 1, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_pull.frames, frames, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_pull.first_ns, first_ns, __ATOMIC_SEQ_CST);
    for (uint32_t i = 0; i < frames * 2; i++) {
        pcm[i] = g_pull.next++;
    }
    return frames;
}

static void setup(void) {
    fake_audio_reset();
    memset(&g_pull, 0, sizeof g_pull);
    check_on_failure = fake_audio_dump;
}

static ac_aaudio *create_manual(void) {
    ac_aaudio_options options = {sizeof options, fake_clock, NULL, true, 0};
    ac_aaudio *a = ac_aaudio_create(&options);
    CHECK(a != NULL);
    return a;
}

static const ac_pcm_output *port_of(ac_aaudio *a) {
    return ac_aaudio_output(a);
}

static ac_aaudio *open_started(void) {
    ac_aaudio *a = create_manual();
    const ac_pcm_output *p = port_of(a);
    CHECK_EQ_INT(p->open(p->ctx, 44100, 2, pull, NULL), AC_OK);
    CHECK_EQ_INT(p->start(p->ctx), AC_OK);
    return a;
}

static ac_pcm_stats stats_of(ac_aaudio *a) {
    ac_pcm_stats s;
    memset(&s, 0xAB, sizeof s);
    s.size = sizeof s;
    port_of(a)->stats(port_of(a)->ctx, &s);
    return s;
}

static void run_callback(int32_t frames) {
    int16_t pcm[2 * 8192];
    CHECK(frames <= 8192);
    CHECK_EQ_INT(fake_aa_callback(pcm, frames), AAUDIO_CALLBACK_RESULT_CONTINUE);
}

static void test_open_settings(void) {
    setup();
    ac_aaudio *a = create_manual();
    const ac_pcm_output *p = port_of(a);
    CHECK_EQ_INT(p->size, sizeof(ac_pcm_output));
    CHECK(p->ctx == a);
    CHECK_EQ_INT(p->open(p->ctx, 44100, 2, pull, NULL), AC_OK);
    CHECK(fake_audio_find("aa-open rate=44100 ch=2 fmt=1 share=1 perf=12 usage=1 content=2", 0) >= 0);
    CHECK(fake_audio_find("aa-buffer 384 -> 384", 0) >= 0);
    /* open does not start playback. */
    CHECK_EQ_INT(fake_audio_count_prefix("aa-start"), 0);
    ac_pcm_stats s = stats_of(a);
    CHECK_EQ_INT(s.burst_frames, 192);
    CHECK_EQ_INT(s.buffer_frames, 384);
    CHECK_EQ_INT(s.frames_written, 0);
    CHECK_EQ_INT(s.underruns, 0);
    CHECK_EQ_INT(s.frame_position, -1);
    ac_aaudio_destroy(a);
    CHECK_EQ_INT(fake_aa_streams_open(), 0);
}

static void test_pull_fills_callback(void) {
    setup();
    ac_aaudio *a = open_started();
    int16_t pcm[2 * 192];
    memset(pcm, 0, sizeof pcm);
    CHECK_EQ_INT(fake_aa_callback(pcm, 192), AAUDIO_CALLBACK_RESULT_CONTINUE);
    CHECK_EQ_INT(g_pull.calls, 1);
    CHECK_EQ_INT(g_pull.frames, 192);
    for (int i = 0; i < 2 * 192; i++) {
        CHECK_EQ_INT(pcm[i], i);
    }
    run_callback(100);
    CHECK_EQ_INT(stats_of(a).frames_written, 292);
    ac_aaudio_destroy(a);
}

static void test_first_ns_from_timestamp(void) {
    setup();
    ac_aaudio *a = open_started();
    run_callback(4410); /* 100 ms written */
    /* Frame 1000 heard at 5 s: frame 4410 is heard (4410 - 1000) / 44100 s later. */
    fake_aa_timestamp(true, 1000, 5 * S);
    run_callback(192);
    CHECK_EQ_INT(g_pull.first_ns, 5 * S + (int64_t)(4410 - 1000) * S / 44100);
    ac_pcm_stats s = stats_of(a);
    CHECK_EQ_INT(s.frame_position, 1000);
    CHECK_EQ_INT(s.time_ns, 5 * S);
    ac_aaudio_destroy(a);
}

static void test_first_ns_fallback(void) {
    setup();
    ac_aaudio *a = open_started();
    run_callback(192);
    /* No timestamp: heard after the buffer (384 frames). */
    CHECK_EQ_INT(g_pull.first_ns, fake_clock(NULL) + 384 * S / 44100);
    /* A timestamp that goes away again (route change warming up) falls back too. */
    fake_aa_timestamp(true, 0, 2 * S);
    run_callback(192);
    CHECK_EQ_INT(g_pull.first_ns, 2 * S + 192 * S / 44100);
    fake_aa_timestamp(false, 0, 0);
    run_callback(192);
    CHECK_EQ_INT(g_pull.first_ns, fake_clock(NULL) + 384 * S / 44100);
    CHECK_EQ_INT(stats_of(a).frame_position, -1);
    ac_aaudio_destroy(a);
}

static void test_buffer_growth_on_underrun(void) {
    setup();
    ac_aaudio *a = open_started();
    run_callback(192);
    CHECK_EQ_INT(fake_aa_buffer(), 384);
    fake_aa_add_xruns(1);
    run_callback(192);
    CHECK_EQ_INT(fake_aa_buffer(), 576);
    CHECK_EQ_INT(stats_of(a).buffer_frames, 576);
    CHECK_EQ_INT(stats_of(a).underruns, 1);
    /* No new underrun: no growth. */
    run_callback(192);
    CHECK_EQ_INT(fake_aa_buffer(), 576);
    /* Grows one burst per new underrun, up to 100 ms (4410 frames). */
    for (int i = 0; i < 40; i++) {
        fake_aa_add_xruns(1);
        run_callback(192);
    }
    CHECK_EQ_INT(fake_aa_buffer(), 4410);
    CHECK_EQ_INT(stats_of(a).underruns, 41);
    ac_aaudio_destroy(a);
}

static void test_buffer_growth_capped_by_capacity(void) {
    setup();
    fake_aa_capacity(700);
    ac_aaudio *a = open_started();
    for (int i = 0; i < 5; i++) {
        fake_aa_add_xruns(1);
        run_callback(192);
    }
    CHECK_EQ_INT(fake_aa_buffer(), 700);
    ac_aaudio_destroy(a);

    setup();
    ac_aaudio_options options = {sizeof options, fake_clock, NULL, true, 10}; /* 10 ms: 441 frames */
    a = ac_aaudio_create(&options);
    const ac_pcm_output *p = port_of(a);
    CHECK_EQ_INT(p->open(p->ctx, 44100, 2, pull, NULL), AC_OK);
    CHECK_EQ_INT(p->start(p->ctx), AC_OK);
    for (int i = 0; i < 5; i++) {
        fake_aa_add_xruns(1);
        run_callback(192);
    }
    /* Never below two bursts. */
    CHECK_EQ_INT(fake_aa_buffer(), 441);
    ac_aaudio_destroy(a);
}

static void test_route_change_restarts(void) {
    setup();
    ac_aaudio *a = open_started();
    run_callback(1000);
    fake_aa_add_xruns(2);
    run_callback(1000);
    CHECK(fake_aa_error(AAUDIO_ERROR_DISCONNECTED));
    /* Nothing happens on the error callback's thread. */
    CHECK_EQ_INT(fake_audio_count_prefix("aa-close"), 0);
    CHECK(ac_aaudio_service(a));
    CHECK_EQ_INT(ac_aaudio_restarts(a), 1);
    int close = fake_audio_find("aa-close", 0);
    int reopen = fake_audio_find("aa-open", close);
    CHECK(close >= 0 && reopen > close);
    CHECK(fake_audio_find("aa-start", reopen) > reopen);
    CHECK_EQ_INT(fake_aa_streams_open(), 1);
    CHECK(fake_aa_started());
    /* The new stream starts at two bursts again. */
    CHECK_EQ_INT(fake_aa_buffer(), 384);
    /* Frame numbers and underruns go on across the restart. */
    run_callback(500);
    fake_aa_add_xruns(1);
    fake_aa_timestamp(true, 100, 9 * S);
    run_callback(192);
    ac_pcm_stats s = stats_of(a);
    CHECK_EQ_INT(s.frames_written, 2692);
    CHECK_EQ_INT(s.frame_position, 2100);
    CHECK_EQ_INT(s.underruns, 3);
    /* The first frame of that last pull was frame 2500 overall, 500 of the new stream. */
    CHECK_EQ_INT(g_pull.first_ns, 9 * S + (int64_t)(500 - 100) * S / 44100);
    /* No error pending: nothing to do. */
    CHECK(!ac_aaudio_service(a));
    ac_aaudio_destroy(a);
}

static void test_restart_while_stopped_stays_stopped(void) {
    setup();
    ac_aaudio *a = open_started();
    port_of(a)->stop(port_of(a)->ctx);
    CHECK(fake_audio_find("aa-stop", 0) >= 0);
    int16_t pcm[2 * 16];
    CHECK_EQ_INT(fake_aa_callback(pcm, 16), -1);
    CHECK(fake_aa_error(AAUDIO_ERROR_DISCONNECTED));
    CHECK(ac_aaudio_service(a));
    int reopen = fake_audio_find("aa-open", fake_audio_find("aa-close", 0));
    CHECK(reopen > 0);
    CHECK_EQ_INT(fake_audio_find("aa-start", reopen), -1);
    CHECK(!fake_aa_started());
    /* start plays the new stream. */
    CHECK_EQ_INT(port_of(a)->start(port_of(a)->ctx), AC_OK);
    CHECK(fake_aa_started());
    ac_aaudio_destroy(a);
}

static void test_restart_retries_failed_reopen(void) {
    setup();
    ac_aaudio *a = open_started();
    fake_aa_fail_open(1);
    CHECK(fake_aa_error(AAUDIO_ERROR_DISCONNECTED));
    CHECK(!ac_aaudio_service(a));
    CHECK_EQ_INT(fake_aa_streams_open(), 0);
    /* No stream: the stats say so, start waits for the next stream. */
    ac_pcm_stats s = stats_of(a);
    CHECK_EQ_INT(s.frame_position, -1);
    CHECK_EQ_INT(port_of(a)->start(port_of(a)->ctx), AC_OK);
    CHECK(ac_aaudio_service(a));
    CHECK_EQ_INT(fake_aa_streams_open(), 1);
    CHECK(fake_aa_started());
    CHECK_EQ_INT(ac_aaudio_restarts(a), 1);
    ac_aaudio_destroy(a);
}

static void test_restart_start_failure_retried(void) {
    setup();
    ac_aaudio *a = open_started();
    fake_aa_fail_start(true);
    CHECK(fake_aa_error(AAUDIO_ERROR_DISCONNECTED));
    CHECK(ac_aaudio_service(a));
    CHECK(!fake_aa_started());
    fake_aa_fail_start(false);
    CHECK(ac_aaudio_service(a));
    CHECK(fake_aa_started());
    CHECK_EQ_INT(fake_aa_streams_open(), 1);
    ac_aaudio_destroy(a);
}

static void *callback_loop(void *arg) {
    volatile int *stop = arg;
    int16_t pcm[2 * 192];
    while (!__atomic_load_n(stop, __ATOMIC_SEQ_CST)) {
        fake_aa_callback(pcm, 192);
    }
    return NULL;
}

static void test_restart_thread(void) {
    setup();
    ac_aaudio *a = ac_aaudio_create(NULL);
    CHECK(a != NULL);
    const ac_pcm_output *p = port_of(a);
    CHECK_EQ_INT(p->open(p->ctx, 48000, 2, pull, NULL), AC_OK);
    CHECK_EQ_INT(p->start(p->ctx), AC_OK);
    int stop = 0;
    pthread_t t;
    CHECK_EQ_INT(pthread_create(&t, NULL, callback_loop, &stop), 0);
    for (int round = 1; round <= 3; round++) {
        CHECK(fake_aa_error(AAUDIO_ERROR_DISCONNECTED));
        for (int i = 0; i < 2000 && ac_aaudio_restarts(a) < (uint32_t)round; i++) {
            struct timespec ts = {0, 1000 * 1000};
            nanosleep(&ts, NULL);
        }
        CHECK_EQ_INT(ac_aaudio_restarts(a), round);
        /* The callback loop finds the new stream once it is there. */
        for (int i = 0; i < 2000 && !fake_aa_started(); i++) {
            struct timespec ts = {0, 1000 * 1000};
            nanosleep(&ts, NULL);
        }
        CHECK(fake_aa_started());
    }
    __atomic_store_n(&stop, 1, __ATOMIC_SEQ_CST);
    pthread_join(t, NULL);
    CHECK_EQ_INT(fake_aa_streams_open(), 1);
    ac_aaudio_destroy(a);
    CHECK_EQ_INT(fake_aa_streams_open(), 0);
}

static void test_restart_thread_retries(void) {
    setup();
    fake_aa_fail_open(0);
    ac_aaudio *a = ac_aaudio_create(NULL);
    const ac_pcm_output *p = port_of(a);
    CHECK_EQ_INT(p->open(p->ctx, 44100, 2, pull, NULL), AC_OK);
    fake_aa_fail_open(2);
    CHECK(fake_aa_error(AAUDIO_ERROR_DISCONNECTED));
    for (int i = 0; i < 3000 && ac_aaudio_restarts(a) < 1; i++) {
        struct timespec ts = {0, 1000 * 1000};
        nanosleep(&ts, NULL);
    }
    CHECK_EQ_INT(ac_aaudio_restarts(a), 1);
    CHECK_EQ_INT(fake_audio_count_prefix("aa-open-fail"), 2);
    CHECK_EQ_INT(fake_aa_streams_open(), 1);
    ac_aaudio_destroy(a);
}

static void test_close_cancels_restart(void) {
    setup();
    ac_aaudio *a = open_started();
    CHECK(fake_aa_error(AAUDIO_ERROR_DISCONNECTED));
    port_of(a)->close(port_of(a)->ctx);
    CHECK(!ac_aaudio_service(a));
    CHECK_EQ_INT(fake_aa_streams_open(), 0);
    CHECK(!fake_aa_error(AAUDIO_ERROR_DISCONNECTED));
    ac_pcm_stats s = stats_of(a);
    CHECK_EQ_INT(s.frame_position, -1);
    CHECK_EQ_INT(s.buffer_frames, 0);
    /* Open again after a close. */
    CHECK_EQ_INT(port_of(a)->open(port_of(a)->ctx, 44100, 1, pull, NULL), AC_OK);
    CHECK_EQ_INT(stats_of(a).frames_written, 0);
    ac_aaudio_destroy(a);
}

static void test_rate_mismatch_refused(void) {
    setup();
    fake_aa_actual(48000, 2);
    ac_aaudio *a = create_manual();
    const ac_pcm_output *p = port_of(a);
    CHECK_EQ_INT(p->open(p->ctx, 44100, 2, pull, NULL), AC_ERR_UNSUPPORTED);
    CHECK_EQ_INT(fake_aa_streams_open(), 0);
    fake_aa_actual(44100, 1);
    CHECK_EQ_INT(p->open(p->ctx, 44100, 2, pull, NULL), AC_ERR_UNSUPPORTED);
    CHECK_EQ_INT(p->start(p->ctx), AC_ERR_STATE);
    ac_aaudio_destroy(a);
}

static void test_open_and_start_failures(void) {
    setup();
    fake_aa_fail_open(1);
    ac_aaudio *a = create_manual();
    const ac_pcm_output *p = port_of(a);
    CHECK_EQ_INT(p->open(p->ctx, 44100, 2, pull, NULL), AC_ERR_IO);
    CHECK_EQ_INT(p->open(p->ctx, 44100, 2, pull, NULL), AC_OK);
    fake_aa_fail_start(true);
    CHECK_EQ_INT(p->start(p->ctx), AC_ERR_IO);
    fake_aa_fail_start(false);
    CHECK_EQ_INT(p->start(p->ctx), AC_OK);
    ac_aaudio_destroy(a);
}

static void test_invalid_and_state(void) {
    setup();
    CHECK(ac_aaudio_output(NULL) == NULL);
    CHECK(!ac_aaudio_service(NULL));
    CHECK_EQ_INT(ac_aaudio_restarts(NULL), 0);
    ac_aaudio_destroy(NULL);
    ac_aaudio *a = create_manual();
    const ac_pcm_output *p = port_of(a);
    CHECK_EQ_INT(p->start(p->ctx), AC_ERR_STATE);
    p->stop(p->ctx);
    p->close(p->ctx);
    CHECK_EQ_INT(p->open(p->ctx, 0, 2, pull, NULL), AC_ERR_INVALID);
    CHECK_EQ_INT(p->open(p->ctx, 44100, 0, pull, NULL), AC_ERR_INVALID);
    CHECK_EQ_INT(p->open(p->ctx, 44100, 3, pull, NULL), AC_ERR_INVALID);
    CHECK_EQ_INT(p->open(p->ctx, 44100, 2, NULL, NULL), AC_ERR_INVALID);
    CHECK_EQ_INT(fake_audio_count_prefix("aa-open"), 0);
    CHECK_EQ_INT(p->open(p->ctx, 44100, 2, pull, NULL), AC_OK);
    CHECK_EQ_INT(p->open(p->ctx, 44100, 2, pull, NULL), AC_ERR_STATE);
    /* stats only writes what the caller's size covers. */
    ac_pcm_stats s;
    memset(&s, 0x5A, sizeof s);
    s.size = (uint32_t)offsetof(ac_pcm_stats, frames_written);
    p->stats(p->ctx, &s);
    CHECK_EQ_INT(s.frame_position, -1);
    CHECK_EQ_INT(s.size, offsetof(ac_pcm_stats, frames_written));
    uint64_t untouched;
    memset(&untouched, 0x5A, sizeof untouched);
    CHECK(s.frames_written == untouched);
    p->stats(p->ctx, NULL);
    s.size = 0;
    p->stats(p->ctx, &s);
    CHECK_EQ_INT(s.size, 0);
    /* Zero-length callbacks are ignored. */
    CHECK_EQ_INT(p->start(p->ctx), AC_OK);
    int16_t pcm[2];
    CHECK_EQ_INT(fake_aa_callback(pcm, 0), AAUDIO_CALLBACK_RESULT_CONTINUE);
    CHECK_EQ_INT(g_pull.calls, 0);
    ac_aaudio_destroy(a);
    CHECK_EQ_INT(fake_aa_streams_open(), 0);
}

static const test_case cases[] = {
    {"open_settings", test_open_settings},
    {"pull_fills_callback", test_pull_fills_callback},
    {"first_ns_from_timestamp", test_first_ns_from_timestamp},
    {"first_ns_fallback", test_first_ns_fallback},
    {"buffer_growth_on_underrun", test_buffer_growth_on_underrun},
    {"buffer_growth_capped_by_capacity", test_buffer_growth_capped_by_capacity},
    {"route_change_restarts", test_route_change_restarts},
    {"restart_while_stopped_stays_stopped", test_restart_while_stopped_stays_stopped},
    {"restart_retries_failed_reopen", test_restart_retries_failed_reopen},
    {"restart_start_failure_retried", test_restart_start_failure_retried},
    {"restart_thread", test_restart_thread},
    {"restart_thread_retries", test_restart_thread_retries},
    {"close_cancels_restart", test_close_cancels_restart},
    {"rate_mismatch_refused", test_rate_mismatch_refused},
    {"open_and_start_failures", test_open_and_start_failures},
    {"invalid_and_state", test_invalid_and_state},
};

CHECK_MAIN(cases)
