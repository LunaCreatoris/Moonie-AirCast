/*
 * The audio pipeline: decoder port use, timed queue, drift correction in the pull, gaps, underruns, flush, hard
 * resync, gain; and the A/V simulation on a virtual clock (fake PCM output with latency and +-100 ppm drift,
 * sender drift, network and NTP jitter, live offset steps, wall clock step) checked over 10 virtual minutes.
 *
 * The fake decoder turns a 4-byte packet (the sender's frame index n, big-endian) into PCM frames that carry
 * their own index (marker), so the output tells exactly which sender frame it plays and when.
 */
#include <math.h>
#include <pthread.h>
#include <stdlib.h>

#include "ac_audio_pipeline.h"
#include "ac_internal.h"
#include "check.h"

#define MS 1000000LL
#define S 1000000000LL
#define RATE 44100u
#define SPF 352u /* ALAC frames per packet */

/* ---- Markers -------------------------------------------------------------------------------------------- */

static void marker(int16_t *frame, uint32_t n) {
    frame[0] = (int16_t) (n & 0x7FFF);
    frame[1] = (int16_t) (0x4000 | ((n >> 15) & 0x3FFF));
}

/* The sender frame index a frame carries, or -1 for silence. */
static int64_t marker_of(const int16_t *frame) {
    if (!(frame[1] & 0x4000)) {
        return -1;
    }
    return (int64_t) (frame[0] & 0x7FFF) | ((int64_t) (frame[1] & 0x3FFF) << 15);
}

/* ---- Virtual time --------------------------------------------------------------------------------------- */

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

/* ---- Fake decoder (the ac_audio_decoder port) -------------------------------------------------------- */

typedef struct fake_decoder {
    int opened, closed, flushed;
    int32_t codec;
    uint8_t asc[32];
    size_t asc_len;
    uint32_t rate, channels;
    int fail_open;
    uint32_t frames_per_packet;
} fake_decoder;

static int fd_open(void *ctx, int32_t codec, const uint8_t *asc, size_t asc_len, uint32_t rate, uint32_t channels) {
    fake_decoder *d = ctx;
    if (d->fail_open) {
        return AC_ERR_UNSUPPORTED;
    }
    d->opened++;
    d->codec = codec;
    d->asc_len = asc_len < sizeof(d->asc) ? asc_len : sizeof(d->asc);
    memcpy(d->asc, asc, d->asc_len);
    d->rate = rate;
    d->channels = channels;
    return AC_OK;
}

static int fd_decode(void *ctx, const uint8_t *in, size_t len, int16_t *pcm, size_t cap, size_t *frames) {
    fake_decoder *d = ctx;
    if (len != 4) {
        return AC_ERR_INVALID;
    }
    uint32_t n = ((uint32_t) in[0] << 24) | ((uint32_t) in[1] << 16) | ((uint32_t) in[2] << 8) | in[3];
    size_t count = d->frames_per_packet;
    if (count > cap) {
        return AC_ERR_INVALID;
    }
    for (size_t i = 0; i < count; i++) {
        marker(pcm + 2 * i, n + (uint32_t) i);
    }
    *frames = count;
    return AC_OK;
}

static void fd_flush(void *ctx) {
    ((fake_decoder *) ctx)->flushed++;
}

static void fd_close(void *ctx) {
    ((fake_decoder *) ctx)->closed++;
}

static fake_decoder g_dec;
static ac_audio_decoder g_port;

static const ac_audio_decoder *decoder_port(void) {
    memset(&g_dec, 0, sizeof(g_dec));
    g_dec.frames_per_packet = SPF;
    g_port = (ac_audio_decoder){sizeof(ac_audio_decoder), &g_dec, fd_open, fd_decode, fd_flush, fd_close};
    return &g_port;
}

static void packet(uint8_t out[4], uint32_t n) {
    out[0] = (uint8_t) (n >> 24);
    out[1] = (uint8_t) (n >> 16);
    out[2] = (uint8_t) (n >> 8);
    out[3] = (uint8_t) n;
}

/* ---- Helpers for the unit cases -------------------------------------------------------------------- */

static ac_media_clock g_clock;

static ac_audio_pipeline *make(const ac_audio_decoder *decoder) {
    g_vt.mono = 100 * S;
    g_vt.real_offset = 1700000000LL * S;
    ac_media_clock_init(&g_clock, &k_vclock);
    ac_media_clock_start(&g_clock, 0);
    ac_audio_pipeline_params params = {AC_AUDIO_ALAC, RATE, 2, NULL, 0, decoder, &g_clock, &k_vclock};
    ac_audio_pipeline *p = ac_audio_pipeline_create(&params);
    CHECK(p != NULL);
    return p;
}

static void done(ac_audio_pipeline *p) {
    ac_audio_pipeline_destroy(p);
    ac_media_clock_destroy(&g_clock);
}

/* Queues frames [n, n + count) due at base (sender time = n / RATE). */
static void push_frames(ac_audio_pipeline *p, uint32_t n, uint32_t count, int64_t base, uint32_t flags) {
    int16_t *pcm = malloc((size_t) count * 2 * sizeof(int16_t));
    for (uint32_t i = 0; i < count; i++) {
        marker(pcm + 2 * i, n + i);
    }
    CHECK_INT(ac_audio_pipeline_push_pcm(p, pcm, count, (int64_t) n * S / RATE, base, flags), AC_OK);
    free(pcm);
}

static int16_t g_out[8192 * 2];

static uint32_t pull(ac_audio_pipeline *p, uint32_t frames, int64_t first_ns) {
    return ac_audio_pipeline_pull(p, g_out, frames, first_ns);
}

static int64_t frame_ns(int64_t frames) {
    return frames * S / RATE;
}

/* ---- Unit cases -------------------------------------------------------------------------------------- */

static void default_asc(void) {
    const uint8_t *asc = NULL;
    size_t len = 0;
    CHECK_INT(ac_audio_default_asc(AC_AUDIO_AAC_ELD, &asc, &len), AC_OK);
    CHECK_INT(len, 4);
    CHECK(memcmp(asc, "\xF8\xE8\x50\x00", 4) == 0);
    CHECK_INT(ac_audio_default_asc(AC_AUDIO_AAC_LC, &asc, &len), AC_OK);
    CHECK_INT(len, 2);
    CHECK(memcmp(asc, "\x12\x10", 2) == 0);
    CHECK_INT(ac_audio_default_asc(AC_AUDIO_ALAC, &asc, &len), AC_OK);
    CHECK_INT(len, 24);
    CHECK(memcmp(asc, "\x00\x00\x01\x60\x00\x10\x28\x0a\x0e\x02\x00\xff", 12) == 0);
    CHECK(memcmp(asc + 20, "\x00\x00\xac\x44", 4) == 0);
    CHECK_INT(ac_audio_default_asc(99, &asc, &len), AC_ERR_INVALID);
}

static void decoder_port_use(void) {
    ac_audio_pipeline *p = make(decoder_port());
    CHECK_INT(g_dec.opened, 1);
    CHECK_INT(g_dec.codec, AC_AUDIO_ALAC);
    CHECK_INT(g_dec.asc_len, 24);
    CHECK_INT(g_dec.rate, RATE);
    CHECK_INT(g_dec.channels, 2);
    uint8_t pkt[4];
    packet(pkt, 1000);
    CHECK_INT(ac_audio_pipeline_push_packet(p, pkt, 4, 0, 0), AC_OK);
    CHECK_INT(ac_audio_pipeline_frames_queued(p), SPF);
    /* A packet the decoder refuses is dropped and counted. */
    CHECK_INT(ac_audio_pipeline_push_packet(p, pkt, 3, 0, 0), AC_ERR_INVALID);
    CHECK_INT(ac_audio_pipeline_push_packet(p, NULL, 0, 0, 0), AC_ERR_INVALID);
    CHECK_INT(ac_audio_pipeline_decode_errors(p), 1);
    ac_audio_pipeline_flush(p);
    CHECK_INT(g_dec.flushed, 1);
    /* A stopped clock: no target time, dropped. */
    ac_media_clock_stop(&g_clock);
    CHECK_INT(ac_audio_pipeline_push_packet(p, pkt, 4, 0, 0), AC_ERR_STATE);
    ac_audio_stats st;
    memset(&st, 0, sizeof(st));
    st.size = sizeof(st);
    ac_audio_pipeline_stats(p, &st);
    CHECK_INT(st.packets_in, 4);
    CHECK_INT(st.packets_dropped, 3);
    CHECK_INT(st.codec, AC_AUDIO_ALAC);
    done(p);
    CHECK_INT(g_dec.closed, 1);

    /* Custom ASC passed through; a decoder that cannot open fails create; an incomplete port is refused. */
    ac_media_clock_init(&g_clock, &k_vclock);
    const ac_audio_decoder *port = decoder_port();
    ac_audio_pipeline_params params = {AC_AUDIO_AAC_ELD, RATE, 2, (const uint8_t *) "\x01\x02\x03", 3, port,
                                       &g_clock, &k_vclock};
    p = ac_audio_pipeline_create(&params);
    CHECK(p != NULL);
    CHECK_INT(g_dec.asc_len, 3);
    CHECK_INT(g_dec.codec, AC_AUDIO_AAC_ELD);
    ac_audio_pipeline_destroy(p);
    g_dec.fail_open = 1;
    CHECK(ac_audio_pipeline_create(&params) == NULL);
    g_dec.fail_open = 0;
    ac_audio_decoder half = g_port;
    half.size = (uint32_t) offsetof(ac_audio_decoder, flush);
    params.decoder = &half;
    CHECK(ac_audio_pipeline_create(&params) == NULL);
    half = g_port;
    half.decode = NULL;
    CHECK(ac_audio_pipeline_create(&params) == NULL);
    params.decoder = NULL;
    params.channels = 3;
    CHECK(ac_audio_pipeline_create(&params) == NULL);
    params.channels = 2;
    params.clock = NULL;
    CHECK(ac_audio_pipeline_create(&params) == NULL);
    CHECK(ac_audio_pipeline_create(NULL) == NULL);
    /* Without a decoder: push_pcm only. */
    params.clock = &g_clock;
    p = ac_audio_pipeline_create(&params);
    CHECK(p != NULL);
    CHECK_INT(ac_audio_pipeline_push_packet(p, (const uint8_t *) "abcd", 4, 0, 0), AC_ERR_UNSUPPORTED);
    ac_audio_pipeline_destroy(p);
    ac_audio_pipeline_destroy(NULL);
    ac_media_clock_destroy(&g_clock);
}

static void untimed_plays_in_order(void) {
    ac_audio_pipeline *p = make(NULL);
    push_frames(p, 0, 3000, 1, 0);
    uint32_t got = pull(p, 1000, 0);
    CHECK_INT(got, 1000);
    for (uint32_t i = 0; i < 1000; i++) {
        CHECK_INT(marker_of(g_out + 2 * i), i);
    }
    got = pull(p, 2500, 0);
    CHECK_INT(got, 2000);
    CHECK_INT(marker_of(g_out), 1000);
    CHECK_INT(marker_of(g_out + 2 * 1999), 2999);
    CHECK_INT(marker_of(g_out + 2 * 2000), -1);
    ac_audio_stats st = {.size = sizeof(st)};
    ac_audio_pipeline_stats(p, &st);
    CHECK_INT(st.underruns, 1);
    done(p);
}

static void early_waits_in_silence(void) {
    ac_audio_pipeline *p = make(NULL);
    int64_t t = g_vt.mono;
    /* Due 10 ms after the first output frame: 441 frames of silence, then frame 0. */
    push_frames(p, 0, 2000, t + 10 * MS, 0);
    uint32_t got = pull(p, 1024, t);
    CHECK_INT(got, 1024 - 441);
    CHECK_INT(marker_of(g_out + 2 * 440), -1);
    CHECK_INT(marker_of(g_out + 2 * 441), 0);
    CHECK_INT(marker_of(g_out + 2 * 1023), 1023 - 441);
    /* Far ahead: all silence. */
    ac_audio_pipeline_flush(p);
    push_frames(p, 5000, 2000, t + 5 * S, AC_MEDIA_DISCONTINUITY);
    CHECK_INT(pull(p, 1024, t), 0);
    CHECK_INT(ac_audio_pipeline_frames_queued(p), 2000);
    done(p);
}

static void late_is_skipped(void) {
    ac_audio_pipeline *p = make(NULL);
    int64_t t = g_vt.mono;
    /* Frame 0 was due 100 ms ago: 4410 frames skipped. */
    push_frames(p, 0, 10000, t - 100 * MS, 0);
    CHECK_INT(pull(p, 512, t), 512);
    CHECK_INT(marker_of(g_out), 4410);
    /* Next pull continues in order. */
    CHECK_INT(pull(p, 512, t + frame_ns(512)), 512);
    CHECK_INT(marker_of(g_out), 4922);
    done(p);
}

static void gap_becomes_silence(void) {
    ac_audio_pipeline *p = make(NULL);
    int64_t t = g_vt.mono;
    push_frames(p, 0, SPF, t, 0);
    /* Packet 1 lost: packet 2 follows with a 352-frame gap. */
    push_frames(p, 2 * SPF, SPF, t + frame_ns(2 * SPF), 0);
    CHECK_INT(pull(p, 3 * SPF, t), 3 * SPF);
    CHECK_INT(marker_of(g_out + 2 * (SPF - 1)), SPF - 1);
    CHECK_INT(marker_of(g_out + 2 * SPF), -1);
    CHECK_INT(marker_of(g_out + 2 * (2 * SPF - 1)), -1);
    CHECK_INT(marker_of(g_out + 2 * 2 * SPF), 2 * SPF);
    /* An overlap (a packet sent twice) is skipped. */
    push_frames(p, 3 * SPF, SPF, t + frame_ns(3 * SPF), 0);
    push_frames(p, 3 * SPF + 200, SPF, t + frame_ns(3 * SPF + 200), 0);
    CHECK_INT(pull(p, SPF + 200, t + frame_ns(3 * SPF)), SPF + 200);
    for (uint32_t i = 0; i < SPF + 200; i++) {
        CHECK_INT(marker_of(g_out + 2 * i), 3 * SPF + i);
    }
    /* A small jitter (below AC_AUDIO_GAP_MS) is ignored: frames butt together. */
    push_frames(p, 4 * SPF + 200 + 30, SPF, t + frame_ns(4 * SPF + 200 + 30), 0);
    CHECK_INT(pull(p, 100, t + frame_ns(4 * SPF + 200)), 100);
    CHECK_INT(marker_of(g_out), 4 * SPF + 200 + 30);
    done(p);
}

static void underrun_then_resync(void) {
    ac_audio_pipeline *p = make(NULL);
    int64_t t = g_vt.mono;
    push_frames(p, 0, 1000, t, 0);
    CHECK_INT(pull(p, 1024, t), 1000);
    ac_audio_stats st = {.size = sizeof(st)};
    ac_audio_pipeline_stats(p, &st);
    CHECK_INT(st.underruns, 1);
    /* Data comes back late: the part already due is skipped, the rest plays on time. */
    push_frames(p, 2000, 4000, t + frame_ns(2000), 0);
    CHECK_INT(pull(p, 1024, t + frame_ns(3000)), 1024);
    CHECK_INT(marker_of(g_out), 3000);
    /* An empty queue before the first sync is not an underrun. */
    ac_audio_pipeline_flush(p);
    CHECK_INT(pull(p, 1024, t + S), 0);
    ac_audio_pipeline_stats(p, &st);
    CHECK_INT(st.underruns, 1);
    done(p);
}

static void flush_forgets(void) {
    ac_audio_pipeline *p = make(NULL);
    int64_t t = g_vt.mono;
    push_frames(p, 0, 5000, t, 0);
    CHECK_INT(pull(p, 1000, t), 1000);
    ac_audio_pipeline_flush(p);
    CHECK_INT(ac_audio_pipeline_frames_queued(p), 4000);
    push_frames(p, 90000, 2000, t + frame_ns(1000), AC_MEDIA_DISCONTINUITY);
    CHECK_INT(pull(p, 1000, t + frame_ns(1000)), 1000);
    CHECK_INT(marker_of(g_out), 90000);
    CHECK_INT(ac_audio_pipeline_frames_queued(p), 1000);
    /* A flush with nothing new behind it, then the queue refills. */
    ac_audio_pipeline_flush(p);
    CHECK_INT(pull(p, 1000, t + frame_ns(2000)), 0);
    CHECK_INT(ac_audio_pipeline_frames_queued(p), 0);
    push_frames(p, 7, 500, t + frame_ns(3000), AC_MEDIA_DISCONTINUITY);
    CHECK_INT(pull(p, 500, t + frame_ns(3000)), 500);
    CHECK_INT(marker_of(g_out), 7);
    done(p);
}

static void hard_resync(void) {
    ac_audio_pipeline *p = make(NULL);
    int64_t t = g_vt.mono;
    push_frames(p, 0, 44100 * 2, t, 0);
    CHECK_INT(pull(p, 1024, t), 1024);
    /* The output suddenly reports a time 400 ms later (a route change): skip, not a slow correction. */
    CHECK_INT(pull(p, 1024, t + frame_ns(1024) + 400 * MS), 1024);
    CHECK_INT(marker_of(g_out), 1024 + 17640);
    ac_audio_stats st = {.size = sizeof(st)};
    ac_audio_pipeline_stats(p, &st);
    CHECK_INT(st.corrections, 1);
    done(p);
}

/* Errors of days, either way, neither overflow nor play anything. */
static void huge_error_no_overflow(void) {
    ac_audio_pipeline *p = make(NULL);
    push_frames(p, 0, 1000, 1, 0);
    CHECK_INT(pull(p, 256, 400LL * 3600 * S), 0);
    CHECK_INT(ac_audio_pipeline_frames_queued(p), 0);
    push_frames(p, 0, 1000, INT64_MAX / 2, AC_MEDIA_DISCONTINUITY);
    CHECK_INT(pull(p, 256, 400LL * 3600 * S), 0);
    CHECK_INT(ac_audio_pipeline_frames_queued(p), 1000);
    done(p);
}

static void drift_correction_bounds(void) {
    ac_audio_pipeline *p = make(NULL);
    int64_t t = g_vt.mono;
    push_frames(p, 0, 44100 * 4, t, 0);
    CHECK_INT(pull(p, 882, t), 882);
    /* 10 ms late: inside the dead band, nothing. */
    int64_t out_t = t + frame_ns(882) + 10 * MS;
    CHECK_INT(pull(p, 882, out_t), 882);
    CHECK_INT(marker_of(g_out), 882);
    CHECK_INT(marker_of(g_out + 2 * 881), 1763);
    ac_audio_stats st = {.size = sizeof(st)};
    ac_audio_pipeline_stats(p, &st);
    CHECK_INT(st.corrections, 0);
    CHECK(st.sync_error_us > 9900 && st.sync_error_us < 10100);
    /* 40 ms late: drop at most 10 % per block (88 of 882), until the error is below 5 ms. */
    int64_t next = 1764;
    out_t += frame_ns(882) + 30 * MS;
    int blocks = 0;
    for (;;) {
        CHECK_INT(pull(p, 882, out_t), 882);
        int64_t first = marker_of(g_out), last = marker_of(g_out + 2 * 881);
        CHECK_INT(first, next);
        CHECK(last - first + 1 - 882 <= 88);
        CHECK(last - first + 1 >= 882);
        next = last + 1;
        out_t += frame_ns(882);
        blocks++;
        ac_audio_pipeline_stats(p, &st);
        if (st.sync_error_us < 5000) {
            break;
        }
        CHECK(blocks < 20);
    }
    CHECK(blocks >= 18); /* 40 ms at 2 ms per 20 ms block, minus the dead band left: ~ 18 blocks */
    CHECK(st.corrections >= 17);
    /* Early by 20 ms: repeat (insert) at most 10 %. */
    out_t -= 20 * MS;
    uint64_t before = st.corrections;
    CHECK_INT(pull(p, 882, out_t), 882);
    int64_t first = marker_of(g_out);
    CHECK_INT(first, next);
    ac_audio_pipeline_stats(p, &st);
    CHECK_INT(st.corrections, before + 1);
    done(p);
}

/* A sine through a correction: no step bigger than the sine's own slope allows (no click). */
static void splice_has_no_click(void) {
    ac_audio_pipeline *p = make(NULL);
    int64_t t = g_vt.mono;
    const uint32_t total = 44100 * 2;
    int16_t *pcm = malloc((size_t) total * 2 * sizeof(int16_t));
    for (uint32_t i = 0; i < total; i++) {
        int16_t v = (int16_t) lrint(12000.0 * sin(2.0 * M_PI * 440.0 * i / RATE));
        pcm[2 * i] = v;
        pcm[2 * i + 1] = v;
    }
    CHECK_INT(ac_audio_pipeline_push_pcm(p, pcm, total, 0, t, 0), AC_OK);
    free(pcm);
    const double max_step = 12000.0 * 2.0 * M_PI * 440.0 / RATE; /* ~752 per frame */
    int64_t out_t = t;
    int prev = 0;
    bool have_prev = false;
    int worst = 0;
    for (int block = 0; block < 60; block++) {
        /* Late by 30 ms from block 5, early by 30 ms from block 30: both corrections run. */
        int64_t skew = block >= 30 ? -30 * MS : block >= 5 ? 30 * MS : 0;
        CHECK_INT(pull(p, 882, out_t + skew), 882);
        for (uint32_t i = 0; i < 882; i++) {
            if (have_prev) {
                int step = abs(g_out[2 * i] - prev);
                worst = step > worst ? step : worst;
            }
            prev = g_out[2 * i];
            have_prev = true;
        }
        out_t += frame_ns(882);
    }
    ac_audio_stats st = {.size = sizeof(st)};
    ac_audio_pipeline_stats(p, &st);
    fprintf(stderr, "worst step %d (sine slope %.0f), %llu corrections\n", worst, max_step,
            (unsigned long long) st.corrections);
    CHECK(st.corrections > 10);
    CHECK(worst <= (int) (max_step * 2.0));
    done(p);
}

static void queue_full(void) {
    ac_audio_pipeline *p = make(NULL);
    int16_t pcm[2 * 100];
    memset(pcm, 0, sizeof(pcm));
    for (unsigned i = 0; i < AC_AUDIO_QUEUE_CHUNKS; i++) {
        CHECK_INT(ac_audio_pipeline_push_pcm(p, pcm, 100, 0, 1, 0), AC_OK);
    }
    CHECK_INT(ac_audio_pipeline_push_pcm(p, pcm, 100, 0, 1, 0), AC_ERR_NOMEM);
    CHECK_INT(ac_audio_pipeline_push_pcm(p, pcm, 100, 0, 0, 0), AC_ERR_INVALID);
    CHECK_INT(ac_audio_pipeline_frames_queued(p), 100 * AC_AUDIO_QUEUE_CHUNKS);
    ac_audio_stats st = {.size = sizeof(st)};
    ac_audio_pipeline_stats(p, &st);
    CHECK_INT(st.packets_dropped, 2);
    /* A big decode is split into chunks. */
    ac_audio_pipeline_flush(p);
    pull(p, 16, 0);
    push_frames(p, 0, AC_AUDIO_CHUNK_FRAMES * 3 + 5, 1, 0);
    CHECK_INT(ac_audio_pipeline_frames_queued(p), AC_AUDIO_CHUNK_FRAMES * 3 + 5);
    CHECK_INT(pull(p, 4000, 0), AC_AUDIO_CHUNK_FRAMES * 3 + 5);
    CHECK_INT(marker_of(g_out + 2 * (AC_AUDIO_CHUNK_FRAMES * 3 + 4)), AC_AUDIO_CHUNK_FRAMES * 3 + 4);
    /* Bad pull arguments. */
    CHECK_INT(ac_audio_pipeline_pull(NULL, g_out, 10, 0), 0);
    CHECK_INT(ac_audio_pipeline_pull(p, NULL, 10, 0), 0);
    CHECK_INT(ac_audio_pipeline_pull(p, g_out, 0, 0), 0);
    done(p);
}

static void gain_in_pull_and_stats(void) {
    ac_audio_pipeline *p = make(NULL);
    int16_t pcm[2 * 2000];
    for (int i = 0; i < 4000; i++) {
        pcm[i] = 8000;
    }
    CHECK_INT(ac_audio_pipeline_push_pcm(p, pcm, 2000, 0, 1, 0), AC_OK);
    ac_gain *g = ac_audio_pipeline_gain(p);
    ac_gain_set(g, 0.5f);
    ac_gain_set_muted(g, true);
    CHECK_INT(pull(p, 2000, 0), 2000);
    CHECK(g_out[0] < 8000 && g_out[0] > 7900);
    CHECK_INT(g_out[2 * 1999], 0);
    ac_audio_stats st;
    memset(&st, 0x5A, sizeof(st));
    st.size = sizeof(st);
    ac_media_clock_set_offset_ms(&g_clock, -120);
    ac_audio_pipeline_stats(p, &st);
    CHECK_INT(st.volume_db_x100, -602);
    CHECK(st.muted);
    CHECK_INT(st.av_offset_ms, -120);
    CHECK_INT(st.sample_rate, RATE);
    CHECK_INT(st.channels, 2);
    ac_audio_pipeline_stats(p, NULL);
    /* Latency: first_ns - now. */
    push_frames(p, 0, 100, g_vt.mono, 0);
    pull(p, 64, g_vt.mono + 42 * MS);
    ac_audio_pipeline_stats(p, &st);
    CHECK_INT(st.latency_us, 42000);
    done(p);
}

/* Producer and consumer threads on the real clocks: the lock-free queue under ASan/UBSan. */
typedef struct thread_run {
    ac_audio_pipeline *p;
    atomic_bool stop;
} thread_run;

static void *producer(void *arg) {
    thread_run *r = arg;
    uint8_t pkt[4];
    uint32_t n = 0;
    const ac_ns_clock *sys = ac_ns_clock_system();
    int64_t start = sys->real_ns(sys->ctx);
    int i = 0;
    while (!atomic_load(&r->stop)) {
        packet(pkt, n);
        int64_t remote = (int64_t) n * S / RATE;
        ac_audio_pipeline_push_packet(r->p, pkt, 4, remote, start + remote);
        n += SPF;
        if (++i % 50 == 0) {
            ac_audio_pipeline_flush(r->p);
        }
        struct timespec ts = {0, 2000000};
        nanosleep(&ts, NULL);
    }
    return NULL;
}

static void threads_smoke(void) {
    ac_media_clock clock;
    ac_media_clock_init(&clock, NULL);
    ac_media_clock_start(&clock, AC_MEDIA_BUDGET_AUDIO_ONLY_MS);
    ac_audio_pipeline_params params = {AC_AUDIO_ALAC, RATE, 2, NULL, 0, decoder_port(), &clock, NULL};
    thread_run r;
    r.p = ac_audio_pipeline_create(&params);
    CHECK(r.p != NULL);
    atomic_init(&r.stop, false);
    pthread_t th;
    CHECK_INT(pthread_create(&th, NULL, producer, &r), 0);
    const ac_ns_clock *sys = ac_ns_clock_system();
    static int16_t buf[256 * 2];
    uint32_t real = 0;
    for (int i = 0; i < 300; i++) {
        real += ac_audio_pipeline_pull(r.p, buf, 256, i % 7 == 0 ? 0 : sys->mono_ns(sys->ctx) + 20 * MS);
        if (i == 100) {
            ac_media_clock_set_offset_ms(&clock, 300);
        }
        struct timespec ts = {0, 1000000};
        nanosleep(&ts, NULL);
    }
    atomic_store(&r.stop, true);
    pthread_join(th, NULL);
    ac_audio_stats st = {.size = sizeof(st)};
    ac_audio_pipeline_stats(r.p, &st);
    fprintf(stderr, "threads: %u real frames, %llu packets\n", real, (unsigned long long) st.packets_in);
    CHECK(st.packets_in > 0);
    ac_audio_pipeline_destroy(r.p);
    ac_media_clock_destroy(&clock);
}

/*
 * Flush against push, back to back, while the consumer pulls without pause: the pull must only read the chunks a
 * flush makes it drop once it is ordered after their push. Several flushes may land between two pulls, so the
 * flush target a pull reads can come from a later flush than the sequence number it saw. Under ThreadSanitizer
 * a missing acquire on that target is a data race on the dropped chunks.
 */
typedef struct flush_race {
    ac_audio_pipeline *p;
    atomic_bool done;
    uint32_t rounds;
} flush_race;

static void *flush_race_producer(void *arg) {
    flush_race *r = arg;
    int16_t pcm[64 * 2];
    for (uint32_t i = 0; i < 64; i++) {
        marker(pcm + 2 * i, i);
    }
    for (uint32_t i = 0; i < r->rounds; i++) {
        int64_t pts = (int64_t) i * 64 * S / RATE;
        /* The queue may be full when the consumer lags: that push is dropped, the flush still runs. */
        (void) ac_audio_pipeline_push_pcm(r->p, pcm, 64, pts, 100 * S + pts, i % 5 == 0 ? AC_MEDIA_DISCONTINUITY : 0);
        (void) ac_audio_pipeline_push_pcm(r->p, pcm, 64, pts + frame_ns(64), 100 * S + pts + frame_ns(64), 0);
        ac_audio_pipeline_flush(r->p);
    }
    atomic_store(&r->done, true);
    return NULL;
}

static void threads_flush_against_push(void) {
    ac_audio_pipeline *p = make(NULL);
    flush_race r = {.p = p, .rounds = 20000};
    atomic_init(&r.done, false);
    pthread_t th;
    CHECK_INT(pthread_create(&th, NULL, flush_race_producer, &r), 0);
    static int16_t buf[32 * 2];
    uint64_t pulls = 0;
    while (!atomic_load(&r.done)) {
        ac_audio_pipeline_pull(p, buf, 32, 0);
        pulls++;
    }
    pthread_join(th, NULL);
    /* Every chunk was flushed: once the last flush is taken, nothing is left and nothing plays. */
    CHECK_INT(pull(p, 256, 0), 0);
    CHECK_INT(ac_audio_pipeline_frames_queued(p), 0);
    fprintf(stderr, "flush race: %llu pulls\n", (unsigned long long) pulls);
    done(p);
}

/* ---- The A/V simulation ------------------------------------------------------------------------------- */

typedef struct sim_event {
    int64_t at_ns;       /* virtual time since the start */
    int kind;            /* 1 offset, 2 wall clock step, 3 flush and seek, 4 stall */
    int64_t value;
} sim_event;

typedef struct sim_params {
    int64_t duration_ns;
    double sender_ppm;
    double dac_ppm;
    int64_t out_latency_ns;
    uint32_t burst;
    int64_t net_jitter_ns;   /* 0..this added to each packet's delay */
    int64_t ntp_jitter_ns;   /* +-this on each local stamp */
    int64_t ts_jitter_ns;    /* +-this on the output's first_ns */
    uint32_t loss_per_10000; /* packets lost */
    int32_t budget_ms;
    const sim_event *events;
    size_t event_count;
    int64_t settle_ns;       /* how long after the start and each event the error is not checked */
} sim_params;

typedef struct sim_result {
    int64_t worst_av_ns;    /* |audio heard - video present - offset| */
    int64_t worst_truth_ns; /* |audio heard - ideal| */
    uint64_t measured;
    ac_audio_stats stats;
} sim_result;

static uint32_t g_rng;

static uint32_t rnd(void) {
    g_rng = g_rng * 1664525u + 1013904223u;
    return g_rng >> 8;
}

static int64_t jitter(int64_t amplitude) {
    if (amplitude == 0) {
        return 0;
    }
    return (int64_t) (rnd() % (uint32_t) (2 * amplitude / 1000 + 1)) * 1000 - amplitude;
}

static int64_t abs64(int64_t v) {
    return v < 0 ? -v : v;
}

static sim_result run_sim(const sim_params *sp) {
    sim_result res;
    memset(&res, 0, sizeof(res));
    g_rng = 0xA11CE;
    const int64_t t0 = 50 * S;
    g_vt.mono = t0;
    g_vt.real_offset = 1700000000LL * S;
    int64_t ntp_real_offset = g_vt.real_offset; /* the base UxPlay's local stamps use (follows a step later) */
    int64_t ntp_follow_at = -1;
    int64_t pending_real_step = 0;

    ac_media_clock clock;
    ac_media_clock_init(&clock, &k_vclock);
    ac_media_clock_start(&clock, sp->budget_ms);
    const int64_t budget = (int64_t) sp->budget_ms * MS;
    ac_audio_pipeline_params params = {AC_AUDIO_ALAC, RATE, 2, NULL, 0, decoder_port(), &clock, &k_vclock};
    ac_audio_pipeline *p = ac_audio_pipeline_create(&params);
    CHECK(p != NULL);

    const double sender_rate = 1.0 + sp->sender_ppm * 1e-6; /* sender seconds per true second */
    const double dac_rate = (double) RATE * (1.0 + sp->dac_ppm * 1e-6);
    const int64_t remote_epoch = 3000 * S;
    /* Sender frame n happens (is captured) at true mono time t_of(n). The sender's frame counter restarts at
     * seek_base after a seek. */
    int64_t seek_frames = 0;  /* sender frames skipped by seeks */
    int64_t seek_shift = 0;   /* true time shift of the timeline after seeks */
#define T_OF(n) (t0 + seek_shift + (int64_t) ((double) ((n) - seek_frames) * 1e9 / RATE / sender_rate))

    uint32_t next_frame = 0;
    int64_t last_arrival = 0;
    int64_t next_pull = t0;
    int64_t dac_frames = 0; /* frames pulled so far */
    int64_t dac_start = t0;
    int16_t *buf = malloc((size_t) sp->burst * 2 * sizeof(int16_t));
    size_t next_event = 0;
    int64_t settle_until = t0 + 2 * S;
    int64_t stall_until = 0;

    int64_t arrival = -1; /* of packet next_frame, drawn once */
    while (g_vt.mono < t0 + sp->duration_ns) {
        if (arrival < 0) {
            arrival = T_OF(next_frame) + 2 * MS + (int64_t) (rnd() % (uint32_t) (sp->net_jitter_ns / 1000 + 1)) * 1000;
            if (arrival < last_arrival) {
                arrival = last_arrival; /* the protocol's buffer delivers in order */
            }
        }
        if (arrival < stall_until) {
            arrival = stall_until;
        }
        int64_t event_at = next_event < sp->event_count ? t0 + sp->events[next_event].at_ns : INT64_MAX;
        int64_t follow_at = ntp_follow_at >= 0 ? ntp_follow_at : INT64_MAX;
        int64_t now = arrival < next_pull ? arrival : next_pull;
        now = event_at < now ? event_at : now;
        now = follow_at < now ? follow_at : now;
        g_vt.mono = now;

        if (now == follow_at) {
            ntp_real_offset += pending_real_step;
            pending_real_step = 0;
            ntp_follow_at = -1;
            continue;
        }
        if (now == event_at) {
            const sim_event *ev = &sp->events[next_event++];
            switch (ev->kind) {
            case 1:
                ac_media_clock_set_offset_ms(&clock, (int32_t) ev->value);
                break;
            case 2:
                g_vt.real_offset += ev->value;
                pending_real_step = ev->value;
                ntp_follow_at = now + 3 * S;
                break;
            case 3: {
                /* The sender seeks: flush, then the timeline jumps ahead by value ns of sender time. */
                ac_audio_pipeline_flush(p);
                int64_t jump = ev->value * RATE / S;
                int64_t at = (int64_t) next_frame;
                /* Frame at + jump is captured now (true time). */
                seek_frames = at + jump;
                seek_shift = now - t0;
                next_frame = (uint32_t) (at + jump);
                last_arrival = now;
                arrival = -1;
                break;
            }
            case 4:
                stall_until = now + ev->value;
                break;
            default:
                break;
            }
            settle_until = now + sp->settle_ns;
            continue;
        }
        if (now == arrival) {
            last_arrival = arrival;
            arrival = -1;
            uint32_t n = next_frame;
            next_frame += SPF;
            if (sp->loss_per_10000 && rnd() % 10000 < sp->loss_per_10000) {
                continue;
            }
            int64_t instant = T_OF(n);
            int64_t remote = remote_epoch + (int64_t) ((double) (instant - t0) * sender_rate);
            int64_t local = instant + ntp_real_offset + jitter(sp->ntp_jitter_ns);
            uint8_t pkt[4];
            packet(pkt, n);
            ac_audio_pipeline_push_packet(p, pkt, 4, remote, local);
            continue;
        }
        /* The output pulls a burst; its first frame is heard at heard_ns. */
        int64_t heard_ns = dac_start + (int64_t) ((double) dac_frames * 1e9 / dac_rate) + sp->out_latency_ns;
        int64_t first_ns = heard_ns + jitter(sp->ts_jitter_ns);
        ac_audio_pipeline_pull(p, buf, sp->burst, first_ns);
        dac_frames += sp->burst;
        next_pull = dac_start + (int64_t) ((double) dac_frames * 1e9 / dac_rate);
        int64_t n = marker_of(buf);
        if (n >= 0 && now >= settle_until) {
            int64_t instant = T_OF(n);
            int64_t remote = remote_epoch + (int64_t) ((double) (instant - t0) * sender_rate);
            int64_t local = instant + ntp_real_offset + jitter(sp->ntp_jitter_ns);
            int64_t video = ac_media_clock_present_ns(&clock, AC_MEDIA_VIDEO, remote, local, NULL);
            int64_t offset = (int64_t) ac_media_clock_offset_ms(&clock) * MS;
            int64_t av = heard_ns - video - offset;
            int64_t ideal = instant + budget + (offset > 0 ? offset : 0);
            int64_t truth = heard_ns - ideal;
            res.worst_av_ns = abs64(av) > res.worst_av_ns ? abs64(av) : res.worst_av_ns;
            res.worst_truth_ns = abs64(truth) > res.worst_truth_ns ? abs64(truth) : res.worst_truth_ns;
            res.measured++;
        }
    }
#undef T_OF
    res.stats.size = sizeof(res.stats);
    ac_audio_pipeline_stats(p, &res.stats);
    fprintf(stderr,
            "sim: %llu measures, worst A/V %lld us, worst vs ideal %lld us, %llu underruns, %llu corrections, "
            "%llu dropped\n",
            (unsigned long long) res.measured, (long long) res.worst_av_ns / 1000,
            (long long) res.worst_truth_ns / 1000, (unsigned long long) res.stats.underruns,
            (unsigned long long) res.stats.corrections, (unsigned long long) res.stats.packets_dropped);
    free(buf);
    ac_audio_pipeline_destroy(p);
    ac_media_clock_destroy(&clock);
    return res;
}

static sim_params base_params(void) {
    sim_params sp;
    memset(&sp, 0, sizeof(sp));
    sp.duration_ns = 600 * S;
    sp.out_latency_ns = 40 * MS;
    sp.burst = 192;
    sp.net_jitter_ns = 30 * MS;
    sp.ntp_jitter_ns = 2 * MS;
    sp.ts_jitter_ns = 500000;
    sp.budget_ms = AC_MEDIA_BUDGET_MIRROR_MS;
    sp.settle_ns = 2 * S;
    return sp;
}

static void sim_steady_10_minutes(void) {
    sim_params sp = base_params();
    sim_result r = run_sim(&sp);
    CHECK(r.measured > 100000);
    CHECK(r.worst_av_ns < 20 * MS);
    CHECK(r.worst_truth_ns < 20 * MS);
    CHECK_INT(r.stats.underruns, 0);
}

static void sim_drift_sender_fast_dac_slow(void) {
    sim_params sp = base_params();
    sp.sender_ppm = 100.0;
    sp.dac_ppm = -100.0;
    sim_result r = run_sim(&sp);
    CHECK(r.worst_av_ns < 20 * MS);
    CHECK(r.worst_truth_ns < 20 * MS);
    CHECK(r.stats.corrections > 0); /* 200 ppm over 10 minutes is 120 ms: corrected on the way */
    CHECK_INT(r.stats.underruns, 0);
}

static void sim_drift_sender_slow_dac_fast(void) {
    sim_params sp = base_params();
    sp.sender_ppm = -100.0;
    sp.dac_ppm = 100.0;
    sp.budget_ms = AC_MEDIA_BUDGET_AUDIO_ONLY_MS;
    sp.burst = 480;
    sim_result r = run_sim(&sp);
    CHECK(r.worst_av_ns < 20 * MS);
    CHECK(r.worst_truth_ns < 20 * MS);
    CHECK(r.stats.corrections > 0);
    CHECK_INT(r.stats.underruns, 0);
}

static void sim_offset_steps_live(void) {
    static const sim_event events[] = {
        {60 * S, 1, 500}, {120 * S, 1, -500}, {180 * S, 1, 0}, {240 * S, 1, 100},
        {300 * S, 1, -100}, {360 * S, 1, 500}, {420 * S, 1, 0}, {480 * S, 1, -500},
    };
    sim_params sp = base_params();
    sp.sender_ppm = 100.0;
    sp.dac_ppm = 100.0;
    sp.events = events;
    sp.event_count = sizeof(events) / sizeof(events[0]);
    sim_result r = run_sim(&sp);
    CHECK(r.worst_av_ns < 20 * MS);
    CHECK(r.worst_truth_ns < 20 * MS);
}

static void sim_wall_clock_step(void) {
    static const sim_event events[] = {{100 * S, 2, 3600 * S}, {300 * S, 2, -7 * S}};
    sim_params sp = base_params();
    sp.duration_ns = 400 * S;
    sp.events = events;
    sp.event_count = 2;
    sp.settle_ns = 0; /* the target must not move: checked right through each step (the start still settles) */
    sim_result r = run_sim(&sp);
    CHECK(r.worst_av_ns < 20 * MS);
    CHECK(r.worst_truth_ns < 20 * MS);
    CHECK_INT(r.stats.underruns, 0);
}

static void sim_gaps_and_loss(void) {
    sim_params sp = base_params();
    sp.duration_ns = 300 * S;
    sp.loss_per_10000 = 50; /* 0.5 % of packets lost */
    sp.sender_ppm = -100.0;
    sim_result r = run_sim(&sp);
    CHECK(r.worst_av_ns < 20 * MS);
    CHECK(r.worst_truth_ns < 20 * MS);
    CHECK_INT(r.stats.underruns, 0);
}

static void sim_stall_underrun_flush(void) {
    static const sim_event events[] = {
        {30 * S, 4, 1 * S},  /* the network stalls 1 s: underrun, then the late packets are skipped */
        {90 * S, 3, 20 * S}, /* the sender seeks 20 s ahead: flush */
        {150 * S, 4, 400 * MS},
    };
    sim_params sp = base_params();
    sp.duration_ns = 200 * S;
    sp.events = events;
    sp.event_count = 3;
    sim_result r = run_sim(&sp);
    CHECK(r.worst_av_ns < 20 * MS);
    CHECK(r.worst_truth_ns < 20 * MS);
    CHECK(r.stats.underruns >= 2);
}

/* ---- Crafted times ------------------------------------------------------------------------------------- */

/* Times a crafted sender (or a broken output timestamp) may bring: both ends of int64 and values next to them. */
static const int64_t k_hostile[] = {
    INT64_MIN, INT64_MIN + 1, INT64_MIN / 2, -1, 1, 77 * S, INT64_MAX / 2, INT64_MAX - 1, INT64_MAX,
};
#define HOSTILE_COUNT (sizeof(k_hostile) / sizeof(k_hostile[0]))

/* After hostile times, a flushed pipeline plays a normal late stream exactly as late_is_skipped does. */
static void check_recovers(ac_audio_pipeline *p) {
    ac_audio_pipeline_flush(p);
    int64_t t = g_vt.mono;
    push_frames(p, 0, 10000, t - 100 * MS, AC_MEDIA_DISCONTINUITY);
    CHECK_INT(pull(p, 512, t), 512);
    CHECK_INT(marker_of(g_out), 4410);
    CHECK_INT(pull(p, 512, t + frame_ns(512)), 512);
    CHECK_INT(marker_of(g_out), 4922);
    ac_audio_pipeline_flush(p);
}

/* Queues 3000 frames (three chunks: the per-chunk shift is added to both times) with these times. */
static void push_raw(ac_audio_pipeline *p, int64_t pts, int64_t base, uint32_t flags) {
    static int16_t pcm[3000 * 2];
    for (uint32_t i = 0; i < 3000; i++) {
        marker(pcm + 2 * i, i);
    }
    CHECK_INT(ac_audio_pipeline_push_pcm(p, pcm, 3000, pts, base, flags), AC_OK);
}

/*
 * push_pcm with pts and base at the ends of int64, then pulls timed at hostile and normal output times and
 * untimed: no signed overflow (UBSan), nothing plays more than asked, and the pipeline recovers.
 */
static void hostile_pcm_times(void) {
    ac_audio_pipeline *p = make(NULL);
    CHECK_INT(ac_audio_pipeline_push_pcm(p, g_out, 16, INT64_MAX, 0, 0), AC_ERR_INVALID);
    for (size_t i = 0; i < HOSTILE_COUNT; i++) {
        for (size_t j = 0; j < HOSTILE_COUNT; j++) {
            /* Two runs back to back without a discontinuity: the gap between them is hostile too. */
            push_raw(p, k_hostile[i], k_hostile[j], 0);
            push_raw(p, k_hostile[j], k_hostile[i], 0);
            for (size_t k = 0; k < HOSTILE_COUNT; k++) {
                CHECK(pull(p, 1024, k_hostile[k]) <= 1024);
            }
            CHECK(pull(p, 1024, g_vt.mono) <= 1024);
            CHECK(pull(p, 1024, 0) <= 1024);
            CHECK(pull(p, 4096, k_hostile[i]) <= 4096);
            check_recovers(p);
        }
    }
    done(p);
}

/* Untimed play across chunks whose sender times jump from one end of int64 to the other (gap and expect_pts). */
static void hostile_pts_gaps_untimed(void) {
    ac_audio_pipeline *p = make(NULL);
    for (size_t i = 0; i < HOSTILE_COUNT; i++) {
        for (size_t j = 0; j < HOSTILE_COUNT; j++) {
            push_raw(p, k_hostile[i], 1, 0);
            push_raw(p, k_hostile[j], 1, 0);
            uint32_t got = 0;
            for (int n = 0; n < 8; n++) {
                got += pull(p, 1024, 0);
            }
            CHECK(got <= 8 * 1024);
            check_recovers(p);
        }
    }
    done(p);
}

/* push_packet with crafted remote and local stamps: refused or queued, never an overflow; then normal play. */
static void hostile_packet_times(void) {
    ac_audio_pipeline *p = make(decoder_port());
    uint8_t pkt[4];
    packet(pkt, 1000);
    int64_t locals[HOSTILE_COUNT + 1];
    memcpy(locals, k_hostile, sizeof(k_hostile));
    locals[HOSTILE_COUNT] = 0; /* no NTP conversion yet */
    for (size_t i = 0; i < HOSTILE_COUNT; i++) {
        for (size_t j = 0; j < HOSTILE_COUNT + 1; j++) {
            g_vt.mono += 8 * MS;
            int rc = ac_audio_pipeline_push_packet(p, pkt, 4, k_hostile[i], locals[j]);
            CHECK(rc == AC_OK || rc == AC_ERR_STATE);
            CHECK(pull(p, 512, g_vt.mono) <= 512);
            CHECK(pull(p, 512, k_hostile[j % HOSTILE_COUNT]) <= 512);
        }
        check_recovers(p);
    }
    done(p);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"default_asc", default_asc},
        {"decoder_port_use", decoder_port_use},
        {"untimed_plays_in_order", untimed_plays_in_order},
        {"early_waits_in_silence", early_waits_in_silence},
        {"late_is_skipped", late_is_skipped},
        {"gap_becomes_silence", gap_becomes_silence},
        {"underrun_then_resync", underrun_then_resync},
        {"flush_forgets", flush_forgets},
        {"hard_resync", hard_resync},
        {"huge_error_no_overflow", huge_error_no_overflow},
        {"drift_correction_bounds", drift_correction_bounds},
        {"splice_has_no_click", splice_has_no_click},
        {"queue_full", queue_full},
        {"gain_in_pull_and_stats", gain_in_pull_and_stats},
        {"threads_smoke", threads_smoke},
        {"threads_flush_against_push", threads_flush_against_push},
        {"sim_steady_10_minutes", sim_steady_10_minutes},
        {"sim_drift_sender_fast_dac_slow", sim_drift_sender_fast_dac_slow},
        {"sim_drift_sender_slow_dac_fast", sim_drift_sender_slow_dac_fast},
        {"sim_offset_steps_live", sim_offset_steps_live},
        {"sim_wall_clock_step", sim_wall_clock_step},
        {"sim_gaps_and_loss", sim_gaps_and_loss},
        {"sim_stall_underrun_flush", sim_stall_underrun_flush},
        {"hostile_pcm_times", hostile_pcm_times},
        {"hostile_pts_gaps_untimed", hostile_pts_gaps_untimed},
        {"hostile_packet_times", hostile_packet_times},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
