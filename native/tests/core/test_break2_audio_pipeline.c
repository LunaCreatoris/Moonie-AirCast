/*
 * Moonie AirCast breaker, round 2: the audio pipeline against the decoder port as the Android AAC decoder
 * implements it (native/src/android/audio_aac_mediacodec.h: "*frames is always set, also on an error (PCM decoded
 * from earlier units may come out)"; AC_ERR_TIMEOUT when no input buffer came in time, the decoder itself being
 * fine). Each case states the expected behaviour; a failing case is a reproduction of a hole.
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

/* A decoder shaped like the MediaCodec one: each call returns the PCM of the previous unit (one unit of delay),
 * and the result code the script gives for this call. */
typedef struct script_decoder {
    int calls;
    int rc[8];
} script_decoder;

static int sd_open(void *ctx, int32_t codec, const uint8_t *asc, size_t asc_len, uint32_t rate, uint32_t ch) {
    (void) ctx;
    (void) codec;
    (void) asc;
    (void) asc_len;
    (void) rate;
    (void) ch;
    return AC_OK;
}

static int sd_decode(void *ctx, const uint8_t *in, size_t len, int16_t *pcm, size_t cap, size_t *frames) {
    script_decoder *d = ctx;
    (void) in;
    (void) len;
    int call = d->calls++;
    *frames = 0;
    if (call > 0 && cap >= ELD_FRAMES) {
        for (size_t i = 0; i < ELD_FRAMES * 2; i++) {
            pcm[i] = 1000;
        }
        *frames = ELD_FRAMES; /* the previous unit's PCM comes out now */
    }
    return call < 8 ? d->rc[call] : AC_OK;
}

static void sd_flush(void *ctx) {
    (void) ctx;
}

static void sd_close(void *ctx) {
    (void) ctx;
}

static script_decoder g_dec;
static ac_audio_decoder g_port;
static ac_media_clock g_clock;

static ac_audio_pipeline *make(void) {
    g_vt.mono = 100 * S;
    g_vt.real_offset = 1700000000LL * S;
    g_port = (ac_audio_decoder){sizeof(ac_audio_decoder), &g_dec, sd_open, sd_decode, sd_flush, sd_close};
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

static void push(ac_audio_pipeline *p, int index) {
    static const uint8_t unit[4] = {1, 2, 3, 4};
    int64_t remote = 5 * S + (int64_t) index * ELD_FRAMES * S / RATE;
    int64_t local = g_vt.mono + g_vt.real_offset; /* NTP conversion: the unit is "now" */
    ac_audio_pipeline_push_packet(p, unit, sizeof(unit), remote, local);
}

/*
 * Expected: PCM the decoder hands back with an error code is still queued: it is audio of earlier units that
 * decoded fine. Observed: ac_audio_pipeline_push_packet (ac_audio_pipeline.c, "rc != AC_OK" branch) drops it,
 * so every MediaCodec input stall also throws away a finished 480-frame block (an audible 11 ms hole).
 */
static void pcm_returned_with_a_timeout_is_queued(void) {
    memset(&g_dec, 0, sizeof(g_dec));
    g_dec.rc[0] = AC_OK;          /* unit 0 in, nothing out yet */
    g_dec.rc[1] = AC_ERR_TIMEOUT; /* unit 1 not taken (no input buffer), unit 0's PCM out */
    ac_audio_pipeline *p = make();
    push(p, 0);
    push(p, 1);
    CHECK_INT(ac_audio_pipeline_frames_queued(p), ELD_FRAMES);
    done(p);
}

/*
 * Expected: AC_ERR_TIMEOUT (the platform decoder had no free input buffer in time: one unit lost, the decoder
 * healthy) is not a decoder failure. Observed: it counts in decode_errors, which the engine reads as "the decoder
 * failed on this packet": AC_AUDIO_DECODER_MAX_ERRORS stalls in a row (about half a second of a busy MediaCodec
 * on a TV box) end the audio with AC_STOP_AUDIO_DECODER, and the stream is never tried again until a new format.
 */
static void a_timeout_is_not_a_decode_error(void) {
    memset(&g_dec, 0, sizeof(g_dec));
    for (int i = 0; i < 8; i++) {
        g_dec.rc[i] = AC_ERR_TIMEOUT;
    }
    ac_audio_pipeline *p = make();
    for (int i = 0; i < 8; i++) {
        push(p, i);
    }
    CHECK_INT(ac_audio_pipeline_decode_errors(p), 0);
    done(p);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"pcm_returned_with_a_timeout_is_queued", pcm_returned_with_a_timeout_is_queued},
        {"a_timeout_is_not_a_decode_error", a_timeout_is_not_a_decode_error},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
