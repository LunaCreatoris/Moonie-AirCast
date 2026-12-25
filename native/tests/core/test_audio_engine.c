/*
 * The audio session in the engine: the UxPlay audio callbacks through the adapter, the decoder choice
 * (ALAC in the core, AAC through the platform's port), the PCM output, the media clock and the timed video, the
 * events, the pull functions, the audio watchdog per mode, and every way a session ends clearing it exactly once.
 * Fakes for the decoder and PCM output ports; the virtual clock of fakes.c.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <time.h>

#include "ac_volume.h"
#include "alac_encoder.h"
#include "check.h"
#include "fakes.h"

static world g_w;
static ac_engine *g_e;

/* ---- Fake decoder port (AAC) ---------------------------------------------------------------------------- */

#define DEC_FRAMES 480 /* one AAC-ELD unit */
#define DEC_SAMPLE 1000

typedef struct fake_decoder {
    pthread_mutex_t mu;
    int open_calls;
    int open_rc;
    int32_t open_codec;
    size_t open_asc_len;
    uint32_t open_rate, open_channels;
    int decode_calls;
    int decode_rc; /* what decode returns */
    bool pcm_on_error; /* an error comes with PCM of earlier units, as MediaCodec may give */
    int flush_calls;
    int close_calls;
} fake_decoder;

static fake_decoder g_dec;

static int dec_open(void *ctx, int32_t codec, const uint8_t *asc, size_t len, uint32_t rate, uint32_t ch) {
    fake_decoder *d = ctx;
    (void) asc;
    pthread_mutex_lock(&d->mu);
    d->open_calls++;
    d->open_codec = codec;
    d->open_asc_len = len;
    d->open_rate = rate;
    d->open_channels = ch;
    int rc = d->open_rc;
    pthread_mutex_unlock(&d->mu);
    return rc;
}

static int dec_decode(void *ctx, const uint8_t *in, size_t len, int16_t *pcm, size_t cap, size_t *frames) {
    fake_decoder *d = ctx;
    (void) in;
    (void) len;
    pthread_mutex_lock(&d->mu);
    d->decode_calls++;
    int rc = d->decode_rc;
    bool pcm_on_error = d->pcm_on_error;
    pthread_mutex_unlock(&d->mu);
    *frames = 0;
    if (rc != AC_OK && !pcm_on_error) {
        return rc;
    }
    CHECK(cap >= DEC_FRAMES);
    for (size_t i = 0; i < DEC_FRAMES * 2; i++) {
        pcm[i] = DEC_SAMPLE;
    }
    *frames = DEC_FRAMES;
    return rc;
}

static void dec_flush(void *ctx) {
    fake_decoder *d = ctx;
    pthread_mutex_lock(&d->mu);
    d->flush_calls++;
    pthread_mutex_unlock(&d->mu);
}

static void dec_close(void *ctx) {
    fake_decoder *d = ctx;
    pthread_mutex_lock(&d->mu);
    d->close_calls++;
    pthread_mutex_unlock(&d->mu);
}

static void dec_set_rc(int rc) {
    pthread_mutex_lock(&g_dec.mu);
    g_dec.decode_rc = rc;
    pthread_mutex_unlock(&g_dec.mu);
}

/* ---- Fake PCM output port ------------------------------------------------------------------------------- */

typedef struct fake_pcm {
    pthread_mutex_t mu;
    int open_calls, open_rc;
    int start_calls, start_rc;
    int stop_calls, close_calls;
    uint32_t rate, channels;
    ac_pcm_pull_fn pull;
    void *pull_ctx;
    bool started;
    /* Threaded mode: a pull thread runs from start to stop, as a real-time output callback does. */
    bool threaded;
    pthread_t thread;
    atomic_bool quit;
    atomic_ullong pulled_real;
} fake_pcm;

static fake_pcm g_pcm;

static void *pcm_thread(void *arg) {
    fake_pcm *o = arg;
    int16_t buf[256 * 2];
    while (!atomic_load(&o->quit)) {
        uint32_t real = o->pull(o->pull_ctx, buf, 256, 0);
        atomic_fetch_add(&o->pulled_real, real);
        struct timespec ts = {0, 200000};
        nanosleep(&ts, NULL);
    }
    return NULL;
}

static int pcm_open(void *ctx, uint32_t rate, uint32_t ch, ac_pcm_pull_fn pull, void *pull_ctx) {
    fake_pcm *o = ctx;
    pthread_mutex_lock(&o->mu);
    o->open_calls++;
    int rc = o->open_rc;
    if (rc == AC_OK) {
        o->rate = rate;
        o->channels = ch;
        o->pull = pull;
        o->pull_ctx = pull_ctx;
    }
    pthread_mutex_unlock(&o->mu);
    return rc;
}

static int pcm_start(void *ctx) {
    fake_pcm *o = ctx;
    pthread_mutex_lock(&o->mu);
    o->start_calls++;
    int rc = o->start_rc;
    if (rc == AC_OK) {
        CHECK(!o->started);
        o->started = true;
        if (o->threaded) {
            atomic_store(&o->quit, false);
            CHECK(pthread_create(&o->thread, NULL, pcm_thread, o) == 0);
        }
    }
    pthread_mutex_unlock(&o->mu);
    return rc;
}

static void pcm_stop(void *ctx) {
    fake_pcm *o = ctx;
    pthread_mutex_lock(&o->mu);
    o->stop_calls++;
    bool join = o->threaded && o->started;
    o->started = false;
    pthread_mutex_unlock(&o->mu);
    if (join) {
        atomic_store(&o->quit, true);
        pthread_join(o->thread, NULL); /* like AAudio: stop returns once the callback no longer runs */
    }
}

static void pcm_close(void *ctx) {
    fake_pcm *o = ctx;
    pthread_mutex_lock(&o->mu);
    o->close_calls++;
    o->pull = NULL;
    o->pull_ctx = NULL;
    pthread_mutex_unlock(&o->mu);
}

static void pcm_stats(void *ctx, ac_pcm_stats *out) {
    (void) ctx;
    out->frame_position = -1;
}

/* Pulls frames on the test's thread (manual mode); returns the frames of real audio. */
static uint32_t pull(uint32_t frames, int16_t *buf) {
    CHECK(g_pcm.pull != NULL);
    return g_pcm.pull(g_pcm.pull_ctx, buf, frames, 0);
}

/* ---- Fake timed video sink ------------------------------------------------------------------------------ */

typedef struct timed_record {
    int calls;
    int64_t present_ns;
    int64_t pts_ns;
    uint32_t flags;
    int discontinuities;
} timed_record;

static timed_record g_timed;

static int video_timed(void *ctx, const ac_media_unit *unit) {
    world *w = ctx;
    CHECK(unit->size == sizeof(ac_media_unit));
    pthread_mutex_lock(&w->mu);
    g_timed.calls++;
    g_timed.present_ns = unit->present_ns;
    g_timed.pts_ns = unit->pts_ns;
    g_timed.flags = unit->flags;
    g_timed.discontinuities += (unit->flags & AC_UNIT_DISCONTINUITY) != 0;
    pthread_mutex_unlock(&w->mu);
    return AC_OK;
}

/* ---- World ---------------------------------------------------------------------------------------------- */

static ac_audio_decoder g_dec_port;
static ac_pcm_output g_pcm_port;

typedef struct opts {
    bool no_decoder;
    bool no_pcm;
    bool timed_video;
    bool threaded_pcm;
} opts;

static void make(opts o) {
    world_init(&g_w);
    memset(&g_dec, 0, sizeof(g_dec));
    pthread_mutex_init(&g_dec.mu, NULL);
    memset(&g_pcm, 0, sizeof(g_pcm));
    pthread_mutex_init(&g_pcm.mu, NULL);
    g_pcm.threaded = o.threaded_pcm;
    memset(&g_timed, 0, sizeof(g_timed));
    g_dec_port = (ac_audio_decoder){sizeof(ac_audio_decoder), &g_dec, dec_open, dec_decode, dec_flush, dec_close};
    g_pcm_port = (ac_pcm_output){sizeof(ac_pcm_output), &g_pcm, pcm_open, pcm_start, pcm_stop, pcm_close, pcm_stats};
    g_w.ports.audio_decoder = o.no_decoder ? NULL : &g_dec_port;
    g_w.ports.pcm = o.no_pcm ? NULL : &g_pcm_port;
    if (o.timed_video) {
        g_w.video.submit_timed = video_timed;
    }
    g_e = world_engine(&g_w, true);
    CHECK_INT(ac_start(g_e), AC_OK);
}

static void done(void) {
    world_done(&g_w, g_e);
}

/* A client admitted on one connection (no video yet). */
static void client(void) {
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "Phone"); /* paired earlier */
    world_connect(&g_w);
    bool admit = true;
    g_w.cb.report_client_request(g_w.cb.cls, "AA:BB:CC:DD:EE:01", "iPhone15,2", "Phone", "a2V5", &admit);
    CHECK(admit);
}

static int64_t mono_ns(void) {
    return g_w.ns_clock.mono_ns(g_w.ns_clock.ctx);
}

/* The sender's clock in the tests: 5 s ahead of the virtual monotonic clock. */
static uint64_t remote_now(void) {
    return (uint64_t) (mono_ns() + 5000000000LL);
}

static uint64_t local_now(void) {
    return (uint64_t) g_w.ns_clock.real_ns(g_w.ns_clock.ctx);
}

static void format(unsigned char ct, bool screen) {
    unsigned short spf = 480;
    bool media = true;
    uint64_t fmt = 0;
    g_w.cb.audio_get_format(g_w.cb.cls, &ct, &spf, &screen, &media, &fmt);
}

static unsigned char g_unit[64] = {0x8d, 0x01, 0x02, 0x03};

/* One audio unit through audio_process, stamped now. */
static void packet_ct(unsigned char ct, unsigned char *data, int len) {
    audio_decode_struct d;
    memset(&d, 0, sizeof(d));
    d.data = data;
    d.data_len = len;
    d.ct = ct;
    d.ntp_time_remote = remote_now();
    d.ntp_time_local = local_now();
    g_w.cb.audio_process(g_w.cb.cls, NULL, &d);
}

static void packet(void) {
    packet_ct(8, g_unit, 16);
}

/* One video frame stamped now (the sender's clock and its local conversion). */
static void timed_frame(void) {
    static unsigned char au[] = {0, 0, 0, 1, 0x65, 0x88, 0x84, 0x00};
    video_decode_struct d;
    memset(&d, 0, sizeof(d));
    d.data = au;
    d.data_len = (int) sizeof(au);
    d.nal_count = 1;
    d.ntp_time_remote = remote_now();
    d.ntp_time_local = local_now();
    g_w.cb.video_process(g_w.cb.cls, NULL, &d);
}

static void tick(int64_t ms) {
    world_advance_ms(&g_w, ms);
    ac_engine_tick(g_e);
}

/* Mirroring with AAC-ELD audio playing. */
static void mirror_with_audio(void) {
    world_stream(&g_w, g_e);
    format(8, true);
    packet();
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 1);
}

/* Audio only (AAC-LC, so the fake decoder serves it). */
static void audio_only(void) {
    client();
    format(4, false);
    packet_ct(4, g_unit, 16);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 1);
}

/* The session ended once with reason, its output and decoder released once each. */
static void expect_audio_cleared_once(int32_t reason) {
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 1);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_AUDIO_STOPPED)->i0, reason);
    CHECK_INT(g_pcm.stop_calls, 1);
    CHECK_INT(g_pcm.close_calls, 1);
    CHECK_INT(g_dec.close_calls, 1);
    ac_audio_stats st;
    memset(&st, 0, sizeof(st));
    st.size = sizeof(st);
    CHECK_INT(ac_audio_stats_get(g_e, &st), AC_ERR_NOT_FOUND);
}

/* ---- Start ---------------------------------------------------------------------------------------------- */

static void aac_eld_beside_mirroring_starts(void) {
    make((opts){0});
    mirror_with_audio();
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_AUDIO_STARTED);
    CHECK_INT(ev->i0, AC_AUDIO_AAC_ELD);
    CHECK_INT(ev->i1, 1);
    CHECK_INT(ev->session, world_session(&g_w, g_e));
    CHECK_INT(g_dec.open_calls, 1);
    CHECK_INT(g_dec.open_codec, AC_AUDIO_AAC_ELD);
    CHECK_INT(g_dec.open_asc_len, 4); /* F8 E8 50 00 */
    CHECK_INT(g_dec.open_rate, 44100);
    CHECK_INT(g_dec.open_channels, 2);
    CHECK_INT(g_pcm.open_calls, 1);
    CHECK_INT(g_pcm.start_calls, 1);
    CHECK_INT(g_pcm.rate, 44100);
    CHECK_INT(g_pcm.channels, 2);
    CHECK(g_pcm.pull != NULL);
    int16_t buf[DEC_FRAMES * 2];
    CHECK_INT(pull(DEC_FRAMES, buf), DEC_FRAMES); /* the decoded unit plays (no timing: in order) */
    CHECK_INT(buf[0], DEC_SAMPLE);
    for (int i = 0; i < 5; i++) {
        packet();
    }
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 1); /* one session for the stream */
    CHECK_INT(g_dec.decode_calls, 6);
    ac_audio_stats st;
    memset(&st, 0, sizeof(st));
    st.size = sizeof(st);
    CHECK_INT(ac_audio_stats_get(g_e, &st), AC_OK);
    CHECK_INT(st.codec, AC_AUDIO_AAC_ELD);
    CHECK_INT(st.sample_rate, 44100);
    CHECK_INT(st.channels, 2);
    CHECK_INT(st.packets_in, 6);
    CHECK_INT(st.volume_db_x100, 0);
    CHECK(!st.muted);
    done();
}

static void alac_audio_only_decodes_in_the_core(void) {
    make((opts){.no_decoder = true}); /* ALAC needs no platform decoder */
    client();
    format(2, false);
    test_alac_encoder *enc = test_alac_encoder_create(2, 44100, 352, 0);
    CHECK(enc != NULL);
    int16_t pcm[352 * 2];
    for (int i = 0; i < 352; i++) {
        pcm[2 * i] = (int16_t) (i * 50);
        pcm[2 * i + 1] = (int16_t) (-i * 50);
    }
    uint8_t frame[4096];
    size_t len = 0;
    CHECK_INT(test_alac_encode(enc, pcm, 352, frame, sizeof(frame), &len), 0);
    packet_ct(2, frame, (int) len);
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_AUDIO_STARTED);
    CHECK(ev != NULL);
    CHECK_INT(ev->i0, AC_AUDIO_ALAC);
    CHECK_INT(ev->i1, 0);
    int16_t out[352 * 2];
    CHECK_INT(pull(352, out), 352);
    CHECK(memcmp(out, pcm, sizeof(pcm)) == 0); /* bit exact, full volume */
    /* A malformed frame is a decoder error, not a crash. */
    unsigned char junk[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    packet_ct(2, junk, sizeof(junk));
    ac_audio_stats st;
    memset(&st, 0, sizeof(st));
    st.size = sizeof(st);
    CHECK_INT(ac_audio_stats_get(g_e, &st), AC_OK);
    CHECK_INT(st.packets_dropped, 1);
    CHECK_INT(g_dec.open_calls, 0);
    test_alac_encoder_destroy(enc);
    done();
}

static void without_an_output_no_audio_plays(void) {
    make((opts){.no_pcm = true});
    world_stream(&g_w, g_e);
    format(8, true);
    for (int i = 0; i < 10; i++) {
        packet();
    }
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ERROR), 0);
    CHECK_INT(g_dec.open_calls, 0);
    done();
}

static void aac_without_a_decoder_is_refused_once_per_format(void) {
    make((opts){.no_decoder = true});
    world_stream(&g_w, g_e);
    format(8, true);
    for (int i = 0; i < 10; i++) {
        packet();
    }
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ERROR), 1);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_ERROR)->i0, AC_ERR_UNSUPPORTED);
    CHECK_INT(g_pcm.open_calls, 0);
    format(8, true); /* a new SETUP tries again */
    packet();
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ERROR), 2);
    done();
}

static void unknown_format_plays_nothing(void) {
    make((opts){0});
    client();
    format(3, false); /* not an AirPlay codec */
    packet_ct(3, g_unit, 16);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 0);
    CHECK_INT(g_dec.open_calls, 0);
    /* Without a SETUP format, the unit's own type opens an audio-only session. */
    done();
    make((opts){0});
    client();
    packet_ct(4, g_unit, 16);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 1);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_AUDIO_STARTED)->i1, 0);
    done();
}

static void open_failures_release_what_was_opened(void) {
    /* decoder open fails */
    make((opts){.timed_video = true});
    g_dec.open_rc = AC_ERR_IO;
    world_stream(&g_w, g_e);
    format(8, true);
    packet();
    packet();
    CHECK_INT(g_dec.open_calls, 1);
    CHECK_INT(g_pcm.open_calls, 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ERROR), 1);
    timed_frame();
    CHECK_INT(g_timed.present_ns, 0); /* the media clock was stopped again */
    done();

    /* output open fails */
    make((opts){0});
    g_pcm.open_rc = AC_ERR_IO;
    world_stream(&g_w, g_e);
    format(8, true);
    packet();
    CHECK_INT(g_dec.open_calls, 1);
    CHECK_INT(g_dec.close_calls, 1);
    CHECK_INT(g_pcm.start_calls, 0);
    CHECK_INT(g_pcm.close_calls, 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ERROR), 1);
    done();

    /* output start fails */
    make((opts){0});
    g_pcm.start_rc = AC_ERR_IO;
    world_stream(&g_w, g_e);
    format(8, true);
    packet();
    CHECK_INT(g_pcm.open_calls, 1);
    CHECK_INT(g_pcm.close_calls, 1);
    CHECK_INT(g_pcm.stop_calls, 0);
    CHECK_INT(g_dec.close_calls, 1);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0);
    done();
}

/* ---- Decoder errors ------------------------------------------------------------------------------------- */

static void failing_decoder_stops_the_session(void) {
    make((opts){0});
    mirror_with_audio();
    dec_set_rc(AC_ERR_IO);
    for (uint32_t i = 0; i < AC_AUDIO_DECODER_MAX_ERRORS - 1; i++) {
        packet();
    }
    dec_set_rc(AC_OK);
    packet(); /* one good unit resets the run */
    dec_set_rc(AC_ERR_INVALID);
    for (uint32_t i = 0; i < AC_AUDIO_DECODER_MAX_ERRORS - 1; i++) {
        packet();
    }
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0);
    packet();
    expect_audio_cleared_once(AC_STOP_AUDIO_DECODER);
    /* The stream is not tried again; the video goes on. */
    dec_set_rc(AC_OK);
    for (int i = 0; i < 5; i++) {
        packet();
    }
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 1);
    CHECK_INT(g_w.clear_calls, 0);
    /* A new SETUP of the stream plays again. */
    format(8, true);
    packet();
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 2);
    done();
}

/* AC_ERR_TIMEOUT (no decoder input buffer in time) loses one unit, the decoder being fine: never a stop. */
static void decoder_timeouts_do_not_stop_the_session(void) {
    make((opts){0});
    mirror_with_audio();
    dec_set_rc(AC_ERR_TIMEOUT);
    for (uint32_t i = 0; i < 2 * AC_AUDIO_DECODER_MAX_ERRORS; i++) {
        packet();
    }
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0);
    /* Nor do they reset a run of failures: failures with timeouts between them still stop it. */
    for (uint32_t i = 0; i < AC_AUDIO_DECODER_MAX_ERRORS; i++) {
        dec_set_rc(AC_ERR_IO);
        packet();
        if (i + 1 < AC_AUDIO_DECODER_MAX_ERRORS) {
            dec_set_rc(AC_ERR_TIMEOUT);
            packet();
        }
    }
    expect_audio_cleared_once(AC_STOP_AUDIO_DECODER);
    done();
}

/*
 * A decoder that only times out, with no PCM out (a wedged MediaCodec), ends the audio once its run of timeouts
 * reaches AC_AUDIO_DECODER_MAX_TIMEOUTS, not one packet before; a unit taken in (AC_OK) ends the run.
 */
static void wedged_decoder_stops_at_the_timeout_bound(void) {
    make((opts){0});
    mirror_with_audio();
    dec_set_rc(AC_ERR_TIMEOUT);
    for (uint32_t i = 0; i + 1 < AC_AUDIO_DECODER_MAX_TIMEOUTS; i++) {
        packet();
    }
    dec_set_rc(AC_OK);
    packet(); /* the run starts again */
    dec_set_rc(AC_ERR_TIMEOUT);
    for (uint32_t i = 0; i + 1 < AC_AUDIO_DECODER_MAX_TIMEOUTS; i++) {
        packet();
    }
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0);
    packet();
    expect_audio_cleared_once(AC_STOP_AUDIO_DECODER);
    done();
}

/* Timeouts that still give PCM out (a busy decoder draining earlier units) never end the audio. */
static void timeouts_with_pcm_out_do_not_stop_the_session(void) {
    make((opts){0});
    mirror_with_audio();
    pthread_mutex_lock(&g_dec.mu);
    g_dec.pcm_on_error = true;
    pthread_mutex_unlock(&g_dec.mu);
    dec_set_rc(AC_ERR_TIMEOUT);
    for (uint32_t i = 0; i < 2 * AC_AUDIO_DECODER_MAX_TIMEOUTS; i++) {
        packet();
    }
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0);
    done();
}

/* ---- Every way a session ends ------------------------------------------------------------------------- */

/* Calls every other way a session ends: none may clear it a second time. */
static void every_other_end(void) {
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_RTP_SHUTDOWN);
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_NOHOLD);
    g_w.cb.audio_stop_coverart_rendering(g_w.cb.cls);
    g_w.cb.mirror_video_running(g_w.cb.cls, false);
    g_w.cb.conn_reset(g_w.cb.cls, 1);
    ac_disconnect(g_e, AC_SESSION_NONE);
    tick(60000);
}

typedef void (*end_fn)(void);

static void end_rtp_shutdown(void) {
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_RTP_SHUTDOWN);
}
static void end_rtp_to_hls_teardown(void) {
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_RTP_TO_HLS_TEARDOWN);
}
static void end_nohold(void) {
    world_connect(&g_w); /* the new client's connection, then the old one goes */
    world_disconnect(&g_w);
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_NOHOLD);
}
static void end_conn_reset(void) {
    g_w.cb.conn_reset(g_w.cb.cls, 1);
}
static void end_last_connection(void) {
    world_disconnect(&g_w);
}
static void end_local_disconnect(void) {
    CHECK_INT(ac_disconnect(g_e, AC_SESSION_NONE), AC_OK);
}
static void end_engine_stop(void) {
    ac_stop(g_e);
}
static void end_audio_teardown(void) {
    g_w.cb.audio_stop_coverart_rendering(g_w.cb.cls);
}
static void end_mirror_stopped(void) {
    g_w.cb.mirror_video_running(g_w.cb.cls, false);
}
static void end_new_format(void) {
    format(2, false);
}
static void end_watchdog(void) {
    tick(15000);
}

static void each_end_clears_the_session_once(void) {
    struct {
        end_fn fn;
        int32_t reason;
    } ends[] = {
        {end_rtp_shutdown, AC_STOP_VIDEO_RESET},   {end_rtp_to_hls_teardown, AC_STOP_VIDEO_RESET},
        {end_nohold, AC_STOP_TAKEOVER},            {end_conn_reset, AC_STOP_CONN_RESET},
        {end_last_connection, AC_STOP_CONN_DESTROY}, {end_local_disconnect, AC_STOP_LOCAL_DISCONNECT},
        {end_engine_stop, AC_STOP_ENGINE_STOPPED}, {end_audio_teardown, AC_STOP_MIRROR_STOPPED},
        {end_mirror_stopped, AC_STOP_MIRROR_STOPPED}, {end_new_format, AC_STOP_MIRROR_STOPPED},
        {end_watchdog, AC_STOP_WATCHDOG},
    };
    for (size_t i = 0; i < sizeof(ends) / sizeof(ends[0]); i++) {
        fprintf(stderr, "   end %zu\n", i);
        make((opts){.timed_video = true});
        mirror_with_audio();
        ends[i].fn();
        expect_audio_cleared_once(ends[i].reason);
        CHECK_INT(world_last(&g_w, g_e, AC_EV_AUDIO_STOPPED)->session, world_session(&g_w, g_e));
        every_other_end();
        expect_audio_cleared_once(ends[i].reason);
        done();
    }
}

static void audio_only_ends_the_same_way(void) {
    end_fn fns[] = {end_rtp_shutdown, end_nohold, end_conn_reset, end_last_connection, end_local_disconnect,
                    end_engine_stop, end_audio_teardown, end_watchdog};
    int32_t reasons[] = {AC_STOP_VIDEO_RESET, AC_STOP_TAKEOVER, AC_STOP_CONN_RESET, AC_STOP_CONN_DESTROY,
                         AC_STOP_LOCAL_DISCONNECT, AC_STOP_ENGINE_STOPPED, AC_STOP_MIRROR_STOPPED,
                         AC_STOP_WATCHDOG};
    for (size_t i = 0; i < sizeof(fns) / sizeof(fns[0]); i++) {
        fprintf(stderr, "   end %zu\n", i);
        make((opts){0});
        audio_only();
        fns[i]();
        expect_audio_cleared_once(reasons[i]);
        every_other_end();
        expect_audio_cleared_once(reasons[i]);
        done();
    }
}

static void mirror_stop_keeps_an_audio_only_session(void) {
    make((opts){0});
    audio_only();
    g_w.cb.mirror_video_running(g_w.cb.cls, false);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0);
    format(4, false); /* the same stream set up again: the session stays */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0);
    done();
}

static void no_session_no_stop_event(void) {
    make((opts){0});
    world_stream(&g_w, g_e);
    format(8, true);
    every_other_end();
    ac_stop(g_e);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0);
    CHECK_INT(g_pcm.open_calls, 0);
    done();
}

static void session_takeover_opens_a_new_session(void) {
    make((opts){0});
    mirror_with_audio();
    end_nohold();
    expect_audio_cleared_once(AC_STOP_TAKEOVER);
    g_w.cb.display_pin(g_w.cb.cls, "0000"); /* the Mac pairs with the code on screen, then sets up */
    bool admit = true;
    g_w.cb.report_client_request(g_w.cb.cls, "AA:BB:CC:DD:EE:02", "MacBookPro18,1", "Mac", "bWFj", &admit);
    CHECK(admit);
    format(2, false);
    test_alac_encoder *enc = test_alac_encoder_create(2, 44100, 352, 0);
    int16_t pcm[352 * 2] = {0};
    uint8_t frame[4096];
    size_t len = 0;
    CHECK_INT(test_alac_encode(enc, pcm, 352, frame, sizeof(frame), &len), 0);
    packet_ct(2, frame, (int) len);
    test_alac_encoder_destroy(enc);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 2);
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_AUDIO_STARTED);
    CHECK_INT(ev->i0, AC_AUDIO_ALAC);
    CHECK_INT(ev->session, world_session(&g_w, g_e));
    CHECK_INT(g_pcm.open_calls, 2);
    done();
}

static void engine_restart_plays_again(void) {
    make((opts){0});
    audio_only();
    ac_stop(g_e);
    expect_audio_cleared_once(AC_STOP_ENGINE_STOPPED);
    packet_ct(4, g_unit, 16); /* the stopped engine opens nothing */
    CHECK_INT(g_pcm.open_calls, 1);
    CHECK_INT(ac_start(g_e), AC_OK);
    client();
    format(4, false);
    packet_ct(4, g_unit, 16);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 2);
    done();
}

/* ---- Watchdog and pause ------------------------------------------------------------------------------- */

static void audio_only_watchdog(void) {
    make((opts){0});
    audio_only();
    tick(10000);
    g_w.cb.conn_feedback(g_w.cb.cls); /* the client's feedback keeps the session */
    tick(10000);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0);
    tick(5000);
    expect_audio_cleared_once(AC_STOP_WATCHDOG);
    /* Units coming back open a session again: the stream's format is kept. */
    packet_ct(4, g_unit, 16);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 2);
    done();

    /* A zero reset timeout turns the watchdog off. */
    make((opts){0});
    g_w.config.reset_timeout_s = 0;
    CHECK_INT(ac_reconfigure(g_e, &g_w.config), AC_OK);
    audio_only();
    tick(600000);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0);
    done();
}

static void pause_is_held_and_resumes(void) {
    make((opts){0});
    audio_only();
    g_w.cb.audio_flush(g_w.cb.cls);
    CHECK_INT(g_dec.flush_calls, 1);
    tick(200);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_PAUSED), 0); /* a skip: units come back at once */
    packet_ct(4, g_unit, 16);
    tick(1000);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_PAUSED), 0);

    g_w.cb.audio_flush(g_w.cb.cls);
    tick(AC_AUDIO_PAUSE_MS);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_PAUSED), 1);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_AUDIO_PAUSED)->i0, 1);
    for (int i = 0; i < 60; i++) {
        tick(10000); /* ten minutes paused, with no feedback: held, never cleared */
    }
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_PAUSED), 1);
    packet_ct(4, g_unit, 16);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_PAUSED), 2);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_AUDIO_PAUSED)->i0, 0);
    /* Playing again, the watchdog is back. */
    tick(15000);
    expect_audio_cleared_once(AC_STOP_WATCHDOG);
    done();

    /* A paused session still ends with its connection. */
    make((opts){0});
    audio_only();
    g_w.cb.audio_flush(g_w.cb.cls);
    tick(AC_AUDIO_PAUSE_MS);
    world_disconnect(&g_w);
    expect_audio_cleared_once(AC_STOP_CONN_DESTROY);
    done();
}

static void mirroring_has_no_pause(void) {
    make((opts){0});
    mirror_with_audio();
    g_w.cb.audio_flush(g_w.cb.cls);
    for (int i = 0; i < 10; i++) {
        g_w.cb.conn_feedback(g_w.cb.cls);
        tick(1000);
    }
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_PAUSED), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_PROGRESS), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0); /* feedback keeps it */
    done();
}

/* ---- Track information -------------------------------------------------------------------------------- */

static size_t dmap_item(uint8_t *out, const char tag[4], const void *data, uint32_t len) {
    memcpy(out, tag, 4);
    out[4] = (uint8_t) (len >> 24);
    out[5] = (uint8_t) (len >> 16);
    out[6] = (uint8_t) (len >> 8);
    out[7] = (uint8_t) len;
    memcpy(out + 8, data, len);
    return 8 + len;
}

static size_t dmap_track(uint8_t *out, const char *title, const char *artist, const char *album) {
    uint8_t inner[512];
    size_t n = 0;
    n += dmap_item(inner + n, "minm", title, (uint32_t) strlen(title));
    n += dmap_item(inner + n, "asar", artist, (uint32_t) strlen(artist));
    n += dmap_item(inner + n, "asal", album, (uint32_t) strlen(album));
    return dmap_item(out, "mlit", inner, (uint32_t) n);
}

static void metadata_events_and_pull(void) {
    make((opts){0});
    char title[64] = "x", artist[64] = "y", album[64] = "z";
    CHECK_INT(ac_audio_metadata(g_e, title, artist, album, sizeof(title)), 0);
    CHECK_STR(title, "");
    audio_only();
    uint8_t buf[512];
    size_t n = dmap_track(buf, "Song", "Singer", "Record");
    g_w.cb.audio_set_metadata(g_w.cb.cls, buf, (int) n);
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_AUDIO_METADATA);
    CHECK(ev != NULL);
    CHECK_INT(ev->i0, 1);
    CHECK_STR(ev->s0, "Song");
    CHECK_STR(ev->s1, "Singer");
    CHECK_INT(ac_audio_metadata(g_e, title, artist, album, sizeof(title)), 1);
    CHECK_STR(title, "Song");
    CHECK_STR(artist, "Singer");
    CHECK_STR(album, "Record");
    CHECK_INT(ac_audio_metadata(g_e, NULL, NULL, NULL, 0), 1);
    char small[3];
    CHECK_INT(ac_audio_metadata(g_e, small, NULL, NULL, sizeof(small)), 1);
    CHECK_STR(small, "So");

    n = dmap_track(buf, "Next", "Other", "");
    g_w.cb.audio_set_metadata(g_w.cb.cls, buf, (int) n);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_AUDIO_METADATA)->i0, 2);
    /* Malformed metadata is ignored: the track stays. */
    uint8_t bad[] = {'m', 'l', 'i', 't', 0, 0, 0, 99, 1};
    g_w.cb.audio_set_metadata(g_w.cb.cls, bad, sizeof(bad));
    g_w.cb.audio_set_metadata(g_w.cb.cls, buf, (int) n); /* the same track again: no change */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_METADATA), 2);
    g_w.cb.audio_set_metadata(g_w.cb.cls, NULL, 5); /* the NULL buffer is an empty one: the track goes */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_METADATA), 3);
    CHECK_STR(world_last(&g_w, g_e, AC_EV_AUDIO_METADATA)->s0, "");
    g_w.cb.audio_set_metadata(g_w.cb.cls, NULL, 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_METADATA), 3);
    g_w.cb.audio_set_metadata(g_w.cb.cls, buf, (int) n);
    CHECK_INT(ac_audio_metadata(g_e, title, artist, album, sizeof(title)), 4);
    CHECK_STR(title, "Next");

    /* The session's end clears the track, with one event. */
    g_w.cb.audio_stop_coverart_rendering(g_w.cb.cls);
    ev = world_last(&g_w, g_e, AC_EV_AUDIO_METADATA);
    CHECK_INT(ev->i0, 5);
    CHECK_STR(ev->s0, "");
    CHECK_INT(ac_audio_metadata(g_e, title, artist, album, sizeof(title)), 5);
    CHECK_STR(title, "");
    every_other_end();
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_METADATA), 5);
    done();
}

static void cover_art_events_and_pull(void) {
    make((opts){0});
    size_t len = 99;
    uint8_t out[16];
    CHECK_INT(ac_cover_art(g_e, out, sizeof(out), &len), AC_ERR_NOT_FOUND);
    CHECK_INT(len, 0);
    audio_only();
    uint8_t jpeg[10] = {0xFF, 0xD8, 0xFF, 0xE0, 1, 2, 3, 4, 0xFF, 0xD9};
    g_w.cb.audio_set_coverart(g_w.cb.cls, jpeg, sizeof(jpeg));
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_COVER_ART);
    CHECK(ev != NULL);
    CHECK_INT(ev->i0, 10);
    int32_t gen = ev->i1;
    CHECK(gen > 0);
    CHECK_INT(ac_cover_art(g_e, out, sizeof(out), &len), gen);
    CHECK_INT(len, 10);
    CHECK(memcmp(out, jpeg, sizeof(jpeg)) == 0);
    CHECK_INT(ac_cover_art(g_e, out, 4, &len), AC_ERR_INVALID);
    CHECK_INT(len, 10);
    CHECK_INT(ac_cover_art(g_e, NULL, 0, &len), AC_ERR_INVALID);
    /* An empty image clears it; a second one changes nothing. */
    g_w.cb.audio_set_coverart(g_w.cb.cls, NULL, 0);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_COVER_ART)->i0, 0);
    g_w.cb.audio_set_coverart(g_w.cb.cls, NULL, 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_COVER_ART), 2);
    CHECK_INT(ac_cover_art(g_e, out, sizeof(out), &len), AC_ERR_NOT_FOUND);
    g_w.cb.audio_set_coverart(g_w.cb.cls, jpeg, sizeof(jpeg));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_COVER_ART), 3);
    /* The session's end clears it once. */
    world_disconnect(&g_w);
    ev = world_last(&g_w, g_e, AC_EV_COVER_ART);
    CHECK_INT(ev->i0, 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_COVER_ART), 4);
    every_other_end();
    CHECK_INT(world_count(&g_w, g_e, AC_EV_COVER_ART), 4);
    CHECK_INT(ac_cover_art(g_e, out, sizeof(out), &len), AC_ERR_NOT_FOUND);
    done();
}

static void progress_events(void) {
    make((opts){0});
    audio_only();
    uint32_t start = 1000, curr = 1000 + 44100u * 10u, end = 1000 + 44100u * 200u;
    g_w.cb.audio_set_progress(g_w.cb.cls, &start, &curr, &end);
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_AUDIO_PROGRESS);
    CHECK(ev != NULL);
    CHECK_INT(ev->i0, 10000);
    CHECK_INT(ev->i1, 200000);
    world_clear_events(&g_w, g_e);
    tick(AC_AUDIO_PROGRESS_MS);
    ev = world_last(&g_w, g_e, AC_EV_AUDIO_PROGRESS);
    CHECK(ev != NULL);
    CHECK_INT(ev->i0, 11000); /* extrapolated while playing */
    tick(AC_AUDIO_PROGRESS_MS / 2);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_PROGRESS), 1); /* at most once a second */
    /* Paused: the position freezes. */
    packet_ct(4, g_unit, 16);
    g_w.cb.audio_flush(g_w.cb.cls);
    tick(AC_AUDIO_PAUSE_MS);
    ev = world_last(&g_w, g_e, AC_EV_AUDIO_PROGRESS);
    CHECK_INT(ev->i0, 12000);
    world_clear_events(&g_w, g_e);
    tick(5000);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_PROGRESS), 0);
    packet_ct(4, g_unit, 16); /* resumed: on from where it froze */
    tick(AC_AUDIO_PROGRESS_MS);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_AUDIO_PROGRESS)->i0, 13000);
    /* A report with no length is ignored. */
    world_clear_events(&g_w, g_e);
    g_w.cb.audio_set_progress(g_w.cb.cls, &start, &start, &start);
    g_w.cb.audio_set_progress(g_w.cb.cls, NULL, &curr, &end);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_PROGRESS), 0);
    done();
}

/* ---- Volume, mute, offset, statistics ----------------------------------------------------------------- */

static void volume_and_mute_in_the_core(void) {
    make((opts){0});
    CHECK(g_w.cb.audio_set_client_volume(g_w.cb.cls) == 0.0);
    g_w.cb.audio_set_volume(g_w.cb.cls, -15.0f); /* before the session: applied when it opens */
    CHECK(g_w.cb.audio_set_client_volume(g_w.cb.cls) == -15.0);
    CHECK_INT(ac_set_muted(g_e, true), AC_OK);
    audio_only();
    ac_audio_stats st;
    memset(&st, 0, sizeof(st));
    st.size = sizeof(st);
    CHECK_INT(ac_audio_stats_get(g_e, &st), AC_OK);
    CHECK_INT(st.volume_db_x100, -1500);
    CHECK(st.muted);
    int16_t buf[DEC_FRAMES * 2];
    pull(DEC_FRAMES, buf);
    CHECK_INT(buf[0], 0); /* muted from the first frame: the gain settled at once */
    CHECK_INT(ac_set_muted(g_e, false), AC_OK);
    CHECK_INT(ac_audio_stats_get(g_e, &st), AC_OK);
    CHECK(!st.muted);
    g_w.cb.audio_set_volume(g_w.cb.cls, -144.0f);
    CHECK_INT(ac_audio_stats_get(g_e, &st), AC_OK);
    CHECK_INT(st.volume_db_x100, AC_VOLUME_MUTE_DB_X100);
    g_w.cb.audio_set_volume(g_w.cb.cls, 0.0f);
    g_w.cb.audio_set_volume(g_w.cb.cls, 12.0f); /* out of range: ignored */
    g_w.cb.audio_set_volume(g_w.cb.cls, -60.0f);
    CHECK(g_w.cb.audio_set_client_volume(g_w.cb.cls) == 0.0);
    CHECK_INT(ac_audio_stats_get(g_e, &st), AC_OK);
    CHECK_INT(st.volume_db_x100, 0);
    CHECK(ac_engine_muted(g_e) == false);
    done();
}

static void av_offset_is_live(void) {
    make((opts){.timed_video = true});
    world_stream(&g_w, g_e);
    format(8, true);
    packet();
    timed_frame();
    int64_t now = mono_ns();
    CHECK_INT(g_timed.present_ns, now + AC_MEDIA_BUDGET_MIRROR_MS * 1000000LL);
    CHECK_INT(ac_set_av_offset_ms(g_e, -200), AC_OK); /* audio earlier: video waits 200 ms more */
    timed_frame();
    CHECK_INT(g_timed.present_ns, now + (AC_MEDIA_BUDGET_MIRROR_MS + 200) * 1000000LL);
    CHECK_INT(ac_set_av_offset_ms(g_e, 300), AC_OK); /* audio later: video at the base */
    timed_frame();
    CHECK_INT(g_timed.present_ns, now + AC_MEDIA_BUDGET_MIRROR_MS * 1000000LL);
    ac_audio_stats st;
    memset(&st, 0, sizeof(st));
    st.size = sizeof(st);
    CHECK_INT(ac_audio_stats_get(g_e, &st), AC_OK);
    CHECK_INT(st.av_offset_ms, 300);
    CHECK_INT(ac_set_av_offset_ms(g_e, 501), AC_ERR_INVALID);
    g_w.config.av_offset_ms = -100; /* ac_reconfigure applies it live too */
    CHECK_INT(ac_reconfigure(g_e, &g_w.config), AC_OK);
    timed_frame();
    CHECK_INT(g_timed.present_ns, now + (AC_MEDIA_BUDGET_MIRROR_MS + 100) * 1000000LL);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0); /* no restart for an offset */
    done();
}

/* ---- Timed video ------------------------------------------------------------------------------------- */

static void video_follows_the_clock_while_audio_plays(void) {
    make((opts){.timed_video = true});
    world_stream(&g_w, g_e); /* one frame before audio: the sink's own timing */
    CHECK_INT(g_w.submit_calls, 0);
    CHECK_INT(g_timed.calls, 1);
    CHECK_INT(g_timed.present_ns, 0);
    CHECK_INT(g_timed.discontinuities, 0);
    timed_frame();
    CHECK_INT(g_timed.present_ns, 0);
    format(8, true);
    packet();
    timed_frame();
    CHECK_INT(g_timed.calls, 3);
    CHECK_INT(g_timed.present_ns, mono_ns() + AC_MEDIA_BUDGET_MIRROR_MS * 1000000LL);
    CHECK(g_timed.flags & AC_UNIT_DISCONTINUITY);
    CHECK_INT(g_timed.pts_ns, (int64_t) local_now());
    timed_frame();
    CHECK(!(g_timed.flags & AC_UNIT_DISCONTINUITY));
    CHECK_INT(g_timed.discontinuities, 1);
    /* Audio ends: video goes back to its own timing, marked once. */
    g_w.cb.audio_stop_coverart_rendering(g_w.cb.cls);
    timed_frame();
    CHECK_INT(g_timed.present_ns, 0);
    CHECK(g_timed.flags & AC_UNIT_DISCONTINUITY);
    timed_frame();
    CHECK_INT(g_timed.discontinuities, 2);
    CHECK_INT(g_w.submit_calls, 0);
    done();

    /* Audio only: the budget is the audio-only one. */
    make((opts){.timed_video = true});
    client();
    format(4, false);
    packet_ct(4, g_unit, 16);
    float ws = 1920, hs = 1080;
    g_w.cb.video_report_size(g_w.cb.cls, &ws, &hs, &ws, &hs);
    CHECK_INT(g_w.cb.video_set_codec(g_w.cb.cls, VIDEO_CODEC_H264), 0);
    timed_frame();
    CHECK_INT(g_timed.present_ns, mono_ns() + AC_MEDIA_BUDGET_AUDIO_ONLY_MS * 1000000LL);
    done();
}

/* A sink without submit_timed gets every frame through submit, audio or not. */
static void untimed_sink_keeps_submit(void) {
    make((opts){0});
    mirror_with_audio();
    timed_frame();
    timed_frame();
    CHECK_INT(g_w.submit_calls, 3);
    CHECK_INT(g_timed.calls, 0);
    done();
}

/* ---- Lifecycle and threads ---------------------------------------------------------------------------- */

typedef struct gate {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    bool entered, go;
} gate;

static gate g_gate;

/* A backend whose start reports an audio stream while it starts, then waits to be let go; its stop reports
 * more audio while it tears down, as UxPlay's threads may. */
static int gate_start(void *ctx, ac_engine *engine, const ac_backend_params *p, void **handle, uint16_t *port) {
    (void) ctx;
    (void) engine;
    (void) p;
    client();
    format(4, false);
    packet_ct(4, g_unit, 16);
    pthread_mutex_lock(&g_gate.mu);
    g_gate.entered = true;
    pthread_cond_broadcast(&g_gate.cv);
    while (!g_gate.go) {
        pthread_cond_wait(&g_gate.cv, &g_gate.mu);
    }
    pthread_mutex_unlock(&g_gate.mu);
    *handle = &g_gate;
    *port = 7000;
    return AC_OK;
}

static void gate_stop(void *ctx, void *handle) {
    (void) ctx;
    CHECK(handle == &g_gate);
    format(8, true);
    packet();
    g_w.cb.audio_set_metadata(g_w.cb.cls, NULL, 0);
    world_disconnect(&g_w);
}

static void gate_set_pin(void *ctx, void *handle, uint16_t code) {
    (void) ctx;
    (void) handle;
    (void) code;
}

static void gate_disconnect(void *ctx, void *handle) {
    (void) ctx;
    (void) handle;
}

static int gate_republish(void *ctx, void *handle, const char *name) {
    (void) ctx;
    (void) handle;
    (void) name;
    return AC_OK;
}

static void *start_thread(void *arg) {
    (void) arg;
    CHECK_INT(ac_start(g_e), AC_OK);
    return NULL;
}

static void *stop_thread(void *arg) {
    (void) arg;
    ac_stop(g_e);
    return NULL;
}

static void stop_during_start(void) {
    world_init(&g_w);
    memset(&g_dec, 0, sizeof(g_dec));
    pthread_mutex_init(&g_dec.mu, NULL);
    memset(&g_pcm, 0, sizeof(g_pcm));
    pthread_mutex_init(&g_pcm.mu, NULL);
    memset(&g_gate, 0, sizeof(g_gate));
    pthread_mutex_init(&g_gate.mu, NULL);
    pthread_cond_init(&g_gate.cv, NULL);
    g_dec_port = (ac_audio_decoder){sizeof(ac_audio_decoder), &g_dec, dec_open, dec_decode, dec_flush, dec_close};
    g_pcm_port = (ac_pcm_output){sizeof(ac_pcm_output), &g_pcm, pcm_open, pcm_start, pcm_stop, pcm_close, pcm_stats};
    g_w.ports.audio_decoder = &g_dec_port;
    g_w.ports.pcm = &g_pcm_port;
    g_w.config.access_mode = AC_ACCESS_OPEN;
    g_w.backend = (ac_backend){NULL, gate_start, gate_stop, gate_set_pin, gate_disconnect, gate_republish};
    g_e = world_engine(&g_w, false);

    pthread_t a, b;
    CHECK(pthread_create(&a, NULL, start_thread, NULL) == 0);
    pthread_mutex_lock(&g_gate.mu);
    while (!g_gate.entered) {
        pthread_cond_wait(&g_gate.cv, &g_gate.mu);
    }
    pthread_mutex_unlock(&g_gate.mu);
    CHECK(pthread_create(&b, NULL, stop_thread, NULL) == 0); /* waits for the start in progress */
    pthread_mutex_lock(&g_gate.mu);
    g_gate.go = true;
    pthread_cond_broadcast(&g_gate.cv);
    pthread_mutex_unlock(&g_gate.mu);
    pthread_join(a, NULL);
    pthread_join(b, NULL);

    /* The session opened while starting ended once with the engine; what the backend reported while it stopped
     * opened nothing. */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 1);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 1);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_AUDIO_STOPPED)->i0, AC_STOP_ENGINE_STOPPED);
    CHECK_INT(g_pcm.open_calls, 1);
    CHECK_INT(g_pcm.close_calls, 1);
    CHECK_INT(g_dec.open_calls, 1);
    CHECK_INT(g_dec.close_calls, 1);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_METADATA), 0);
    world_done(&g_w, g_e);
}

typedef struct stress {
    atomic_bool quit;
} stress;

static stress g_stress;

static void *control_thread(void *arg) {
    (void) arg;
    int i = 0;
    while (!atomic_load(&g_stress.quit)) {
        ac_set_muted(g_e, (i & 1) != 0);
        ac_set_av_offset_ms(g_e, (i % 11) * 50 - 250);
        ac_audio_stats st;
        memset(&st, 0, sizeof(st));
        st.size = sizeof(st);
        ac_audio_stats_get(g_e, &st);
        char title[32];
        ac_audio_metadata(g_e, title, NULL, NULL, sizeof(title));
        size_t len = 0;
        uint8_t art[32];
        ac_cover_art(g_e, art, sizeof(art), &len);
        ac_engine_tick(g_e);
        i++;
    }
    return NULL;
}

/*
 * The queue overflows while the platform is slow (its sink held): ordinary events are dropped, but the session's
 * end is reserved like VIDEO_STOPPED, so the platform never keeps showing audio that stopped.
 */
static void audio_stopped_survives_a_full_queue(void) {
    make((opts){0});
    audio_only();
    world_hold_sink(&g_w, true);
    uint8_t a[512], b[512];
    size_t na = dmap_track(a, "Song A", "Singer", "Record");
    size_t nb = dmap_track(b, "Song B", "Singer", "Record");
    for (int i = 0; i < 300; i++) {
        g_w.cb.audio_set_metadata(g_w.cb.cls, i % 2 ? b : a, (int) (i % 2 ? nb : na));
    }
    CHECK(ac_engine_dropped_events(g_e) > 0);
    g_w.cb.conn_reset(g_w.cb.cls, 1);
    world_hold_sink(&g_w, false);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 1);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_AUDIO_STOPPED)->i0, AC_STOP_CONN_RESET);
    done();
}

/* The protocol thread, the PCM output's thread, the platform's controls and the housekeeping all at once. */
static void threads_play_together(void) {
    make((opts){.threaded_pcm = true, .timed_video = true});
    world_stream(&g_w, g_e);
    atomic_store(&g_stress.quit, false);
    pthread_t ctl;
    CHECK(pthread_create(&ctl, NULL, control_thread, NULL) == 0);
    uint8_t buf[512];
    size_t n = dmap_track(buf, "Song", "Singer", "Record");
    uint8_t art[64] = {0xFF, 0xD8};
    for (int round = 0; round < 20; round++) {
        format(round % 2 ? 8 : 4, round % 2 != 0);
        for (int i = 0; i < 40; i++) {
            packet_ct(round % 2 ? 8 : 4, g_unit, 16);
            timed_frame();
            if (i % 10 == 0) {
                g_w.cb.audio_set_volume(g_w.cb.cls, -(float) (i % 30));
                g_w.cb.audio_set_metadata(g_w.cb.cls, buf, (int) n);
                g_w.cb.audio_set_coverart(g_w.cb.cls, art, sizeof(art));
                g_w.cb.audio_flush(g_w.cb.cls);
            }
        }
        if (round % 3 == 0) {
            g_w.cb.audio_stop_coverart_rendering(g_w.cb.cls);
        }
    }
    atomic_store(&g_stress.quit, true);
    pthread_join(ctl, NULL);
    CHECK(atomic_load(&g_pcm.pulled_real) > 0);
    done();
    CHECK_INT(g_pcm.open_calls, g_pcm.close_calls);
    CHECK_INT(g_dec.open_calls, g_dec.close_calls);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"aac_eld_beside_mirroring_starts", aac_eld_beside_mirroring_starts},
        {"alac_audio_only_decodes_in_the_core", alac_audio_only_decodes_in_the_core},
        {"without_an_output_no_audio_plays", without_an_output_no_audio_plays},
        {"aac_without_a_decoder_is_refused_once_per_format", aac_without_a_decoder_is_refused_once_per_format},
        {"unknown_format_plays_nothing", unknown_format_plays_nothing},
        {"open_failures_release_what_was_opened", open_failures_release_what_was_opened},
        {"failing_decoder_stops_the_session", failing_decoder_stops_the_session},
        {"decoder_timeouts_do_not_stop_the_session", decoder_timeouts_do_not_stop_the_session},
        {"wedged_decoder_stops_at_the_timeout_bound", wedged_decoder_stops_at_the_timeout_bound},
        {"timeouts_with_pcm_out_do_not_stop_the_session", timeouts_with_pcm_out_do_not_stop_the_session},
        {"each_end_clears_the_session_once", each_end_clears_the_session_once},
        {"audio_only_ends_the_same_way", audio_only_ends_the_same_way},
        {"mirror_stop_keeps_an_audio_only_session", mirror_stop_keeps_an_audio_only_session},
        {"no_session_no_stop_event", no_session_no_stop_event},
        {"session_takeover_opens_a_new_session", session_takeover_opens_a_new_session},
        {"engine_restart_plays_again", engine_restart_plays_again},
        {"audio_only_watchdog", audio_only_watchdog},
        {"pause_is_held_and_resumes", pause_is_held_and_resumes},
        {"mirroring_has_no_pause", mirroring_has_no_pause},
        {"metadata_events_and_pull", metadata_events_and_pull},
        {"cover_art_events_and_pull", cover_art_events_and_pull},
        {"progress_events", progress_events},
        {"volume_and_mute_in_the_core", volume_and_mute_in_the_core},
        {"av_offset_is_live", av_offset_is_live},
        {"video_follows_the_clock_while_audio_plays", video_follows_the_clock_while_audio_plays},
        {"untimed_sink_keeps_submit", untimed_sink_keeps_submit},
        {"stop_during_start", stop_during_start},
        {"audio_stopped_survives_a_full_queue", audio_stopped_survives_a_full_queue},
        {"threads_play_together", threads_play_together},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
