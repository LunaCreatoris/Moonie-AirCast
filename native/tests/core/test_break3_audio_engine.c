/*
 * Moonie AirCast breaker, round 3: the engine's decoder failure run (ac_core_audio_packet in ac_engine.c) after
 * the round 2 rule "AC_ERR_TIMEOUT is not counted and does not reset a run of failures". The harness is a trimmed
 * copy of test_audio_engine.c's (fake AAC decoder and PCM output ports on the virtual clock of fakes.c). Each case
 * states the expected behaviour; a failing case is a reproduction of a hole.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>

#include "check.h"
#include "fakes.h"

static world g_w;
static ac_engine *g_e;

#define DEC_FRAMES 480

/* A fake AAC decoder whose result code the test sets; PCM only on AC_OK. */
typedef struct fake_decoder {
    pthread_mutex_t mu;
    int decode_rc;
    int decode_calls;
} fake_decoder;

static fake_decoder g_dec;

static int dec_open(void *ctx, int32_t codec, const uint8_t *asc, size_t len, uint32_t rate, uint32_t ch) {
    (void) ctx;
    (void) codec;
    (void) asc;
    (void) len;
    (void) rate;
    (void) ch;
    return AC_OK;
}

static int dec_decode(void *ctx, const uint8_t *in, size_t len, int16_t *pcm, size_t cap, size_t *frames) {
    fake_decoder *d = ctx;
    (void) in;
    (void) len;
    pthread_mutex_lock(&d->mu);
    d->decode_calls++;
    int rc = d->decode_rc;
    pthread_mutex_unlock(&d->mu);
    *frames = 0;
    if (rc != AC_OK) {
        return rc;
    }
    CHECK(cap >= DEC_FRAMES);
    for (size_t i = 0; i < DEC_FRAMES * 2; i++) {
        pcm[i] = 1000;
    }
    *frames = DEC_FRAMES;
    return AC_OK;
}

static void dec_flush(void *ctx) {
    (void) ctx;
}

static void dec_close(void *ctx) {
    (void) ctx;
}

static void dec_set_rc(int rc) {
    pthread_mutex_lock(&g_dec.mu);
    g_dec.decode_rc = rc;
    pthread_mutex_unlock(&g_dec.mu);
}

/* A fake PCM output that is never pulled (manual mode). */
static int pcm_open(void *ctx, uint32_t rate, uint32_t ch, ac_pcm_pull_fn pull, void *pull_ctx) {
    (void) ctx;
    (void) rate;
    (void) ch;
    (void) pull;
    (void) pull_ctx;
    return AC_OK;
}

static int pcm_start(void *ctx) {
    (void) ctx;
    return AC_OK;
}

static void pcm_stop(void *ctx) {
    (void) ctx;
}

static void pcm_close(void *ctx) {
    (void) ctx;
}

static void pcm_stats(void *ctx, ac_pcm_stats *out) {
    (void) ctx;
    out->frame_position = -1;
}

static ac_audio_decoder g_dec_port;
static ac_pcm_output g_pcm_port;

static void make(void) {
    world_init(&g_w);
    memset(&g_dec, 0, sizeof(g_dec));
    pthread_mutex_init(&g_dec.mu, NULL);
    g_dec_port = (ac_audio_decoder){sizeof(ac_audio_decoder), &g_dec, dec_open, dec_decode, dec_flush, dec_close};
    g_pcm_port = (ac_pcm_output){sizeof(ac_pcm_output), NULL, pcm_open, pcm_start, pcm_stop, pcm_close, pcm_stats};
    g_w.ports.audio_decoder = &g_dec_port;
    g_w.ports.pcm = &g_pcm_port;
    g_e = world_engine(&g_w, true);
    CHECK_INT(ac_start(g_e), AC_OK);
}

static void done(void) {
    world_done(&g_w, g_e);
}

static unsigned char g_unit[64] = {0x8d, 0x01, 0x02, 0x03};

/* One AAC-ELD unit through audio_process, stamped now (the sender's clock 5 s ahead of the monotonic one). */
static void packet(void) {
    audio_decode_struct d;
    memset(&d, 0, sizeof(d));
    d.data = g_unit;
    d.data_len = 16;
    d.ct = 8;
    int64_t mono = g_w.ns_clock.mono_ns(g_w.ns_clock.ctx);
    d.ntp_time_remote = (uint64_t) (mono + 5000000000LL);
    d.ntp_time_local = (uint64_t) g_w.ns_clock.real_ns(g_w.ns_clock.ctx);
    g_w.cb.audio_process(g_w.cb.cls, NULL, &d);
}

/* Mirroring with AAC-ELD audio playing. */
static void mirror_with_audio(void) {
    world_stream(&g_w, g_e);
    unsigned char ct = 8;
    unsigned short spf = 480;
    bool screen = true, media = true;
    uint64_t fmt = 0;
    g_w.cb.audio_get_format(g_w.cb.cls, &ct, &spf, &screen, &media, &fmt);
    packet();
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 1);
}

/*
 * Expected: a decoder that never takes input again (every call AC_ERR_TIMEOUT, no PCM ever out: a wedged
 * MediaCodec) ends the audio at some point, as AC_AUDIO_DECODER_MAX_ERRORS real failures do, so the platform shows
 * the stream as stopped and a new format may try again. Observed: since round 2 a timeout neither counts nor resets
 * the run, so nothing ever counts: after 40 times AC_AUDIO_DECODER_MAX_ERRORS packets (2000 units, some 22 s of
 * AAC-ELD) of pure timeouts the session still plays silence, with no AUDIO_STOPPED and no recovery, for as long
 * as the sender sends. The bound chosen here is generous on purpose: round 2's
 * decoder_timeouts_do_not_stop_the_session pins that 2 x MAX timeouts (a busy decoder) do not stop it.
 */
static void wedged_decoder_ends_the_audio(void) {
    make();
    mirror_with_audio();
    dec_set_rc(AC_ERR_TIMEOUT);
    for (uint32_t i = 0; i < 40 * AC_AUDIO_DECODER_MAX_ERRORS; i++) {
        packet();
    }
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 1);
    done();
}

/*
 * Pin (passes): alternating timeouts and real failures, each real failure counts once and the timeouts between
 * them change nothing, so MAX real failures stop the audio exactly once, whatever the timeouts in between.
 */
static void alternating_runs_stop_once(void) {
    make();
    mirror_with_audio();
    for (uint32_t i = 0; i < AC_AUDIO_DECODER_MAX_ERRORS; i++) {
        dec_set_rc(AC_ERR_INVALID);
        packet();
        for (uint32_t k = 0; k < i % 5; k++) {
            dec_set_rc(AC_ERR_TIMEOUT);
            packet();
        }
    }
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 1);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_AUDIO_STOPPED)->i0, AC_STOP_AUDIO_DECODER);
    done();
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"wedged_decoder_ends_the_audio", wedged_decoder_ends_the_audio},
        {"alternating_runs_stop_once", alternating_runs_stop_once},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
