/*
 * Tests of the MediaCodec video sink (native/src/android/video_mediacodec.c) against the fake NDK, which records
 * every call: call order on configure, submit, flush and clear; a window detached and replaced mid-stream; an
 * H.264 to H.265 switch; input stalls waited out and, past the budget, dropped and counted; decoder back-pressure; the statistics of the nerd strip; clearing with no
 * window; the render timeline and the A/V offset; the real drain thread; submit_timed and its present times.
 */
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "aircast/aircast.h"
#include "check.h"
#include "fake_ndk.h"
#include "log_android.h"
#include "video_mediacodec.h"

#define MS INT64_C(1000000)
/* The A/V delay the hostile time cases also run with (video behind audio). */
#define AV_TEST_OFFSET_MS 500

static int64_t g_now = 1000 * MS;

static int64_t fake_clock(void *ctx) {
    (void)ctx;
    return __atomic_load_n(&g_now, __ATOMIC_SEQ_CST);
}

static void advance(int64_t ns) {
    __atomic_add_fetch(&g_now, ns, __ATOMIC_SEQ_CST);
}

static int64_t clock_now(void) {
    return fake_clock(NULL);
}

/* Input wait hook: the wait for an input buffer takes its whole timeout on the test clock. */
static void wait_on_clock(int64_t timeout_us) {
    advance(timeout_us * 1000);
}

/* Input wait hook: a real millisecond, for tests with a second thread. */
static void wait_real_ms(int64_t timeout_us) {
    (void)timeout_us;
    struct timespec ts = {0, 1000 * 1000};
    nanosleep(&ts, NULL);
}

/* H.264: SPS + PPS + IDR, an IDR alone, and a P slice. */
static const uint8_t H264_KEY[] = {0, 0, 0, 1, 0x67, 0x42, 0x00, 0x1f, 0, 0, 0, 1, 0x68, 0xce, 0x3c, 0x80,
                                   0, 0, 0, 1, 0x65, 0x88, 0x84, 0x00};
static const uint8_t H264_SPS_PPS[] = {0, 0, 0, 1, 0x67, 0x42, 0x00, 0x1f, 0, 0, 0, 1, 0x68, 0xce, 0x3c, 0x80};
static const uint8_t H264_IDR[] = {0, 0, 0, 1, 0x65, 0x88, 0x84, 0x00};
static const uint8_t H264_P[] = {0, 0, 0, 1, 0x41, 0x9a, 0x02, 0x03};
/* H.265: VPS + SPS + PPS + IDR_W_RADL, an IDR alone, and a TRAIL_R slice. */
static const uint8_t H265_KEY[] = {0, 0, 0, 1, 0x40, 0x01, 0x0c, 0, 0, 0, 1, 0x42, 0x01, 0x01,
                                   0, 0, 0, 1, 0x44, 0x01, 0xc1, 0, 0, 0, 1, 0x26, 0x01, 0xaf};
static const uint8_t H265_IDR[] = {0, 0, 0, 1, 0x26, 0x01, 0xaf, 0x09};
static const uint8_t H265_P[] = {0, 0, 0, 1, 0x02, 0x01, 0xd0, 0x11};

static ac_mc_video *g_video;
static const ac_video_sink *g_sink;

static ac_mc_video *open_video(bool manual) {
    fake_reset();
    check_on_failure = fake_dump;
    ac_mc_options options = {sizeof options, fake_clock, NULL, manual, 0, 0};
    g_video = ac_mc_video_create(&options);
    CHECK(g_video != NULL);
    g_sink = ac_mc_video_sink(g_video);
    CHECK(g_sink != NULL);
    CHECK_EQ_INT(g_sink->size, sizeof(ac_video_sink));
    return g_video;
}

static int submit(const uint8_t *unit, size_t len, int64_t pts_ns) {
    return g_sink->submit(g_sink->ctx, unit, len, pts_ns);
}

static ac_video_stats stats(void) {
    ac_video_stats s;
    memset(&s, 0, sizeof s);
    s.size = sizeof s;
    g_sink->stats(g_sink->ctx, &s);
    return s;
}

/* Index of prefix at or after from; fails the test when absent. */
static int expect(const char *prefix, int from) {
    int i = fake_find(prefix, from);
    if (i < 0) {
        fprintf(stderr, "missing call \"%s\" after line %d\n", prefix, from);
    }
    CHECK(i >= 0);
    return i;
}

/* Render time of the last release-at call. */
static int64_t last_release_ts(void) {
    for (int i = fake_count() - 1; i >= 0; i--) {
        const char *line = fake_line(i);
        const char *ts = strstr(line, "ts=");
        if (strncmp(line, "release-at", 10) == 0 && ts) {
            return strtoll(ts + 3, NULL, 10);
        }
    }
    CHECK(!"no release-at call");
    return 0;
}

static void test_configure_submit_flush_clear_order(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 64, 36);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1280, 720), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    g_sink->flush(g_sink->ctx);
    /* A flush keeps the decoder and its references: a P slice goes in at once, as it came. */
    int before = fake_count_prefix("queue-input");
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 16 * MS), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), before + 1);
    uint8_t got[64];
    CHECK_EQ_INT(fake_last_input(got, sizeof got), sizeof H264_P);
    CHECK_EQ_INT(submit(H264_IDR, sizeof H264_IDR, 33 * MS), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), before + 2);
    CHECK_EQ_INT(fake_last_input(got, sizeof got), sizeof H264_IDR);
    g_sink->stop_and_clear(g_sink->ctx, AC_STOP_VIDEO_RESET);

    int i = expect("create video/avc", 0);
    i = expect("configure surface=1", i);
    i = expect("start", i);
    i = expect("dequeue-input 10000", i);
    i = expect("queue-input", i);
    i = expect("release-at", i);
    i = expect("queue-input", i);
    i = expect("stop", i);
    i = expect("delete", i);
    /* The decoder is gone before the window is opened for EGL: a window takes one producer at a time. Black goes
     * through EGL, never a CPU lock, which would keep the window connected for good. */
    int disconnected = expect("win-disconnect 1 media", 0);
    CHECK(disconnected < i);
    i = expect("win-geometry 1 0x0 fmt=1", i);
    i = expect("egl-surface 1 ok", i);
    i = expect("gl-clear 0,0,0,255", i);
    i = expect("egl-swap 1", i);
    i = expect("egl-surface-destroy 1", i);
    i = expect("win-disconnect 1 egl", i);
    expect("egl-release-thread", i);
    CHECK_EQ_INT(fake_count_prefix("egl-surface 1 busy"), 0);
    CHECK_EQ_INT(fake_count_prefix("win-lock"), 0);
    CHECK_EQ_INT(fake_count_prefix("flush"), 0);
    CHECK(fake_window_black(w));
    CHECK(!fake_window_connected(w));
    CHECK_EQ_INT(fake_window_api(w), FAKE_API_NONE);
    CHECK_EQ_INT(fake_egl_live(), 0);

    ac_video_stats s = stats();
    CHECK_EQ_INT(s.codec, 0);
    CHECK_EQ_INT(s.frames_in, 0);
    ac_mc_video_destroy(v);
    CHECK_EQ_INT(fake_window_refs(w), 0);
    fake_window_free(w);
}

static void test_format_keys(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 16, 16);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 3840, 2160), AC_OK);
    expect("format mime=video/avc", 0);
    expect("format width=3840", 0);
    expect("format height=2160", 0);
    expect("format max-width=3840", 0);
    expect("format max-height=2160", 0);
    expect("format max-input-size=12441600", 0);
    expect("format low-latency=1", 0);
    expect("format priority=0", 0);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/* The placeholder window the decoder renders into while no window is attached (an image reader's window). */
#define PLACEHOLDER_ID FAKE_READER_ID_BASE

/*
 * AirPlay mirroring sends one IDR at the start of the stream, then only P slices. A detach (the activity goes to the
 * background, or Settings opens over it) must keep the decoder and its reference pictures: it moves onto a
 * placeholder window, keeps decoding without rendering, and moves onto the next window, where the very next P
 * slice shows.
 */
static void test_surface_detach_mid_stream(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w1 = fake_window_new(1, 32, 18);
    ANativeWindow *w2 = fake_window_new(2, 32, 18);
    ac_mc_video_set_window(v, w1);
    CHECK_EQ_INT(fake_window_refs(w1), 1);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 16 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);

    /* Detach: the decoder moves to the placeholder before the window reference is given back; nothing is deleted. */
    int mark = fake_count();
    ac_mc_video_set_window(v, NULL);
    /* One image: a reader holding back more buffers than the first window makes the move fail on a device. */
    int r = expect("reader-new 900 1920x1080 fmt=34 usage=256 max=1", mark);
    int s = expect("set-surface 900", r);
    expect("win-release 1", s);
    CHECK_EQ_INT(fake_find("delete", mark), -1);
    CHECK_EQ_INT(fake_find("create", mark), -1);
    CHECK_EQ_INT(fake_window_refs(w1), 0);
    CHECK(!fake_window_connected(w1));
    CHECK_EQ_INT(fake_image_readers(), 1);

    /* Detached: P slices keep the decoder's references up to date; their pictures are released unrendered. */
    mark = fake_count();
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 33 * MS), AC_OK);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 50 * MS), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), 4);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(fake_find("release-at", mark), -1);
    CHECK_EQ_INT(fake_count_prefix("release 0 render=0") + fake_count_prefix("release 1 render=0") +
                     fake_count_prefix("release 2 render=0") + fake_count_prefix("release 3 render=0"),
                 2);

    /* Attach another window: the same decoder moves onto it, the placeholder goes, the next P slice shows. */
    mark = fake_count();
    ac_mc_video_set_window(v, w2);
    int m = expect("set-surface 2", mark);
    expect("reader-delete 900", m);
    CHECK_EQ_INT(fake_find("create", mark), -1);
    CHECK_EQ_INT(fake_find("delete", mark), -1);
    CHECK(fake_window_connected(w2));
    CHECK_EQ_INT(fake_image_readers(), 0);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 66 * MS), AC_OK);
    uint8_t got[64];
    CHECK_EQ_INT(fake_last_input(got, sizeof got), sizeof H264_P); /* no parameter sets needed: same decoder */
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    expect("release-at", mark);

    ac_video_stats st = stats();
    CHECK_EQ_INT(st.frames_in, 5);
    CHECK_EQ_INT(st.frames_dropped, 0);
    CHECK_EQ_INT(st.frames_out, 3);

    /* Detach again, then destroy on the placeholder: the decoder goes first, then the placeholder. */
    ac_mc_video_set_window(v, NULL);
    CHECK_EQ_INT(fake_image_readers(), 1);
    mark = fake_count();
    ac_mc_video_destroy(v);
    expect("reader-delete 901", expect("delete", mark));
    CHECK_EQ_INT(fake_image_readers(), 0);
    CHECK_EQ_INT(fake_window_refs(w2), 0);
    fake_window_free(w1);
    fake_window_free(w2);
}

/*
 * When the decoder cannot be kept (no placeholder, or the move fails), it is deleted on detach and a new one starts
 * on the next window. The client sends no new IDR, so waiting for one would freeze the picture for the rest of the
 * session: the new decoder gets the cached SPS/PPS in front of the next unit, P slice or not, and decodes on.
 */
static void test_surface_detach_without_placeholder(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w1 = fake_window_new(1, 32, 18);
    ANativeWindow *w2 = fake_window_new(2, 32, 18);
    ac_mc_video_set_window(v, w1);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);

    fake_fail_image_reader(true);
    int mark = fake_count();
    ac_mc_video_set_window(v, NULL);
    int del = expect("delete", expect("reader-fail", mark));
    expect("win-release 1", del);
    CHECK_EQ_INT(fake_window_refs(w1), 0);
    CHECK(!fake_window_connected(w1));

    /* No window and no decoder: units are dropped and counted. */
    mark = fake_count();
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 16 * MS), AC_OK);
    CHECK_EQ_INT(fake_find("dequeue-input", mark), -1);
    CHECK_EQ_INT(stats().frames_dropped, 1);

    mark = fake_count();
    ac_mc_video_set_window(v, w2);
    expect("configure surface=2", expect("create video/avc", mark));
    CHECK(fake_window_connected(w2));

    /* The first P slice goes in at once, behind the cached parameter sets; the next ones go as they are. */
    int queued = fake_count_prefix("queue-input");
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 33 * MS), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), queued + 1);
    uint8_t got[64];
    CHECK_EQ_INT(fake_last_input(got, sizeof got), sizeof H264_SPS_PPS + sizeof H264_P);
    CHECK(memcmp(got, H264_SPS_PPS, sizeof H264_SPS_PPS) == 0);
    CHECK(memcmp(got + sizeof H264_SPS_PPS, H264_P, sizeof H264_P) == 0);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 50 * MS), AC_OK);
    CHECK_EQ_INT(fake_last_input(got, sizeof got), sizeof H264_P);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(stats().frames_out, 2);

    /* The same when the move onto the placeholder fails: the decoder is deleted, the placeholder too. */
    fake_fail_image_reader(false);
    fake_fail_set_surface(true);
    mark = fake_count();
    ac_mc_video_set_window(v, NULL);
    int s = expect("set-surface 900", expect("reader-new 900", mark));
    expect("reader-delete 900", expect("delete", s));
    CHECK_EQ_INT(fake_image_readers(), 0);
    CHECK(!fake_window_connected(w2));
    ac_mc_video_destroy(v);
    fake_window_free(w1);
    fake_window_free(w2);
}

/* A detach with no decoder running (configured, waiting for a window) needs no placeholder. */
static void test_detach_without_decoder_needs_no_placeholder(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    ac_mc_video_set_window(v, w);
    g_sink->stop_and_clear(g_sink->ctx, AC_STOP_MIRROR_STOPPED);
    ac_mc_video_set_window(v, NULL);
    CHECK_EQ_INT(fake_count_prefix("reader-"), 0);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/*
 * A codec or size change while detached starts no decoder on the placeholder: the configuration waits for a
 * window, and the decoder that starts then decodes P slices behind the cached parameter sets.
 */
static void test_configure_while_detached(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    ac_mc_video_set_window(v, NULL);
    CHECK_EQ_INT(fake_image_readers(), 1);
    int mark = fake_count();
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1280, 720), AC_OK);
    expect("reader-delete 900", expect("delete", mark));
    CHECK_EQ_INT(fake_find("create", mark), -1);
    ac_mc_video_set_window(v, w);
    expect("format width=1280", expect("create video/avc", mark));
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 16 * MS), AC_OK);
    uint8_t got[64];
    CHECK_EQ_INT(fake_last_input(got, sizeof got), sizeof H264_SPS_PPS + sizeof H264_P);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/*
 * The client changes size mid-session: the decoder restarts. The new SPS/PPS + IDR that follows goes as it is;
 * should P slices come first, they are decoded behind the cached parameter sets rather than dropped.
 */
static void test_size_change_mid_stream(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1280, 720), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("create"), 2);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 16 * MS), AC_OK);
    uint8_t got[64];
    CHECK_EQ_INT(fake_last_input(got, sizeof got), sizeof H264_KEY);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 33 * MS), AC_OK);
    CHECK_EQ_INT(fake_last_input(got, sizeof got), sizeof H264_P);

    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 50 * MS), AC_OK);
    CHECK_EQ_INT(fake_last_input(got, sizeof got), sizeof H264_SPS_PPS + sizeof H264_P);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    ac_video_stats s = stats();
    CHECK_EQ_INT(s.frames_dropped, 0);
    CHECK_EQ_INT(s.frames_out, 1); /* counted since the last configuration */
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/*
 * The watchdog clears the screen but the session goes on: when frames come back (P slices only), the new decoder
 * decodes them behind the parameter sets kept across the clear. Any other stop ends the session and forgets them.
 */
static void test_watchdog_clear_keeps_params(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    g_sink->stop_and_clear(g_sink->ctx, AC_STOP_WATCHDOG);
    CHECK(fake_window_black(w));
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    int queued = fake_count_prefix("queue-input");
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 16 * MS), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), queued + 1);
    uint8_t got[64];
    CHECK_EQ_INT(fake_last_input(got, sizeof got), sizeof H264_SPS_PPS + sizeof H264_P);

    g_sink->stop_and_clear(g_sink->ctx, AC_STOP_MIRROR_STOPPED);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    queued = fake_count_prefix("queue-input");
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 33 * MS), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), queued);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/* The debug trace counts the units fed to a restarted decoder before any IDR, and the pictures not rendered. */
static void test_trace_counts_blind_and_offscreen(void) {
    ac_mc_video *v = open_video(true);
    ac_android_log_set_level(AC_LOG_DEBUG);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    /* A watchdog clear and the frames coming back restart the decoder, parameter sets kept. */
    g_sink->stop_and_clear(g_sink->ctx, AC_STOP_WATCHDOG);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 16 * MS), AC_OK);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 33 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    ac_mc_video_set_window(v, NULL);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    advance(2000 * MS);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 50 * MS), AC_OK);
    int i = expect("log 3 aircast: video: trace in=4 queued=4 out=1", 0);
    CHECK(strstr(fake_line(i), " blind=3 offscreen=1") != NULL);
    ac_android_log_set_level(AC_LOG_INFO);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

static void test_surface_replaced_mid_stream(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w1 = fake_window_new(1, 8, 8);
    ANativeWindow *w2 = fake_window_new(2, 8, 8);
    ANativeWindow *w3 = fake_window_new(3, 8, 8);
    ac_mc_video_set_window(v, w1);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1280, 720), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);

    /* A new window moves the running decoder: no new decoder, the stream goes on. */
    int mark = fake_count();
    ac_mc_video_set_window(v, w2);
    expect("set-surface 2", mark);
    CHECK_EQ_INT(fake_find("delete", mark), -1);
    CHECK_EQ_INT(fake_window_refs(w1), 0);
    CHECK(fake_window_connected(w2));
    int queued = fake_count_prefix("queue-input");
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 16 * MS), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), queued + 1);

    /* When the move fails, the decoder is recreated on the new window instead. */
    fake_fail_set_surface(true);
    mark = fake_count();
    ac_mc_video_set_window(v, w3);
    int d = expect("delete", mark);
    int c = expect("create video/avc", d);
    expect("configure surface=3", c);
    CHECK_EQ_INT(fake_window_refs(w2), 0);
    CHECK(!fake_window_connected(w2));
    CHECK(fake_window_connected(w3));

    /* The same window twice changes nothing. */
    mark = fake_count();
    ac_mc_video_set_window(v, w3);
    CHECK_EQ_INT(fake_count(), mark);
    ac_mc_video_destroy(v);
    fake_window_free(w1);
    fake_window_free(w2);
    fake_window_free(w3);
}

static void test_h264_to_h265_switch(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    CHECK_EQ_INT(stats().codec, AC_CODEC_H264);

    int mark = fake_count();
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H265, 3840, 2160), AC_OK);
    int i = expect("stop", mark);
    i = expect("delete", i);
    i = expect("create video/hevc", i);
    i = expect("format mime=video/hevc", i);
    expect("configure surface=1", i);
    ac_video_stats s = stats();
    CHECK_EQ_INT(s.codec, AC_CODEC_H265);
    CHECK_EQ_INT(s.width, 3840);
    CHECK_EQ_INT(s.height, 2160);

    /* H.264 parameter sets are never injected into the H.265 decoder; an H.265 P slice waits for an IRAP. */
    int queued = fake_count_prefix("queue-input");
    CHECK_EQ_INT(submit(H265_P, sizeof H265_P, 16 * MS), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), queued);
    CHECK_EQ_INT(submit(H265_IDR, sizeof H265_IDR, 33 * MS), AC_OK);
    uint8_t got[64];
    CHECK_EQ_INT(fake_last_input(got, sizeof got), sizeof H265_IDR);
    CHECK(memcmp(got, H265_IDR, sizeof H265_IDR) == 0);

    /* With H.265 parameter sets seen, a later decoder restart injects them. */
    CHECK_EQ_INT(submit(H265_KEY, sizeof H265_KEY, 50 * MS), AC_OK);
    g_sink->stop_and_clear(g_sink->ctx, AC_STOP_WATCHDOG);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H265, 3840, 2160), AC_OK);
    CHECK_EQ_INT(submit(H265_IDR, sizeof H265_IDR, 66 * MS), AC_OK);
    CHECK_EQ_INT(fake_last_input(got, sizeof got), 21 + sizeof H265_IDR);

    /* And back to H.264. */
    mark = fake_count();
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    expect("create video/avc", expect("delete", mark));
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

static void test_configure_same_is_noop(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("create"), 1);
    /* A new size restarts the decoder. */
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1280, 720), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("create"), 2);
    CHECK_EQ_INT(fake_count_prefix("delete"), 1);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/*
 * A short input stall is waited out: the unit goes in, nothing is dropped. One lost P slice would break every
 * picture after it, the client sending one IDR per stream. Only past the budget (250 ms: 25 waits of 10 ms) is the
 * unit dropped, as a last resort, counted and logged as a warning.
 */
static void test_dequeue_timeout_drops_and_counts(void) {
    ac_mc_video *v = open_video(true);
    fake_set_input_wait(wait_on_clock);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    fake_input_timeouts(2);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("dequeue-input 10000 -> -1"), 2);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), 1);
    ac_video_stats s = stats();
    CHECK_EQ_INT(s.frames_in, 1);
    CHECK_EQ_INT(s.frames_dropped, 0);

    /* A stall that outlasts the budget: dropped after 25 waits, 250 ms on the clock. */
    fake_input_timeouts(1000);
    int64_t t = fake_clock(NULL);
    int mark = fake_count();
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 16 * MS), AC_ERR_TIMEOUT);
    CHECK_EQ_INT(fake_count_prefix("dequeue-input 10000 -> -1"), 2 + 25);
    CHECK_EQ_INT(fake_clock(NULL) - t, 250 * MS);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), 1);
    expect("log 5 aircast: video: no input buffer after 250000 us (25 tries", mark);
    s = stats();
    CHECK_EQ_INT(s.frames_in, 2);
    CHECK_EQ_INT(s.frames_dropped, 1);

    /* Without the clock moving, the number of waits bounds the stall all the same. */
    fake_set_input_wait(NULL);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 33 * MS), AC_ERR_TIMEOUT);
    CHECK_EQ_INT(fake_count_prefix("dequeue-input 10000 -> -1"), 2 + 50);

    /* The next unit goes through. */
    fake_input_timeouts(0);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 50 * MS), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), 2);
    s = stats();
    CHECK_EQ_INT(s.frames_in, 4);
    CHECK_EQ_INT(s.frames_dropped, 2);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/*
 * The device case: decoded frames released for a later time stay with the window, the decoder runs out of output
 * buffers, then of input buffers. The unit waits until the decoder takes it again, and is never dropped.
 */
static void test_backpressure_never_drops_units(void) {
    ac_mc_video *v = open_video(true);
    fake_backpressure(1, 1, clock_now);
    fake_set_input_wait(wait_on_clock);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    int64_t t0 = fake_clock(NULL);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1); /* anchors the timeline, shown at once */
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 40 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 40 * MS);
    CHECK_EQ_INT(fake_held_outputs(), 1); /* the only output buffer waits for its time */
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 50 * MS), AC_OK); /* fills the only input slot */
    /* No input slot until the held frame is shown, 40 ms from now: the unit waits for it. */
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 60 * MS), AC_OK);
    CHECK_EQ_INT(fake_clock(NULL) - t0, 40 * MS);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), 4);
    CHECK_EQ_INT(stats().frames_dropped, 0);
    /* The rest drains in order. */
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    advance(100 * MS);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(stats().frames_out, 4);
    CHECK_EQ_INT(stats().frames_dropped, 0);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

typedef struct stalled_submit {
    const ac_video_sink *sink;
    int result;
    int done;
} stalled_submit;

static void *stalled_submitter(void *arg) {
    stalled_submit *a = arg;
    a->result = a->sink->submit(a->sink->ctx, H264_P, sizeof H264_P, 100 * MS);
    __atomic_store_n(&a->done, 1, __ATOMIC_SEQ_CST);
    return NULL;
}

/* Waits (at most 5 s) until the call log holds count lines starting with prefix. */
static void wait_lines(const char *prefix, int count) {
    for (int tries = 0; tries < 5000 && fake_count_prefix(prefix) < count; tries++) {
        struct timespec ts = {0, 1000 * 1000};
        nanosleep(&ts, NULL);
    }
    CHECK(fake_count_prefix(prefix) >= count);
}

/*
 * A submit waiting for an input buffer hands the lock to a control call between two waits: a detach (the Surface is
 * going away) does not wait for the stall. The waiting unit then goes to the decoder where it now is, and a clear
 * during the wait ends it as not configured, without touching the deleted decoder.
 */
static void test_input_wait_hands_over_lock(void) {
    fake_reset();
    check_on_failure = fake_dump;
    ac_mc_options options = {sizeof options, fake_clock, NULL, true, 1000, 5000000};
    g_video = ac_mc_video_create(&options);
    g_sink = ac_mc_video_sink(g_video);
    fake_set_input_wait(wait_real_ms);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(g_video, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);

    fake_input_timeouts(1000000);
    stalled_submit a = {g_sink, 0, 0};
    pthread_t t;
    CHECK_EQ_INT(pthread_create(&t, NULL, stalled_submitter, &a), 0);
    wait_lines("dequeue-input 1000 -> -1", 3);
    ac_mc_video_set_window(g_video, NULL);
    CHECK_EQ_INT(__atomic_load_n(&a.done, __ATOMIC_SEQ_CST), 0); /* the detach did not wait for the stall */
    int moved = expect("set-surface 900", 0);
    fake_input_timeouts(0);
    pthread_join(t, NULL);
    CHECK_EQ_INT(a.result, AC_OK);
    expect("queue-input", moved); /* fed to the same decoder, now on the placeholder */
    CHECK_EQ_INT(stats().frames_dropped, 0);

    fake_input_timeouts(1000000);
    stalled_submit b = {g_sink, 0, 0};
    int before = fake_count_prefix("dequeue-input 1000 -> -1");
    CHECK_EQ_INT(pthread_create(&t, NULL, stalled_submitter, &b), 0);
    wait_lines("dequeue-input 1000 -> -1", before + 3);
    g_sink->stop_and_clear(g_sink->ctx, AC_STOP_MIRROR_STOPPED);
    pthread_join(t, NULL);
    CHECK_EQ_INT(b.result, AC_ERR_STATE);
    ac_mc_video_destroy(g_video);
    CHECK_EQ_INT(fake_window_refs(w), 0);
    fake_window_free(w);
}

/* Every 2 s the debug log carries one trace line with a counter per drop reason, to read a device run. */
static void test_trace_counts_drop_reasons(void) {
    ac_mc_video *v = open_video(true);
    ac_android_log_set_level(AC_LOG_DEBUG);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 0), AC_OK); /* waits for an IDR */
    fake_input_timeouts(25); /* the whole budget: dropped */
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 16 * MS), AC_ERR_TIMEOUT);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 33 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(fake_count_prefix("log 3 aircast: video: trace"), 0);
    advance(2000 * MS);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 50 * MS), AC_OK);
    /* The fake keeps the first 320 characters of a line: enough for the counters. */
    expect("log 3 aircast: video: trace in=4 queued=2 out=1"
           " drop[noconf=0 nodec=0 waitidr=1 timeout=1 big=0 invalid=0] rap=2",
           0);
    ac_android_log_set_level(AC_LOG_INFO);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/* UxPlay marks a unit it could not decrypt by setting its first byte to 1 (no start code): such a unit is
 * dropped, never fed to the decoder, where it would corrupt the picture. */
static void test_undecryptable_unit_dropped(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    uint8_t bad[sizeof H264_P];
    memcpy(bad, H264_P, sizeof bad);
    bad[0] = 1;
    CHECK_EQ_INT(submit(bad, sizeof bad, 16 * MS), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), 1);
    CHECK_EQ_INT(stats().frames_dropped, 1);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

static void test_input_timeout_option(void) {
    fake_reset();
    ac_mc_options options = {sizeof options, fake_clock, NULL, true, 2500, 10000};
    ac_mc_video *v = ac_mc_video_create(&options);
    const ac_video_sink *sink = ac_mc_video_sink(v);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(sink->configure(sink->ctx, AC_CODEC_H264, 640, 480), AC_OK);
    CHECK_EQ_INT(sink->submit(sink->ctx, H264_KEY, sizeof H264_KEY, 0), AC_OK);
    expect("dequeue-input 2500", 0);
    /* The budget bounds the stall: 10 ms in waits of 2.5 ms. */
    fake_input_timeouts(1000);
    CHECK_EQ_INT(sink->submit(sink->ctx, H264_P, sizeof H264_P, 16 * MS), AC_ERR_TIMEOUT);
    CHECK_EQ_INT(fake_count_prefix("dequeue-input 2500 -> -1"), 4);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

static void test_input_buffer_too_small(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    fake_input_buffer_size(8);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_ERR_NOMEM);
    /* The buffer goes back to the decoder empty, the unit is counted as dropped. */
    expect("queue-input 0 size=0", 0);
    CHECK_EQ_INT(stats().frames_dropped, 1);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

static void test_stats_for_nerd_strip(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    uint8_t unit[1000];
    memset(unit, 0x11, sizeof unit);
    memcpy(unit, H264_KEY, sizeof H264_KEY);
    /* 30 units of 1000 bytes in one second, each shown 2 ms after it was submitted. */
    for (int k = 0; k < 30; k++) {
        CHECK_EQ_INT(submit(unit, sizeof unit, (int64_t)k * 33 * MS), AC_OK);
        advance(2 * MS);
        CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
        advance(1000 * MS / 30 - 2 * MS);
    }
    advance(1000 * MS - 30 * (1000 * MS / 30));
    ac_video_stats s = stats();
    CHECK_EQ_INT(s.size, sizeof s);
    CHECK_EQ_INT(s.codec, AC_CODEC_H264);
    CHECK_EQ_INT(s.width, 1920);
    CHECK_EQ_INT(s.height, 1080);
    CHECK_EQ_INT(s.frames_in, 30);
    CHECK_EQ_INT(s.frames_out, 30);
    CHECK_EQ_INT(s.frames_dropped, 0);
    CHECK_EQ_INT(s.fps_x100, 3000);
    CHECK_EQ_INT(s.bitrate_kbps, 240);
    CHECK_EQ_INT(s.decode_latency_us, 2000);

    /* Within the next second the published rates stay; after it they cover the new window (no frames here). */
    advance(500 * MS);
    CHECK_EQ_INT(stats().fps_x100, 3000);
    advance(600 * MS);
    s = stats();
    CHECK_EQ_INT(s.fps_x100, 0);
    CHECK_EQ_INT(s.bitrate_kbps, 0);
    CHECK_EQ_INT(s.frames_out, 30);

    /* A caller with an older, shorter struct gets only what it knows. */
    unsigned char raw[sizeof(ac_video_stats) + 8];
    memset(raw, 0xEE, sizeof raw);
    ac_video_stats *small = (ac_video_stats *)(void *)raw;
    small->size = (uint32_t)offsetof(ac_video_stats, frames_in);
    g_sink->stats(g_sink->ctx, small);
    CHECK_EQ_INT(small->width, 1920);
    CHECK_EQ_INT(raw[offsetof(ac_video_stats, frames_in)], 0xEE);
    g_sink->stats(g_sink->ctx, NULL);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/* Sets the decoder's next output format, then has it read: the stats give the size of the picture shown. */
static ac_video_stats size_after_format(int32_t width, int32_t height, bool has_crop, int32_t left, int32_t top,
                                        int32_t right, int32_t bottom) {
    fake_output_format(width, height, has_crop, left, top, right, bottom);
    CHECK_EQ_INT(ac_mc_video_drain_once(g_video, 0), 0);
    return stats();
}

/*
 * The decoder's output format sets the size in the stats: its crop rectangle (inclusive) when it gives one inside
 * the coded picture, else its coded size. A decoder pads the coded size (498 x 1080 decodes as 512 x 1088): the
 * padding is no part of the picture, and the mirror's shape and the nerd strip must not count it.
 */
static void test_output_format_display_size(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 498, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    ac_video_stats s = stats();
    CHECK_EQ_INT(s.width, 498);
    CHECK_EQ_INT(s.height, 1080);

    s = size_after_format(512, 1088, true, 0, 0, 497, 1079);
    CHECK_EQ_INT(s.width, 498);
    CHECK_EQ_INT(s.height, 1080);
    CHECK(fake_find("output-format 512x1088", 0) >= 0);
    /* A crop that does not start at the corner. */
    s = size_after_format(1920, 1088, true, 0, 4, 1919, 1083);
    CHECK_EQ_INT(s.width, 1920);
    CHECK_EQ_INT(s.height, 1080);
    /* No crop: the coded size. */
    s = size_after_format(1280, 720, false, 0, 0, 0, 0);
    CHECK_EQ_INT(s.width, 1280);
    CHECK_EQ_INT(s.height, 720);
    /* A crop past the coded picture, upside down or negative is not trusted: the coded size stays. */
    s = size_after_format(640, 480, true, 0, 0, 640, 479);
    CHECK_EQ_INT(s.width, 640);
    CHECK_EQ_INT(s.height, 480);
    s = size_after_format(640, 480, true, 10, 0, 5, 479);
    CHECK_EQ_INT(s.width, 640);
    CHECK_EQ_INT(s.height, 480);
    s = size_after_format(640, 480, true, -1, -1, 100, 100);
    CHECK_EQ_INT(s.width, 640);
    CHECK_EQ_INT(s.height, 480);
    s = size_after_format(640, 480, true, 0, 0, 639, 480);
    CHECK_EQ_INT(s.width, 640);
    CHECK_EQ_INT(s.height, 480);
    /* A one pixel crop is a picture too. */
    s = size_after_format(640, 480, true, 7, 9, 7, 9);
    CHECK_EQ_INT(s.width, 1);
    CHECK_EQ_INT(s.height, 1);
    /* A format with no size keeps the last one. */
    s = size_after_format(0, 0, true, 0, 0, 10, 10);
    CHECK_EQ_INT(s.width, 1);
    CHECK_EQ_INT(s.height, 1);
    /* The picture decoded before the change still comes out. */
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

static void test_clear_with_no_window(void) {
    ac_mc_video *v = open_video(true);
    /* Nothing configured, no window. */
    g_sink->stop_and_clear(g_sink->ctx, AC_STOP_CONN_DESTROY);
    CHECK_EQ_INT(fake_count_prefix("win-"), 0);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_ERR_STATE);
    CHECK_EQ_INT(stats().frames_dropped, 1);
    /* Configured without a window: no decoder yet, and a clear only forgets the configuration. */
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("create"), 0);
    g_sink->flush(g_sink->ctx);
    g_sink->stop_and_clear(g_sink->ctx, AC_STOP_WATCHDOG);
    CHECK_EQ_INT(fake_count_prefix("win-"), 0);
    CHECK_EQ_INT(fake_count_prefix("delete"), 0);
    /* A window attached after the clear starts nothing. */
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(fake_count_prefix("create"), 0);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

static void test_clear_paints_black_without_decoder(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 21, 13);
    ac_mc_video_set_window(v, w);
    g_sink->stop_and_clear(g_sink->ctx, AC_STOP_ENGINE_STOPPED);
    CHECK_EQ_INT(fake_window_posts(w), 1);
    CHECK(fake_window_black(w));
    /* Twice in a row is fine. */
    g_sink->stop_and_clear(g_sink->ctx, AC_STOP_ENGINE_STOPPED);
    CHECK_EQ_INT(fake_window_posts(w), 2);
    CHECK_EQ_INT(fake_window_api(w), FAKE_API_NONE);
    CHECK_EQ_INT(fake_egl_live(), 0);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/*
 * Seen on a device: the clear at the end of a session left a producer connected to the window, so the decoder of the
 * next session could not connect to it (BufferQueue "already connected", configure -10000) and the screen stayed
 * black. The clear must leave the window free for the next decoder, for every stop reason.
 */
static void test_second_session_after_clear(void) {
    const int32_t reasons[] = {AC_STOP_MIRROR_STOPPED, AC_STOP_WATCHDOG, AC_STOP_ENGINE_STOPPED};
    for (size_t n = 0; n < sizeof reasons / sizeof reasons[0]; n++) {
        ac_mc_video *v = open_video(true);
        ANativeWindow *w = fake_window_new(1, 32, 18);
        ac_mc_video_set_window(v, w);
        CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
        CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
        CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
        g_sink->stop_and_clear(g_sink->ctx, reasons[n]);
        CHECK(fake_window_black(w));
        CHECK_EQ_INT(fake_window_api(w), FAKE_API_NONE);
        CHECK_EQ_INT(fake_egl_live(), 0);

        /* The next session, on the same window: its decoder connects and renders. */
        int from = fake_count();
        CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
        int i = expect("configure surface=1", from);
        CHECK_EQ_INT(fake_find("win-connect 1 media refused", from), -1);
        expect("start", i);
        CHECK(fake_window_connected(w));
        CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 40 * MS), AC_OK);
        CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);

        /* And a third one, after a second clear. */
        g_sink->stop_and_clear(g_sink->ctx, reasons[n]);
        CHECK_EQ_INT(fake_window_api(w), FAKE_API_NONE);
        CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1280, 720), AC_OK);
        CHECK(fake_window_connected(w));
        ac_mc_video_destroy(v);
        CHECK_EQ_INT(fake_window_api(w), FAKE_API_NONE);
        CHECK_EQ_INT(fake_window_refs(w), 0);
        fake_window_free(w);
    }
}

/*
 * Whichever EGL step fails, the clear logs it, frees what it made, and leaves the window free: the next session's
 * decoder still connects, even though the screen could not be painted black.
 */
static void test_clear_failure_leaves_window_free(void) {
    const char *calls[] = {"eglGetDisplay", "eglInitialize", "eglChooseConfig", "eglCreateContext",
                           "eglCreateWindowSurface", "eglMakeCurrent", "eglSwapBuffers"};
    for (size_t n = 0; n < sizeof calls / sizeof calls[0]; n++) {
        ac_mc_video *v = open_video(true);
        ANativeWindow *w = fake_window_new(1, 16, 9);
        ac_mc_video_set_window(v, w);
        CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
        fake_fail_egl(calls[n]);
        int from = fake_count();
        g_sink->stop_and_clear(g_sink->ctx, AC_STOP_MIRROR_STOPPED);
        char failed[64];
        snprintf(failed, sizeof failed, "%s failed", calls[n]);
        expect(failed, from);
        expect("log 5 aircast: video: ", from); /* a warning says why the window was not cleared */
        CHECK(!fake_window_black(w));
        CHECK_EQ_INT(fake_window_api(w), FAKE_API_NONE);
        CHECK_EQ_INT(fake_egl_live(), 0);
        CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
        CHECK(fake_window_connected(w));
        ac_mc_video_destroy(v);
        fake_window_free(w);
    }
}

/* A decoder that cannot connect to the window (another producer holds it) is reported as such, and nothing leaks. */
static void test_configure_refused_by_connected_window(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 16, 9);
    ac_mc_video_set_window(v, w);
    /* Something else (here a CPU lock) holds the window, as the old clear did. */
    ANativeWindow_Buffer buffer;
    CHECK_EQ_INT(ANativeWindow_lock(w, &buffer, NULL), 0);
    CHECK_EQ_INT(ANativeWindow_unlockAndPost(w), 0);
    CHECK_EQ_INT(fake_window_api(w), FAKE_API_CPU);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_ERR_IO);
    expect("win-connect 1 media refused cur=cpu", 0);
    expect("log 6 aircast: video: decoder video/avc cannot be configured on the window", 0);
    CHECK_EQ_INT(fake_count_prefix("start"), 0);
    CHECK_EQ_INT(fake_count_prefix("delete"), 1);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_ERR_STATE);
    ac_mc_video_destroy(v);
    CHECK_EQ_INT(fake_window_refs(w), 0);
    fake_window_free(w);
}

static void test_render_timeline(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    int64_t t0 = fake_clock(NULL);
    /* The first frame anchors the timeline and shows at once. */
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 5000 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0);
    /* A frame decoded early waits for its time on the timeline. */
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 5040 * MS), AC_OK);
    advance(10 * MS);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 40 * MS);
    /* A frame slightly late shows at once. */
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 5060 * MS), AC_OK);
    advance(80 * MS);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 90 * MS);
    /* A frame far behind re-anchors the timeline: the next one follows the new anchor. */
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 5080 * MS), AC_OK);
    advance(500 * MS);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    int64_t anchor = t0 + 590 * MS;
    CHECK_EQ_INT(last_release_ts(), anchor);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 5100 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), anchor + 20 * MS);
    /* A jump far ahead re-anchors too, instead of freezing the picture. */
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 99000 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), anchor);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/*
 * UxPlay calls video_flush whenever ANY connection closes (lib/raop.c conn_destroy): another device probing
 * GET /info, or a Mac's short pair-pin-start connection, while a mirror runs. The client sends one IDR per stream,
 * and some hardware decoders (modelled by fake_needs_reference) output nothing from P slices without references:
 * a flush must keep the decoder and its references, and only reset the render timeline.
 */
static void test_flush_keeps_decoder_and_references(void) {
    ac_mc_video *v = open_video(true);
    fake_needs_reference(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    int64_t t0 = fake_clock(NULL);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 5000 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 5016 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    int mark = fake_count();

    g_sink->flush(g_sink->ctx);
    /* Only P slices follow: each one still gives a picture, fed as it came (no parameter sets in front). */
    for (int k = 0; k < 3; k++) {
        CHECK_EQ_INT(submit(H264_P, sizeof H264_P, (5100 + 16 * k) * MS), AC_OK);
        uint8_t got[64];
        CHECK_EQ_INT(fake_last_input(got, sizeof got), sizeof H264_P);
        CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
        if (k == 0) {
            /* The render timeline starts again: the first unit after the flush shows at once. */
            CHECK_EQ_INT(last_release_ts(), t0);
        }
    }
    CHECK_EQ_INT(stats().frames_out, 5);
    CHECK_EQ_INT(fake_find("flush", mark), -1);
    CHECK_EQ_INT(fake_find("stop", mark), -1);
    CHECK_EQ_INT(fake_find("delete", mark), -1);
    CHECK_EQ_INT(fake_find("create", mark), -1);
    CHECK(fake_window_connected(w));
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

static void test_av_offset(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    int64_t t0 = fake_clock(NULL);
    /* Negative: the picture is delayed. */
    ac_mc_video_set_av_offset_ms(v, -200);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 200 * MS);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 20 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 220 * MS);
    /* Positive: the picture cannot be early, it stays on time. */
    ac_mc_video_set_av_offset_ms(v, 150);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 40 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 40 * MS);
    /* Clamped to -500. */
    ac_mc_video_set_av_offset_ms(v, -9000);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 60 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 560 * MS);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/*
 * The device trace showed frames released up to 230 ms ahead: an output buffer released for a later time stays
 * with the window, the decoder runs out of them and stalls its input. A frame planned more than 60 ms ahead of now
 * (beyond the A/V delay) re-anchors the timeline and shows at once.
 */
static void test_render_ahead_capped(void) {
    ac_mc_video *v = open_video(true);
    ac_android_log_set_level(AC_LOG_DEBUG);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    int64_t t0 = fake_clock(NULL);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0);
    /* 60 ms ahead: kept on the timeline. */
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 60 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 60 * MS);
    /* 200 ms ahead (the anchor frame came out late): re-anchored, shown now; the next frames follow it. */
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 200 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0);
    advance(16 * MS);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 216 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 16 * MS);
    /* The A/V delay is not counted as ahead: 200 ms of delay plus 50 ms stays, plus 100 ms re-anchors. */
    ac_mc_video_set_av_offset_ms(v, -200);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 266 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 266 * MS);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 316 * MS), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 216 * MS);
    advance(2000 * MS);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 2316 * MS), AC_OK);
    expect("log 3 aircast: video: trace in=7 queued=7 out=6 drop[noconf=0 nodec=0 waitidr=0 timeout=0 big=0 "
           "invalid=0] rap=1 inwait_max=0us stall=0 ahead_max=250ms late_max=0ms reanchor[late=0 early=2]",
           0);
    ac_android_log_set_level(AC_LOG_INFO);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/* Waits (at most 5 s) until the drain thread has released count frames and none is left. */
static void wait_rendered(int count) {
    for (int tries = 0; tries < 5000 && fake_count_prefix("release-at") < count; tries++) {
        struct timespec ts = {0, 1000 * 1000};
        nanosleep(&ts, NULL);
    }
    CHECK_EQ_INT(fake_count_prefix("release-at"), count);
    CHECK_EQ_INT(fake_pending_outputs(), 0);
}

static void test_drain_thread(void) {
    ac_mc_video *v = open_video(false);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    for (int k = 0; k < 10; k++) {
        CHECK_EQ_INT(submit(k == 0 ? H264_KEY : H264_P, k == 0 ? sizeof H264_KEY : sizeof H264_P,
                            (int64_t)k * 16 * MS),
                     AC_OK);
    }
    wait_rendered(10);
    /* A flush leaves the thread and the decoder running. */
    g_sink->flush(g_sink->ctx);
    CHECK_EQ_INT(submit(H264_IDR, sizeof H264_IDR, 200 * MS), AC_OK);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 216 * MS), AC_OK);
    wait_rendered(12);
    CHECK_EQ_INT(stats().frames_out, 12);
    g_sink->stop_and_clear(g_sink->ctx, AC_STOP_MIRROR_STOPPED);
    CHECK(fake_window_black(w));
    /* Switch codecs while the thread runs, then destroy with a live decoder. */
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H265, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H265_KEY, sizeof H265_KEY, 0), AC_OK);
    ac_mc_video_set_window(v, NULL);
    ac_mc_video_set_window(v, w);
    ac_mc_video_destroy(v);
    CHECK_EQ_INT(fake_window_refs(w), 0);
    fake_window_free(w);
}

typedef struct worker_args {
    const ac_video_sink *sink;
    int rounds;
} worker_args;

static void *submitter(void *arg) {
    worker_args *a = arg;
    for (int k = 0; k < a->rounds; k++) {
        a->sink->submit(a->sink->ctx, k % 8 == 0 ? H264_KEY : H264_P, k % 8 == 0 ? sizeof H264_KEY : sizeof H264_P,
                        (int64_t)k * 16 * MS);
    }
    return NULL;
}

/* Submit from one thread while another attaches, detaches, flushes and clears: no crash, no leak, no race. */
static void test_concurrent_window_changes(void) {
    ac_mc_video *v = open_video(false);
    ANativeWindow *w1 = fake_window_new(1, 8, 8);
    ANativeWindow *w2 = fake_window_new(2, 8, 8);
    ac_mc_video_set_window(v, w1);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    worker_args args = {g_sink, 2000};
    pthread_t t;
    CHECK_EQ_INT(pthread_create(&t, NULL, submitter, &args), 0);
    for (int k = 0; k < 60; k++) {
        switch (k % 5) {
        case 0:
            ac_mc_video_set_window(v, NULL);
            break;
        case 1:
            ac_mc_video_set_window(v, w2);
            break;
        case 2:
            g_sink->flush(g_sink->ctx);
            break;
        case 3:
            ac_mc_video_set_window(v, w1);
            break;
        default: {
            ac_video_stats s = stats();
            CHECK(s.frames_dropped <= s.frames_in);
            break;
        }
        }
    }
    pthread_join(t, NULL);
    ac_mc_video_destroy(v);
    CHECK_EQ_INT(fake_window_refs(w1), 0);
    CHECK_EQ_INT(fake_window_refs(w2), 0);
    fake_window_free(w1);
    fake_window_free(w2);
}

static void test_invalid_arguments(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, 0, 1920, 1080), AC_ERR_INVALID);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, 3, 1920, 1080), AC_ERR_INVALID);
    CHECK_EQ_INT(fake_count_prefix("create"), 0);
    /* An unknown size falls back to 1920x1080. */
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 0, 0), AC_OK);
    expect("format width=1920", 0);
    expect("format height=1080", 0);
    CHECK_EQ_INT(submit(NULL, 10, 0), AC_ERR_INVALID);
    CHECK_EQ_INT(submit(H264_KEY, 0, 0), AC_ERR_INVALID);
    CHECK(ac_mc_video_sink(NULL) == NULL);
    ac_mc_video_destroy(NULL);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

static void test_decoder_missing(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    fake_fail_create(true);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H265, 1920, 1080), AC_ERR_UNSUPPORTED);
    CHECK_EQ_INT(submit(H265_KEY, sizeof H265_KEY, 0), AC_ERR_STATE);
    CHECK_EQ_INT(stats().frames_dropped, 1);
    /* H.264 still works once a decoder exists. */
    fake_fail_create(false);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit(H264_KEY, sizeof H264_KEY, 0), AC_OK);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

static void test_default_options(void) {
    fake_reset();
    ac_mc_video *v = ac_mc_video_create(NULL);
    CHECK(v != NULL);
    const ac_video_sink *sink = ac_mc_video_sink(v);
    ac_video_stats s;
    memset(&s, 0, sizeof s);
    s.size = sizeof s;
    sink->stats(sink->ctx, &s);
    CHECK_EQ_INT(s.codec, 0);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 0);
    ac_mc_video_destroy(v);
}


/* ---- submit_timed: the sender's present time ------------------------------------------------------------- */

static int submit_timed(const uint8_t *unit, size_t len, int64_t pts_ns, int64_t present_ns, uint32_t flags) {
    ac_media_unit u = {sizeof u, unit, len, pts_ns, present_ns, flags};
    return g_sink->submit_timed(g_sink->ctx, &u);
}

/* The sink offers submit_timed; a bad unit is refused without touching the decoder. */
static void test_timed_invalid_units(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK(g_sink->submit_timed != NULL);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(g_sink->submit_timed(g_sink->ctx, NULL), AC_ERR_INVALID);
    ac_media_unit small = {sizeof small - 1, H264_KEY, sizeof H264_KEY, 0, 0, 0};
    CHECK_EQ_INT(g_sink->submit_timed(g_sink->ctx, &small), AC_ERR_INVALID);
    CHECK_EQ_INT(submit_timed(NULL, 4, 0, 0, 0), AC_ERR_INVALID);
    CHECK_EQ_INT(submit_timed(H264_KEY, 0, 0, 0, 0), AC_ERR_INVALID);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), 0);
    CHECK_EQ_INT(stats().frames_in, 0);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/*
 * A present time is honoured as given, also further ahead than the 60 ms cap of the timeline: the A/V offset is
 * already in it, so it is not added again. Counted as timed in the trace.
 */
static void test_timed_present_honoured(void) {
    ac_mc_video *v = open_video(true);
    ac_android_log_set_level(AC_LOG_DEBUG);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    int64_t t0 = fake_clock(NULL);
    ac_mc_video_set_av_offset_ms(v, -100);
    CHECK_EQ_INT(submit_timed(H264_KEY, sizeof H264_KEY, 5000 * MS, t0 + 200 * MS, AC_UNIT_KEYFRAME), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 200 * MS);
    advance(10 * MS);
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 5016 * MS, t0 + 216 * MS, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 216 * MS);
    /* The sender's clock sets the pace, not the stream's own time stamps. */
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 5020 * MS, t0 + 250 * MS, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 250 * MS);
    ac_video_stats s = stats();
    CHECK_EQ_INT(s.frames_out, 3);
    CHECK_EQ_INT(s.frames_dropped, 0);
    advance(2000 * MS);
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 5040 * MS, 0, 0), AC_OK);
    int i = expect("log 3 aircast: video: trace in=4 queued=4 out=3 drop[noconf=0 nodec=0 waitidr=0 timeout=0 big=0 "
                   "invalid=0] rap=1 inwait_max=0us stall=0 ahead_max=240ms late_max=0ms reanchor[late=0 early=0]",
                   0);
    CHECK(strstr(fake_line(i), " timed=3 late=0") != NULL);
    ac_android_log_set_level(AC_LOG_INFO);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/* A frame decoded after its present time is still shown, at once, and counted; it does not re-anchor anything. */
static void test_timed_late_shown_and_counted(void) {
    ac_mc_video *v = open_video(true);
    ac_android_log_set_level(AC_LOG_DEBUG);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    int64_t t0 = fake_clock(NULL);
    CHECK_EQ_INT(submit_timed(H264_KEY, sizeof H264_KEY, 0, t0 + 20 * MS, 0), AC_OK);
    advance(500 * MS); /* far later than the 100 ms that re-anchors the timeline */
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 500 * MS);
    /* The next frame keeps its own present time. */
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 16 * MS, t0 + 540 * MS, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 540 * MS);
    ac_video_stats s = stats();
    CHECK_EQ_INT(s.frames_in, 2);
    CHECK_EQ_INT(s.frames_out, 2);
    CHECK_EQ_INT(s.frames_dropped, 0);
    advance(2000 * MS);
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 33 * MS, 0, 0), AC_OK);
    int i = expect("log 3 aircast: video: trace in=3 queued=3 out=2", 0);
    CHECK(strstr(fake_line(i), "late_max=480ms reanchor[late=0 early=0]") != NULL);
    CHECK(strstr(fake_line(i), " timed=1 late=1") != NULL);
    ac_android_log_set_level(AC_LOG_INFO);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/* A present time absurdly far ahead (a broken clock mapping) is not trusted: the frame shows at once. */
static void test_timed_far_ahead_not_trusted(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    int64_t t0 = fake_clock(NULL);
    CHECK_EQ_INT(submit_timed(H264_KEY, sizeof H264_KEY, 0, t0 + 1000 * MS, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 1000 * MS); /* the bound itself is kept */
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 16 * MS, t0 + 1001 * MS, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/*
 * present_ns 0 behaves exactly like submit: the timeline anchored at the first frame, with the A/V delay. After
 * timed frames, a frame without a present time keeps their pace.
 */
static void test_timed_zero_falls_back_to_timeline(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    int64_t t0 = fake_clock(NULL);
    CHECK_EQ_INT(submit_timed(H264_KEY, sizeof H264_KEY, 5000 * MS, 0, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0);
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 5040 * MS, 0, 0), AC_OK);
    advance(10 * MS);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 40 * MS);
    ac_mc_video_set_av_offset_ms(v, -30);
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 5050 * MS, 0, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 80 * MS);
    advance(60 * MS);
    /* A timed frame, then frames without a present time: they follow it, the A/V delay counted once. */
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 5066 * MS, t0 + 120 * MS, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 120 * MS);
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 5082 * MS, 0, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 136 * MS);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/* AC_UNIT_DISCONTINUITY forgets the anchor: the unit after it starts the timeline again and shows at once. */
static void test_timed_discontinuity_resets_anchor(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    int64_t t0 = fake_clock(NULL);
    CHECK_EQ_INT(submit_timed(H264_KEY, sizeof H264_KEY, 5000 * MS, 0, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    /* Without the flag, a jump of 50 ms stays on the timeline. */
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 5050 * MS, 0, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 50 * MS);
    /* With it, the unit anchors the timeline anew. */
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 5100 * MS, 0, AC_UNIT_DISCONTINUITY), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0);
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 5120 * MS, 0, 0), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 20 * MS);
    CHECK_EQ_INT(stats().frames_dropped, 0);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/* AC_UNIT_KEYFRAME marks a random access picture the scan does not see: a fresh decoder takes it and what follows. */
static void test_timed_keyframe_flag_kept(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    /* Without the flag, a decoder with no parameter sets waits for a random access picture. */
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 0, 0, 0), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), 0);
    CHECK_EQ_INT(stats().frames_dropped, 1);
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 16 * MS, 0, AC_UNIT_KEYFRAME), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), 1);
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 33 * MS, 0, 0), AC_OK);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), 2);
    CHECK_EQ_INT(stats().frames_dropped, 1);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/* A flush resets the timeline, not the present times of the frames already in the decoder. */
static void test_timed_present_survives_flush(void) {
    ac_mc_video *v = open_video(true);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    int64_t t0 = fake_clock(NULL);
    CHECK_EQ_INT(submit_timed(H264_KEY, sizeof H264_KEY, 0, t0 + 150 * MS, 0), AC_OK);
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 16 * MS, t0 + 166 * MS, 0), AC_OK);
    g_sink->flush(g_sink->ctx);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 150 * MS);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 166 * MS);
    CHECK_EQ_INT(fake_find("flush", 0), -1);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/*
 * submit_timed takes the same input path as submit: frames held for their present time back the decoder up, and
 * the unit waits for an input slot instead of being dropped.
 */
static void test_timed_backpressure_never_drops_units(void) {
    ac_mc_video *v = open_video(true);
    fake_backpressure(1, 1, clock_now);
    fake_set_input_wait(wait_on_clock);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    int64_t t0 = fake_clock(NULL);
    CHECK_EQ_INT(submit_timed(H264_KEY, sizeof H264_KEY, 0, t0 + 150 * MS, AC_UNIT_KEYFRAME), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 150 * MS);
    CHECK_EQ_INT(fake_held_outputs(), 1);
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 16 * MS, t0 + 166 * MS, 0), AC_OK); /* the only input slot */
    /* No input slot until the held frame is shown, 150 ms from now: the unit waits for it. */
    CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, 33 * MS, t0 + 183 * MS, 0), AC_OK);
    CHECK_EQ_INT(fake_clock(NULL) - t0, 150 * MS);
    CHECK_EQ_INT(fake_count_prefix("queue-input"), 3);
    CHECK_EQ_INT(stats().frames_dropped, 0);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(last_release_ts(), t0 + 166 * MS);
    advance(100 * MS);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    CHECK_EQ_INT(stats().frames_out, 3);
    CHECK_EQ_INT(stats().frames_dropped, 0);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

/* Times a crafted sender may bring: both ends of int64, values next to them, and a few ordinary ones. */
static const int64_t k_hostile[] = {
    INT64_MIN, INT64_MIN + 1, INT64_MIN / 2, -1, 0, 1, 5000 * MS, INT64_MAX / 2, INT64_MAX - 1, INT64_MAX,
};
#define HOSTILE_COUNT (sizeof k_hostile / sizeof k_hostile[0])

/*
 * Stream times (pts) and present times at the ends of int64, timed and untimed, with and without an A/V delay:
 * no signed overflow (UBSan), every frame is shown, never before now and never further ahead than the trusted
 * bounds, and the trace line is still written.
 */
static void test_timed_hostile_times_shown_now(void) {
    ac_mc_video *v = open_video(true);
    ac_android_log_set_level(AC_LOG_DEBUG);
    ANativeWindow *w = fake_window_new(1, 8, 8);
    ac_mc_video_set_window(v, w);
    CHECK_EQ_INT(g_sink->configure(g_sink->ctx, AC_CODEC_H264, 1920, 1080), AC_OK);
    CHECK_EQ_INT(submit_timed(H264_KEY, sizeof H264_KEY, 0, 0, AC_UNIT_KEYFRAME), AC_OK);
    CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
    int shown = 1;
    for (int offset = 0; offset >= -AV_TEST_OFFSET_MS; offset -= AV_TEST_OFFSET_MS) {
        ac_mc_video_set_av_offset_ms(v, offset);
        int64_t delay = -(int64_t)offset * MS;
        for (size_t i = 0; i < HOSTILE_COUNT; i++) {
            for (size_t j = 0; j < HOSTILE_COUNT; j++) {
                advance(8 * MS);
                int64_t now = clock_now();
                /* The present time as given, then none (the timeline) after it. */
                CHECK_EQ_INT(submit_timed(H264_P, sizeof H264_P, k_hostile[i], k_hostile[j], 0), AC_OK);
                CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
                int64_t ts = last_release_ts();
                CHECK(ts >= now && ts <= now + 1000 * MS);
                CHECK_EQ_INT(submit(H264_P, sizeof H264_P, k_hostile[j]), AC_OK);
                CHECK_EQ_INT(ac_mc_video_drain_once(v, 0), 1);
                ts = last_release_ts();
                CHECK(ts >= now && ts <= now + delay + 60 * MS);
                shown += 2;
            }
        }
    }
    CHECK_EQ_INT(stats().frames_out, shown);
    CHECK_EQ_INT(stats().frames_dropped, 0);
    advance(2000 * MS);
    CHECK_EQ_INT(submit(H264_P, sizeof H264_P, 0), AC_OK);
    expect("log 3 aircast: video: trace", 0);
    ac_android_log_set_level(AC_LOG_INFO);
    ac_mc_video_destroy(v);
    fake_window_free(w);
}

static const test_case cases[] = {
    {"configure_submit_flush_clear_order", test_configure_submit_flush_clear_order},
    {"flush_keeps_decoder_and_references", test_flush_keeps_decoder_and_references},
    {"format_keys", test_format_keys},
    {"surface_detach_mid_stream", test_surface_detach_mid_stream},
    {"surface_detach_without_placeholder", test_surface_detach_without_placeholder},
    {"detach_without_decoder_needs_no_placeholder", test_detach_without_decoder_needs_no_placeholder},
    {"configure_while_detached", test_configure_while_detached},
    {"size_change_mid_stream", test_size_change_mid_stream},
    {"watchdog_clear_keeps_params", test_watchdog_clear_keeps_params},
    {"trace_counts_blind_and_offscreen", test_trace_counts_blind_and_offscreen},
    {"surface_replaced_mid_stream", test_surface_replaced_mid_stream},
    {"h264_to_h265_switch", test_h264_to_h265_switch},
    {"configure_same_is_noop", test_configure_same_is_noop},
    {"dequeue_timeout_drops_and_counts", test_dequeue_timeout_drops_and_counts},
    {"input_timeout_option", test_input_timeout_option},
    {"backpressure_never_drops_units", test_backpressure_never_drops_units},
    {"input_wait_hands_over_lock", test_input_wait_hands_over_lock},
    {"render_ahead_capped", test_render_ahead_capped},
    {"trace_counts_drop_reasons", test_trace_counts_drop_reasons},
    {"undecryptable_unit_dropped", test_undecryptable_unit_dropped},
    {"input_buffer_too_small", test_input_buffer_too_small},
    {"stats_for_nerd_strip", test_stats_for_nerd_strip},
    {"output_format_display_size", test_output_format_display_size},
    {"clear_with_no_window", test_clear_with_no_window},
    {"clear_paints_black_without_decoder", test_clear_paints_black_without_decoder},
    {"second_session_after_clear", test_second_session_after_clear},
    {"clear_failure_leaves_window_free", test_clear_failure_leaves_window_free},
    {"configure_refused_by_connected_window", test_configure_refused_by_connected_window},
    {"render_timeline", test_render_timeline},
    {"av_offset", test_av_offset},
    {"drain_thread", test_drain_thread},
    {"concurrent_window_changes", test_concurrent_window_changes},
    {"invalid_arguments", test_invalid_arguments},
    {"decoder_missing", test_decoder_missing},
    {"default_options", test_default_options},
    {"timed_invalid_units", test_timed_invalid_units},
    {"timed_present_honoured", test_timed_present_honoured},
    {"timed_late_shown_and_counted", test_timed_late_shown_and_counted},
    {"timed_far_ahead_not_trusted", test_timed_far_ahead_not_trusted},
    {"timed_zero_falls_back_to_timeline", test_timed_zero_falls_back_to_timeline},
    {"timed_discontinuity_resets_anchor", test_timed_discontinuity_resets_anchor},
    {"timed_keyframe_flag_kept", test_timed_keyframe_flag_kept},
    {"timed_present_survives_flush", test_timed_present_survives_flush},
    {"timed_backpressure_never_drops_units", test_timed_backpressure_never_drops_units},
    {"timed_hostile_times_shown_now", test_timed_hostile_times_shown_now},
};

CHECK_MAIN(cases)
