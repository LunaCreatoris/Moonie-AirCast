/*
 * Moonie AirCast breaker, round 3: ac_audio_pipeline_push_packet after the round 2 fix (PCM returned with a
 * decoder error is queued, AC_ERR_TIMEOUT is no decode error). The decoder port is shaped like the MediaCodec one:
 * *frames is always set, also on an error. Each case states the expected behaviour; a failing case is a
 * reproduction of a hole.
 */
#include <string.h>

#include "ac_audio_pipeline.h"
#include "ac_internal.h"
#include "check.h"

#define S 1000000000LL
#define RATE 44100u
#define ELD_FRAMES 480u

typedef struct vtime {
    int64_t mono;
    int64_t real_offset;
} vtime;

static int64_t v_mono(void *ctx) {
    return ((vtime *) ctx)->mono;
}

static int64_t v_real(void *ctx) {
    vtime *v = ctx;
    return v->mono + v->real_offset;
}

static vtime g_vt;
static const ac_ns_clock k_vclock = {&g_vt, v_mono, v_real};

/* A decoder that returns frames PCM frames and the result code rc on every call. */
typedef struct fixed_decoder {
    size_t frames;
    int rc;
} fixed_decoder;

static int fd_open(void *ctx, int32_t codec, const uint8_t *asc, size_t asc_len, uint32_t rate, uint32_t ch) {
    (void) ctx;
    (void) codec;
    (void) asc;
    (void) asc_len;
    (void) rate;
    (void) ch;
    return AC_OK;
}

static int fd_decode(void *ctx, const uint8_t *in, size_t len, int16_t *pcm, size_t cap, size_t *frames) {
    fixed_decoder *d = ctx;
    (void) in;
    (void) len;
    size_t n = d->frames <= cap ? d->frames : cap;
    for (size_t i = 0; i < n * 2; i++) {
        pcm[i] = 1000;
    }
    *frames = d->frames;
    return d->rc;
}

static void fd_flush(void *ctx) {
    (void) ctx;
}

static void fd_close(void *ctx) {
    (void) ctx;
}

static fixed_decoder g_dec;
static ac_audio_decoder g_port;
static ac_media_clock g_clock;

static ac_audio_pipeline *make(void) {
    g_vt.mono = 100 * S;
    g_vt.real_offset = 1700000000LL * S;
    g_port = (ac_audio_decoder){sizeof(ac_audio_decoder), &g_dec, fd_open, fd_decode, fd_flush, fd_close};
    ac_media_clock_init(&g_clock, &k_vclock);
    ac_media_clock_start(&g_clock, 0);
    ac_audio_pipeline_params params = {AC_AUDIO_AAC_ELD, RATE, 2, NULL, 0, &g_port, &g_clock, &k_vclock};
    ac_audio_pipeline *p = ac_audio_pipeline_create(&params);
    CHECK(p != NULL);
    return p;
}

static void done(ac_audio_pipeline *p) {
    ac_audio_pipeline_destroy(p);
    ac_media_clock_destroy(&g_clock);
}

static int push(ac_audio_pipeline *p, int index) {
    static const uint8_t unit[4] = {1, 2, 3, 4};
    int64_t remote = 5 * S + (int64_t) index * ELD_FRAMES * S / RATE;
    int64_t local = g_vt.mono + g_vt.real_offset;
    return ac_audio_pipeline_push_packet(p, unit, sizeof(unit), remote, local);
}

static ac_audio_stats stats(ac_audio_pipeline *p) {
    ac_audio_stats s;
    memset(&s, 0, sizeof(s));
    s.size = sizeof(s);
    ac_audio_pipeline_stats(p, &s);
    return s;
}

/*
 * Expected (ac_audio_pipeline.h): "Every packet not queued counts in packets_dropped": one packet, one drop at
 * most, so packets_dropped never passes packets_in. Observed: a decoder error that comes with PCM while the queue
 * is full counts the packet twice: once in ac_audio_pipeline_push_pcm (queue full) and once more in the
 * "rc != AC_OK" branch of push_packet. Low severity (the stats shown to the user read more drops than packets).
 */
static void error_with_pcm_on_a_full_queue_counts_one_drop(void) {
    g_dec.frames = ELD_FRAMES;
    g_dec.rc = AC_OK;
    ac_audio_pipeline *p = make();
    int i = 0;
    while (push(p, i) == AC_OK) { /* fills the queue: one 480-frame chunk per packet */
        i++;
        CHECK(i <= (int) AC_AUDIO_QUEUE_CHUNKS);
    }
    ac_audio_stats before = stats(p);
    g_dec.rc = AC_ERR_INVALID;
    push(p, i + 1);
    ac_audio_stats after = stats(p);
    CHECK_INT(after.packets_in - before.packets_in, 1);
    CHECK_INT(after.packets_dropped - before.packets_dropped, 1);
    CHECK(after.packets_dropped <= after.packets_in);
    done(p);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"error_with_pcm_on_a_full_queue_counts_one_drop", error_with_pcm_on_a_full_queue_counts_one_drop},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
