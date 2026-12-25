/*
 * Moonie AirCast native core: the engine (aircast.h API) and the hooks the protocol backend calls.
 *
 * Threads: the backend calls the hooks from its own threads; one dispatcher thread delivers every event to the
 * platform's sink, in order; one housekeeping thread runs ac_engine_tick (watchdog, PIN expiry, deferred
 * disconnects). Locks: `mu` guards the engine state, `video_mu` guards the video state and every call to the
 * video sink. No platform port is called with `mu` held, except the event queue which has its own lock.
 *
 * Clearing: every way video can end (video reset, takeover, last connection closed, connection reset, mirroring
 * stopped, no-frame-no-feedback watchdog, local disconnect, engine stop) goes through video_clear, which calls
 * stop_and_clear and emits AC_EV_VIDEO_STOPPED exactly once per video stream, whatever the order and number of
 * the backend's own callbacks.
 *
 * Audio: `audio_mu` guards the audio session (decoder, pipeline, PCM output), the track information and
 * every call to the audio ports, except the PCM output's pulls, which read the pipeline alone on the output's own
 * thread (the output is stopped before the pipeline goes). The same ways that end video end the audio session
 * through audio_clear, which emits AC_EV_AUDIO_STOPPED exactly once per session; an audio-only stream also has its
 * own watchdog (no packet and no feedback, unless the sender paused).
 *
 * Lock order: audio_mu or video_mu may be held while mu is taken, never the other way round, and neither is
 * taken while the other is held; the media clock's own lock is innermost.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "ac_alac.h"
#include "ac_audio_pipeline.h"
#include "ac_device_id.h"
#include "ac_dmap.h"
#include "ac_internal.h"
#include "ac_pin.h"
#include "ac_queue.h"
#include "ac_store_file.h"

#define MAX_PENDING_ASK 8
#define MAX_REJECT_SEEN 16
#define REJECT_QUIET_MS 30000 /* one CLIENT_REJECTED per key and reason in this window */
#define MAX_MDNS 8
#define REGTYPE_MAX 64

typedef struct pending_ask {
    bool used;
    uint32_t id;
    bool decided;
    bool answer;
} pending_ask;

/* A recent CLIENT_REJECTED, by the key (or device id) it was for: the same refusal is not repeated at once. */
typedef struct reject_seen {
    char who[AC_PUBKEY_B64_MAX];
    int32_t reason;
    int64_t at_ms;
    bool used;
} reject_seen;

typedef struct mdns_reg {
    bool used;
    uint32_t token;
    char regtype[REGTYPE_MAX];
    char name[AC_NAME_MAX];
} mdns_reg;

struct ac_engine {
    /* Configuration (own copies of every string). */
    ac_config cfg;
    char name[AC_NAME_MAX];
    char device_id[AC_DEVICE_ID_MAX];
    char *keyfile_path;
    char *store_path;

    ac_event_sink events;
    ac_mdns_port mdns;       /* the platform's */
    ac_mdns_port mdns_proxy; /* the engine's, bound to the dns_sd shim */
    ac_video_sink video;     /* own copy; appended members a smaller port lacks are NULL */
    ac_audio_decoder audio_decoder; /* own copy, all NULL when none was given */
    ac_pcm_output pcm;       /* own copy, all NULL when none was given */
    const ac_policy *policy;
    const ac_store *store;
    ac_file_store *own_store;

    ac_backend backend;
    bool has_backend;
    ac_clock clock;
    ac_rng rng;
    uint32_t ask_timeout_ms;

    pthread_mutex_t mu;
    bool running;
    void *bh; /* backend handle */
    /*
     * Lifecycle guards, under mu. ac_start sets starting while backend.start runs; ac_stop sets stopping while it
     * tears the backend down. bh_calls counts backend calls that use bh outside mu (disconnect, republish): ac_stop
     * waits for them before backend.stop frees the handle. life_cv is signalled whenever one of the three changes.
     */
    bool starting;
    bool stopping;
    int bh_calls;
    pthread_cond_t life_cv;
    uint16_t http_port;
    int conns;
    int32_t session; /* current client session, AC_SESSION_NONE when none */
    int32_t last_session;
    char client_name[AC_NAME_MAX];
    char client_model[AC_NAME_MAX];
    char client_device_id[AC_DEVICE_ID_MAX];
    bool pending_disconnect;
    ac_pin_state pin;
    /*
     * PIN mode: the pairing whose SETUP ac_core_client_request admitted with the code (it used the code under mu),
     * which ac_core_register_client then stores, once. Empty when none. Under mu.
     */
    char pin_claim_device_id[AC_DEVICE_ID_MAX];
    char pin_claim_pubkey[AC_PUBKEY_B64_MAX];
    uint32_t next_request;
    pending_ask asks[MAX_PENDING_ASK];
    pthread_cond_t ask_cv; /* signalled by ac_decide and ac_stop */
    reject_seen rejects[MAX_REJECT_SEEN]; /* under mu */
    bool reject_overflow_used;             /* under mu: one CLIENT_REJECTED was let past a full table */
    int64_t reject_overflow_ms;            /* under mu: when */
    mdns_reg regs[MAX_MDNS];
    bool muted;
    int32_t av_offset_ms;
    uint32_t reset_timeout_s;

    /* Video state, guarded by video_mu. */
    pthread_mutex_t video_mu;
    bool video_active;   /* the sink is configured: a clear is owed when it ends */
    bool video_started;  /* the first frame went to the sink */
    bool video_paused;   /* the client suspended the stream: the watchdog waits */
    bool video_closed;   /* ac_stop ran: no codec or frame configures the sink until the next ac_start */
    int32_t codec;       /* codec of the current stream, kept across a watchdog clear */
    uint32_t width, height;
    int64_t last_video_ms;
    int64_t last_feedback_ms; /* last POST /feedback: the client keeps the session alive with no frames */
    uint64_t frames_dropped;
    bool video_timed;    /* the last frame went with a present time: a change of mode restarts the sink's timing */

    /* The media clock shared by audio and video (its own lock; running while an audio session is open). */
    ac_media_clock media_clock;
    const ac_ns_clock *ns_clock;

    /* Audio state, guarded by audio_mu. */
    pthread_mutex_t audio_mu;
    bool audio_closed;      /* ac_stop ran: no packet opens a session until the next ac_start */
    int32_t audio_fmt;      /* ac_audio_codec of the stream set up, 0 none */
    bool audio_fmt_mirror;  /* that stream plays beside the screen */
    bool audio_failed;      /* the stream could not be played: no new try until a new format */
    ac_audio_pipeline *audio; /* the open session, NULL when none */
    int32_t audio_codec;
    bool audio_mirror;
    bool pcm_open;
    bool pcm_started;
    ac_alac *alac;          /* the core's ALAC decoder, made on first use */
    ac_audio_decoder alac_port;
    uint32_t audio_bad_run; /* consecutive packets the decoder failed */
    uint32_t audio_timeout_run; /* consecutive packets that timed out with no PCM out */
    int64_t last_audio_ms;
    bool audio_flushed;     /* a flush with no packet since */
    int64_t audio_flush_ms;
    bool audio_paused;      /* AC_EV_AUDIO_PAUSED 1 was sent */
    int64_t last_progress_emit_ms;
    float volume_gain;      /* the sender's volume, as a gain */
    double client_volume_db;
    ac_track_meta meta;
    int32_t meta_generation;
    bool meta_set;
    ac_cover cover;
    ac_progress progress;

    ac_queue queue;
    pthread_t dispatcher;
    bool dispatcher_on;

    pthread_mutex_t tick_mu;
    pthread_cond_t tick_cv;
    pthread_t ticker;
    bool ticker_on;
    bool ticker_quit;
};

/* ---- Events ------------------------------------------------------------------------------------------- */

static void emit(ac_engine *e, uint16_t type, int32_t session, int32_t i0, int32_t i1, const char *s0,
                 const char *s1) {
    ac_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.version = AC_EVENT_VERSION;
    ev.session = session;
    ev.i0 = i0;
    ev.i1 = i1;
    ac_text_copy(ev.s0, sizeof(ev.s0), s0);
    ac_text_copy(ev.s1, sizeof(ev.s1), s1);
    ac_queue_push(&e->queue, &ev);
}

static void *dispatcher_main(void *arg) {
    ac_engine *e = arg;
    ac_event ev;
    while (ac_queue_pop(&e->queue, &ev)) {
        e->events.emit(e->events.ctx, &ev);
        ac_queue_done(&e->queue);
    }
    return NULL;
}

void ac_engine_flush_events(ac_engine *e) {
    if (e) {
        ac_queue_wait_idle(&e->queue);
    }
}

uint64_t ac_engine_dropped_events(ac_engine *e) {
    return e ? ac_queue_dropped(&e->queue) : 0;
}

static int32_t current_session(ac_engine *e) {
    pthread_mutex_lock(&e->mu);
    int32_t s = e->session;
    pthread_mutex_unlock(&e->mu);
    return s;
}

/* The next client session number: 1, 2, ... INT32_MAX, then 1 again (never negative, never signed overflow).
 * Called with mu held. */
static int32_t next_session_locked(ac_engine *e) {
    e->last_session = e->last_session > 0 && e->last_session < INT32_MAX ? e->last_session + 1 : 1;
    return e->last_session;
}

/*
 * Takes the backend handle for one call made outside mu, or returns NULL when the backend is not running (or is
 * stopping). wait_start: wait for an ac_start in progress to finish first. Called with mu held; a non-NULL result
 * must be given back with bh_release once the backend call returned.
 */
static void *bh_acquire_locked(ac_engine *e, bool wait_start) {
    while (wait_start && e->starting) {
        pthread_cond_wait(&e->life_cv, &e->mu);
    }
    if (!e->has_backend || !e->running || e->starting || e->stopping || !e->bh) {
        return NULL;
    }
    e->bh_calls++;
    return e->bh;
}

static void bh_release(ac_engine *e) {
    pthread_mutex_lock(&e->mu);
    if (--e->bh_calls == 0) {
        pthread_cond_broadcast(&e->life_cv);
    }
    pthread_mutex_unlock(&e->mu);
}

/* ---- Video -------------------------------------------------------------------------------------------- */

/* Ends the current stream: one stop_and_clear and one AC_EV_VIDEO_STOPPED, only when a stream is active.
 * keep_codec: the session goes on (watchdog), so a frame arriving later configures the sink again. */
static void video_clear(ac_engine *e, int32_t reason, bool keep_codec) {
    int32_t session = current_session(e);
    pthread_mutex_lock(&e->video_mu);
    bool was_active = e->video_active;
    e->video_active = false;
    e->video_started = false;
    e->video_paused = false;
    if (!keep_codec) {
        e->codec = 0;
        e->width = 0;
        e->height = 0;
    }
    if (was_active) {
        e->video.stop_and_clear(e->video.ctx, reason);
        emit(e, AC_EV_VIDEO_STOPPED, session, reason, 0, NULL, NULL);
    }
    pthread_mutex_unlock(&e->video_mu);
}

/* Configures the sink for the current codec and size. Called with video_mu held. */
static int video_configure_locked(ac_engine *e) {
    int rc = e->video.configure(e->video.ctx, e->codec, e->width, e->height);
    if (rc == AC_OK) {
        e->video_active = true;
        e->video_started = false;
        e->video_timed = false; /* a configured decoder starts on its own timing */
        e->last_video_ms = e->clock.mono_ms(e->clock.ctx);
        int32_t dims = (int32_t) (((e->width & 0xFFFFu) << 16) | (e->height & 0xFFFFu));
        emit(e, AC_EV_VIDEO_CONFIGURED, current_session(e), e->codec, dims, NULL, NULL);
    }
    return rc;
}

int ac_core_video_codec(ac_engine *e, int32_t codec) {
    if (codec != AC_CODEC_H264 && codec != AC_CODEC_H265) {
        return AC_ERR_UNSUPPORTED;
    }
    pthread_mutex_lock(&e->video_mu);
    if (e->video_closed) {
        pthread_mutex_unlock(&e->video_mu);
        return AC_ERR_STATE; /* reported while ac_stop tears the backend down: the sink stays cleared */
    }
    e->codec = codec;
    int rc = video_configure_locked(e);
    pthread_mutex_unlock(&e->video_mu);
    if (rc != AC_OK) {
        emit(e, AC_EV_ERROR, current_session(e), rc, 0, "video decoder could not be configured", NULL);
    }
    return rc;
}

void ac_core_video_size(ac_engine *e, uint32_t width, uint32_t height) {
    pthread_mutex_lock(&e->video_mu);
    bool changed = width != e->width || height != e->height;
    e->width = width;
    e->height = height;
    if (changed && e->video_active && e->codec != 0 && !e->video_closed) {
        video_configure_locked(e); /* the client rotated or resized: the decoder follows */
    }
    pthread_mutex_unlock(&e->video_mu);
}

void ac_core_video_frame(ac_engine *e, const uint8_t *annexb, size_t len, int64_t pts_ns) {
    ac_core_video_frame_timed(e, annexb, len, pts_ns, 0, 0);
}

/*
 * Hands one frame to the sink. A sink with submit_timed always gets it that way: with the shared clock's present
 * time while an audio session runs the clock, with 0 (the sink's own timing) otherwise. Each switch between
 * the two marks the unit AC_UNIT_DISCONTINUITY, so the sink forgets the timing of the other mode. Called with
 * video_mu held.
 */
static void video_submit_locked(ac_engine *e, const uint8_t *annexb, size_t len, int64_t pts_ns, int64_t remote_ns,
                                int64_t local_ns, uint32_t unit_flags) {
    if (!e->video.submit_timed) {
        e->video.submit(e->video.ctx, annexb, len, pts_ns);
        return;
    }
    uint32_t clock_flags = 0;
    int64_t present = remote_ns != 0
                          ? ac_media_clock_present_ns(&e->media_clock, AC_MEDIA_VIDEO, remote_ns, local_ns, &clock_flags)
                          : 0;
    bool timed = present != 0;
    ac_media_unit unit;
    memset(&unit, 0, sizeof(unit));
    unit.size = sizeof(unit);
    unit.data = annexb;
    unit.len = len;
    unit.pts_ns = pts_ns;
    unit.present_ns = present;
    unit.flags = unit_flags;
    if ((clock_flags & AC_MEDIA_DISCONTINUITY) || timed != e->video_timed) {
        unit.flags |= AC_UNIT_DISCONTINUITY;
    }
    e->video_timed = timed;
    e->video.submit_timed(e->video.ctx, &unit);
}

void ac_core_video_frame_timed(ac_engine *e, const uint8_t *annexb, size_t len, int64_t pts_ns, int64_t remote_ns,
                               int64_t local_ns) {
    if (!annexb || len == 0) {
        return;
    }
    pthread_mutex_lock(&e->video_mu);
    if (!e->video_active && e->codec != 0 && !e->video_closed) {
        video_configure_locked(e); /* frames came back after the watchdog cleared the screen */
    }
    if (!e->video_active) {
        e->frames_dropped++;
        pthread_mutex_unlock(&e->video_mu);
        return;
    }
    uint32_t unit_flags = 0;
    e->last_video_ms = e->clock.mono_ms(e->clock.ctx);
    video_submit_locked(e, annexb, len, pts_ns, remote_ns, local_ns, unit_flags);
    if (!e->video_started) {
        e->video_started = true;
        emit(e, AC_EV_VIDEO_STARTED, current_session(e), 0, 0, NULL, NULL);
    }
    pthread_mutex_unlock(&e->video_mu);
}

void ac_core_conn_feedback(ac_engine *e) {
    pthread_mutex_lock(&e->video_mu);
    e->last_feedback_ms = e->clock.mono_ms(e->clock.ctx);
    pthread_mutex_unlock(&e->video_mu);
}

void ac_core_video_pause(ac_engine *e) {
    pthread_mutex_lock(&e->video_mu);
    e->video_paused = true;
    pthread_mutex_unlock(&e->video_mu);
}

void ac_core_video_resume(ac_engine *e) {
    pthread_mutex_lock(&e->video_mu);
    e->video_paused = false;
    e->last_video_ms = e->clock.mono_ms(e->clock.ctx);
    pthread_mutex_unlock(&e->video_mu);
}

void ac_core_video_flush(ac_engine *e) {
    pthread_mutex_lock(&e->video_mu);
    if (e->video_active) {
        e->video.flush(e->video.ctx);
    }
    pthread_mutex_unlock(&e->video_mu);
}


/* ---- Audio -------------------------------------------------------------------------------------------- */

static int64_t mono_now_ns(ac_engine *e) {
    return e->ns_clock->mono_ns(e->ns_clock->ctx);
}

/* Forgets the track's text, image and progress, telling the platform of each one that was there. Called with
 * audio_mu held. */
static void track_clear_locked(ac_engine *e, int32_t session) {
    if (e->meta_set) {
        memset(&e->meta, 0, sizeof(e->meta));
        e->meta.duration_ms = -1;
        e->meta_set = false;
        e->meta_generation++;
        emit(e, AC_EV_AUDIO_METADATA, session, e->meta_generation, 0, NULL, NULL);
    }
    if (e->cover.len > 0 && ac_cover_set(&e->cover, NULL, 0) == AC_OK) {
        emit(e, AC_EV_COVER_ART, session, 0, e->cover.generation, NULL, NULL);
    }
    memset(&e->progress, 0, sizeof(e->progress));
}

/*
 * Ends the audio session: the output stops and is released, then the pipeline and its decoder, the media clock
 * stops (video goes back to its own timing) and AC_EV_AUDIO_STOPPED goes out, once, only when a session was open.
 * keep_format: the stream goes on (watchdog), so a later packet opens a session again. The track's information
 * is cleared in every case. Called with audio_mu held.
 */
static void audio_clear_locked(ac_engine *e, int32_t reason, bool keep_format) {
    int32_t session = current_session(e);
    if (e->audio) {
        if (e->pcm_started) {
            e->pcm.stop(e->pcm.ctx);
        }
        if (e->pcm_open) {
            e->pcm.close(e->pcm.ctx);
        }
        ac_audio_pipeline_destroy(e->audio); /* the output pulls no more: safe to free */
        e->audio = NULL;
        e->pcm_open = false;
        e->pcm_started = false;
        ac_media_clock_stop(&e->media_clock);
        emit(e, AC_EV_AUDIO_STOPPED, session, reason, 0, NULL, NULL);
    }
    e->audio_bad_run = 0;
    e->audio_timeout_run = 0;
    e->audio_flushed = false;
    e->audio_paused = false;
    if (!keep_format) {
        e->audio_fmt = 0;
        e->audio_fmt_mirror = false;
        e->audio_failed = false;
    }
    track_clear_locked(e, session);
}

static void audio_clear(ac_engine *e, int32_t reason, bool keep_format) {
    pthread_mutex_lock(&e->audio_mu);
    audio_clear_locked(e, reason, keep_format);
    pthread_mutex_unlock(&e->audio_mu);
}

/* Ends an audio session that plays beside the screen (an audio-only one is not tied to the mirror). */
static void audio_clear_mirror(ac_engine *e, int32_t reason) {
    pthread_mutex_lock(&e->audio_mu);
    if (e->audio ? e->audio_mirror : e->audio_fmt_mirror) {
        audio_clear_locked(e, reason, false);
    }
    pthread_mutex_unlock(&e->audio_mu);
}

/* The decoder port for codec, or NULL when this build or platform cannot decode it. Called with audio_mu held. */
static const ac_audio_decoder *audio_decoder_for(ac_engine *e, int32_t codec) {
    if (codec == AC_AUDIO_ALAC) {
        if (!e->alac) {
            e->alac = ac_alac_create();
            if (!e->alac) {
                return NULL;
            }
            ac_alac_port(e->alac, &e->alac_port);
        }
        return &e->alac_port;
    }
    if ((codec == AC_AUDIO_AAC_LC || codec == AC_AUDIO_AAC_ELD) && ac_engine_has(e, AC_OPT_AUDIO_DECODER)) {
        return &e->audio_decoder;
    }
    return NULL;
}

/*
 * Opens a session for the stream set up: the media clock starts with the mode's budget, the pipeline opens the
 * decoder, the output opens on the pipeline's pull and starts, at the volume and mute already set. On any failure
 * everything opened so far is released, an AC_EV_ERROR says why and the stream is not tried again until a new
 * format. Called with audio_mu held. Returns whether a session is open.
 */
static bool audio_open_locked(ac_engine *e, int32_t session) {
    int32_t codec = e->audio_fmt;
    bool mirror = e->audio_fmt_mirror;
    const ac_audio_decoder *decoder = audio_decoder_for(e, codec);
    if (!decoder) {
        e->audio_failed = true;
        emit(e, AC_EV_ERROR, session, AC_ERR_UNSUPPORTED, 0, "this audio format cannot be played", NULL);
        return false;
    }
    ac_media_clock_start(&e->media_clock, mirror ? AC_MEDIA_BUDGET_MIRROR_MS : AC_MEDIA_BUDGET_AUDIO_ONLY_MS);
    ac_audio_pipeline_params params;
    memset(&params, 0, sizeof(params));
    params.codec = codec;
    params.sample_rate = AC_AUDIO_RATE;
    params.channels = AC_AUDIO_CHANNELS;
    params.decoder = decoder;
    params.clock = &e->media_clock;
    params.time = e->ns_clock;
    ac_audio_pipeline *p = ac_audio_pipeline_create(&params);
    const char *failure = p ? NULL : "the audio decoder could not be opened";
    if (p) {
        ac_gain *gain = ac_audio_pipeline_gain(p);
        ac_gain_set(gain, e->volume_gain);
        ac_gain_set_muted(gain, ac_engine_muted(e));
        ac_gain_settle(gain);
        if (e->pcm.open(e->pcm.ctx, AC_AUDIO_RATE, AC_AUDIO_CHANNELS, ac_audio_pipeline_pull, p) != AC_OK) {
            failure = "the audio output could not be opened";
        } else if (e->pcm.start(e->pcm.ctx) != AC_OK) {
            e->pcm.close(e->pcm.ctx);
            failure = "the audio output could not be started";
        }
    }
    if (failure) {
        ac_audio_pipeline_destroy(p);
        ac_media_clock_stop(&e->media_clock);
        e->audio_failed = true;
        emit(e, AC_EV_ERROR, session, AC_ERR_IO, 0, failure, NULL);
        return false;
    }
    e->audio = p;
    e->audio_codec = codec;
    e->audio_mirror = mirror;
    e->pcm_open = true;
    e->pcm_started = true;
    e->audio_bad_run = 0;
    e->audio_timeout_run = 0;
    e->audio_flushed = false;
    e->audio_paused = false;
    e->last_audio_ms = e->clock.mono_ms(e->clock.ctx);
    e->last_progress_emit_ms = e->last_audio_ms;
    emit(e, AC_EV_AUDIO_STARTED, session, codec, mirror ? 1 : 0, NULL, NULL);
    return true;
}

static bool audio_codec_valid(int32_t codec) {
    return codec == AC_AUDIO_ALAC || codec == AC_AUDIO_AAC_LC || codec == AC_AUDIO_AAC_ELD;
}

void ac_core_audio_format(ac_engine *e, int32_t codec, bool mirroring) {
    pthread_mutex_lock(&e->audio_mu);
    if (!e->audio_closed) {
        bool same = e->audio && e->audio_codec == codec && e->audio_mirror == mirroring;
        if (!same) {
            audio_clear_locked(e, AC_STOP_MIRROR_STOPPED, false); /* a new stream replaces the open one */
            e->audio_fmt = audio_codec_valid(codec) ? codec : 0;
            e->audio_fmt_mirror = mirroring;
        }
    }
    pthread_mutex_unlock(&e->audio_mu);
}

void ac_core_audio_packet(ac_engine *e, int32_t codec, const uint8_t *data, size_t len, int64_t remote_ns,
                          int64_t local_ns) {
    if (!data || len == 0 || !ac_engine_has(e, AC_OPT_PCM)) {
        return; /* no output: this platform plays no audio */
    }
    int32_t session = current_session(e);
    pthread_mutex_lock(&e->audio_mu);
    if (e->audio_closed) {
        pthread_mutex_unlock(&e->audio_mu);
        return;
    }
    if (!e->audio) {
        if (e->audio_fmt == 0 && audio_codec_valid(codec)) {
            e->audio_fmt = codec; /* no SETUP format seen: the unit's own type, audio only */
            e->audio_fmt_mirror = false;
        }
        if (e->audio_fmt == 0 || e->audio_failed || !audio_open_locked(e, session)) {
            pthread_mutex_unlock(&e->audio_mu);
            return;
        }
    }
    e->last_audio_ms = e->clock.mono_ms(e->clock.ctx);
    e->audio_flushed = false;
    if (e->audio_paused) {
        e->audio_paused = false;
        e->progress.set_ns = mono_now_ns(e); /* the frozen position plays on from here */
        emit(e, AC_EV_AUDIO_PAUSED, session, 0, 0, NULL, NULL);
    }
    uint64_t errors = ac_audio_pipeline_decode_errors(e->audio);
    uint64_t decoded = ac_audio_pipeline_decoded_units(e->audio);
    int rc = ac_audio_pipeline_push_packet(e->audio, data, len, remote_ns, local_ns);
    bool pcm_out = ac_audio_pipeline_decoded_units(e->audio) != decoded;
    const char *failed = NULL;
    if (ac_audio_pipeline_decode_errors(e->audio) != errors) {
        if (++e->audio_bad_run >= AC_AUDIO_DECODER_MAX_ERRORS) {
            failed = "audio stopped: the decoder failed on every recent packet";
        }
    } else if (rc != AC_ERR_TIMEOUT) {
        e->audio_bad_run = 0; /* a timeout (no decoder input buffer) proves nothing either way: the run stays */
    }
    /* Timeouts have a run of their own, far longer, so a decoder that never takes input again still ends. PCM out
     * or a unit taken in (AC_OK, priming included) proves the decoder alive and ends that run. */
    if (pcm_out || rc == AC_OK) {
        e->audio_timeout_run = 0;
    } else if (rc == AC_ERR_TIMEOUT && !failed && ++e->audio_timeout_run >= AC_AUDIO_DECODER_MAX_TIMEOUTS) {
        failed = "audio stopped: the decoder took no input for a long run of packets";
    }
    if (failed) {
        ac_core_log(e, AC_LOG_WARN, failed);
        audio_clear_locked(e, AC_STOP_AUDIO_DECODER, true);
        e->audio_failed = true; /* this stream is not tried again; a new format is */
    }
    pthread_mutex_unlock(&e->audio_mu);
}

void ac_core_audio_flush(ac_engine *e) {
    pthread_mutex_lock(&e->audio_mu);
    if (e->audio) {
        ac_audio_pipeline_flush(e->audio);
        if (!e->audio_flushed) {
            e->audio_flushed = true;
            e->audio_flush_ms = e->clock.mono_ms(e->clock.ctx);
        }
    }
    pthread_mutex_unlock(&e->audio_mu);
}

void ac_core_audio_volume(ac_engine *e, float airplay_db) {
    float gain = 1.0f;
    if (ac_volume_from_airplay(airplay_db, AC_VOLUME_DB_LOW, AC_VOLUME_DB_HIGH, &gain, NULL) != AC_OK) {
        return; /* out of range: the previous volume stays */
    }
    pthread_mutex_lock(&e->audio_mu);
    e->volume_gain = gain;
    e->client_volume_db = airplay_db;
    if (e->audio) {
        ac_gain_set(ac_audio_pipeline_gain(e->audio), gain);
    }
    pthread_mutex_unlock(&e->audio_mu);
}

double ac_core_audio_client_volume(ac_engine *e) {
    pthread_mutex_lock(&e->audio_mu);
    double v = e->client_volume_db;
    pthread_mutex_unlock(&e->audio_mu);
    return v;
}

void ac_core_audio_metadata(ac_engine *e, const uint8_t *dmap, size_t len) {
    ac_track_meta meta;
    if (ac_dmap_parse(dmap, len, &meta) != AC_OK) {
        ac_core_log(e, AC_LOG_WARN, "audio: malformed track metadata ignored");
        return;
    }
    int32_t session = current_session(e);
    pthread_mutex_lock(&e->audio_mu);
    /* Only a change moves the generation: senders repeat the same track, and an empty one is no track. */
    bool same = strcmp(meta.title, e->meta.title) == 0 && strcmp(meta.artist, e->meta.artist) == 0 &&
                strcmp(meta.album, e->meta.album) == 0 && meta.duration_ms == e->meta.duration_ms;
    if (!e->audio_closed && !same) {
        e->meta = meta;
        e->meta_set = meta.title[0] || meta.artist[0] || meta.album[0] || meta.duration_ms >= 0;
        e->meta_generation++;
        emit(e, AC_EV_AUDIO_METADATA, session, e->meta_generation, 0, meta.title, meta.artist);
    }
    pthread_mutex_unlock(&e->audio_mu);
}

void ac_core_audio_cover(ac_engine *e, const uint8_t *image, size_t len) {
    int32_t session = current_session(e);
    pthread_mutex_lock(&e->audio_mu);
    if (!e->audio_closed) {
        if (len == 0 && e->cover.len == 0) {
            /* still no image: nothing changes */
        } else if (ac_cover_set(&e->cover, len ? image : NULL, len) == AC_OK) {
            emit(e, AC_EV_COVER_ART, session, (int32_t) e->cover.len, e->cover.generation, NULL, NULL);
        } else {
            ac_core_log(e, AC_LOG_WARN, "audio: cover image ignored (too large or out of memory)");
        }
    }
    pthread_mutex_unlock(&e->audio_mu);
}

/* Sends the track's position now (extrapolated while playing). Called with audio_mu held. */
static void emit_progress_locked(ac_engine *e, int32_t session, int64_t now_ms) {
    int64_t pos = ac_progress_position_ms(&e->progress, mono_now_ns(e), !e->audio_paused);
    if (pos < 0) {
        return;
    }
    int64_t dur = e->progress.duration_ms;
    pos = pos > INT32_MAX ? INT32_MAX : pos;
    dur = dur > INT32_MAX ? INT32_MAX : dur < 0 ? 0 : dur;
    e->last_progress_emit_ms = now_ms;
    emit(e, AC_EV_AUDIO_PROGRESS, session, (int32_t) pos, (int32_t) dur, NULL, NULL);
}

void ac_core_audio_progress(ac_engine *e, uint32_t start, uint32_t current, uint32_t end) {
    int32_t session = current_session(e);
    pthread_mutex_lock(&e->audio_mu);
    if (!e->audio_closed &&
        ac_progress_set(&e->progress, start, current, end, AC_AUDIO_RATE, mono_now_ns(e)) == AC_OK) {
        emit_progress_locked(e, session, e->clock.mono_ms(e->clock.ctx));
    }
    pthread_mutex_unlock(&e->audio_mu);
}

void ac_core_audio_stop(ac_engine *e) {
    audio_clear(e, AC_STOP_MIRROR_STOPPED, false);
}

/*
 * The audio housekeeping, every tick. Audio only: a flush followed by AC_AUDIO_PAUSE_MS without a packet is a
 * pause (AC_EV_AUDIO_PAUSED 1, the progress freezes); while playing, the progress goes out every
 * AC_AUDIO_PROGRESS_MS. The watchdog (every mode): a session with neither a packet nor the client's feedback for
 * the reset timeout ends with AC_STOP_WATCHDOG, unless it is paused: a paused sender may send nothing at all, so a
 * paused session holds until its connection closes.
 */
static void audio_tick(ac_engine *e, int64_t now, uint32_t timeout_s, int64_t feedback_ms) {
    int32_t session = current_session(e);
    pthread_mutex_lock(&e->audio_mu);
    if (e->audio && !e->audio_mirror) {
        if (e->audio_flushed && !e->audio_paused && now - e->audio_flush_ms >= AC_AUDIO_PAUSE_MS) {
            ac_progress_rebase(&e->progress, mono_now_ns(e));
            e->audio_paused = true;
            emit(e, AC_EV_AUDIO_PAUSED, session, 1, 0, NULL, NULL);
            emit_progress_locked(e, session, now);
        } else if (!e->audio_paused && now - e->last_progress_emit_ms >= AC_AUDIO_PROGRESS_MS) {
            emit_progress_locked(e, session, now);
        }
    }
    if (e->audio && timeout_s > 0 && !e->audio_paused) {
        int64_t alive = e->last_audio_ms > feedback_ms ? e->last_audio_ms : feedback_ms;
        if (now - alive >= (int64_t) timeout_s * 1000) {
            audio_clear_locked(e, AC_STOP_WATCHDOG, true);
        }
    }
    pthread_mutex_unlock(&e->audio_mu);
}

int32_t ac_core_audio_copy_metadata(ac_engine *e, char *title, char *artist, char *album, size_t cap) {
    pthread_mutex_lock(&e->audio_mu);
    if (cap > 0) {
        ac_text_copy(title, cap, e->meta.title);
        ac_text_copy(artist, cap, e->meta.artist);
        ac_text_copy(album, cap, e->meta.album);
    }
    int32_t generation = e->meta_generation;
    pthread_mutex_unlock(&e->audio_mu);
    return generation;
}

int32_t ac_core_audio_copy_cover(ac_engine *e, uint8_t *out, size_t cap, size_t *len) {
    pthread_mutex_lock(&e->audio_mu);
    int32_t rc = ac_cover_copy(&e->cover, out, cap, len);
    pthread_mutex_unlock(&e->audio_mu);
    return rc;
}

int ac_core_audio_stats(ac_engine *e, ac_audio_stats *out) {
    pthread_mutex_lock(&e->audio_mu);
    int rc = AC_ERR_NOT_FOUND;
    if (e->audio) {
        ac_audio_pipeline_stats(e->audio, out);
        rc = AC_OK;
    }
    pthread_mutex_unlock(&e->audio_mu);
    return rc;
}

/* ---- Resets ------------------------------------------------------------------------------------------- */

void ac_core_reset(ac_engine *e, ac_reset_kind kind) {
    switch (kind) {
    case AC_RESET_NOHOLD:
        video_clear(e, AC_STOP_TAKEOVER, false);
        audio_clear(e, AC_STOP_TAKEOVER, false);
        break;
    case AC_RESET_RTP_SHUTDOWN:
        video_clear(e, AC_STOP_VIDEO_RESET, false);
        audio_clear(e, AC_STOP_VIDEO_RESET, false);
        break;
    case AC_RESET_NONE:
        break;
    }
}

void ac_core_mirror_running(ac_engine *e, bool running) {
    if (!running) {
        video_clear(e, AC_STOP_MIRROR_STOPPED, false);
        audio_clear_mirror(e, AC_STOP_MIRROR_STOPPED);
    }
}

static void wake_ticker(ac_engine *e) {
    pthread_mutex_lock(&e->tick_mu);
    pthread_cond_signal(&e->tick_cv);
    pthread_mutex_unlock(&e->tick_mu);
}

void ac_core_conn_reset(ac_engine *e, int reason) {
    (void) reason;
    video_clear(e, AC_STOP_CONN_RESET, false);
    audio_clear(e, AC_STOP_CONN_RESET, false);
    /* The backend called from its own thread: drop the connections from the housekeeping thread instead. */
    pthread_mutex_lock(&e->mu);
    e->pending_disconnect = e->running;
    pthread_mutex_unlock(&e->mu);
    wake_ticker(e);
}

/* ---- Connections -------------------------------------------------------------------------------------- */

static void emit_pin_step(ac_engine *e, const ac_pin_step *st, const char *client) {
    int32_t s = e->session;
    switch (st->outcome) {
    case AC_PIN_SHOW:
        emit(e, AC_EV_PIN_SHOWN, s, st->code, (int32_t) st->wrong, client, NULL);
        break;
    case AC_PIN_CLEAR:
        emit(e, AC_EV_PIN_CLEARED, s, 0, 0, NULL, NULL);
        break;
    case AC_PIN_BRAKED:
    case AC_PIN_WRONG:
        if (st->was_shown) {
            emit(e, AC_EV_PIN_CLEARED, s, 0, 0, NULL, NULL);
        }
        /* i1 tells the brake (1: no code until it ends) from one wrong code (0: the next request shows a new one) */
        emit(e, AC_EV_CLIENT_REJECTED, s, AC_REJECT_WRONG_PIN, st->outcome == AC_PIN_BRAKED ? 1 : 0, client, NULL);
        break;
    case AC_PIN_NONE:
        break;
    }
}

/* Called with mu held. */
static void apply_pin_step(ac_engine *e, const ac_pin_step *st) {
    if (st->set_code && e->has_backend && e->bh) {
        /* the lib holds a code only while it is on screen */
        uint16_t code = st->outcome == AC_PIN_SHOW ? st->code : (uint16_t) AC_BACKEND_NO_PIN;
        e->backend.set_pin(e->backend.ctx, e->bh, code);
    }
    emit_pin_step(e, st, NULL);
}

void ac_core_conn_init(ac_engine *e) {
    pthread_mutex_lock(&e->mu);
    e->conns++;
    pthread_mutex_unlock(&e->mu);
}

void ac_core_conn_destroy(ac_engine *e) {
    pthread_mutex_lock(&e->mu);
    if (e->conns > 0) {
        e->conns--;
    }
    /*
     * The one-use claim of a PIN pairing lives from its SETUP's ac_core_client_request to that SETUP's
     * register_client, both called by the lib's HTTP thread inside one SETUP handler, so no connection closes in
     * between. A claim still here when any connection closes is one whose register_client never came (lib/ skips
     * it when the SETUP names no device): it goes, so it cannot store that key later.
     */
    e->pin_claim_pubkey[0] = e->pin_claim_device_id[0] = '\0';
    bool last = e->conns == 0;
    pthread_mutex_unlock(&e->mu);
    if (!last) {
        return;
    }
    video_clear(e, AC_STOP_CONN_DESTROY, false);
    audio_clear(e, AC_STOP_CONN_DESTROY, false);
    pthread_mutex_lock(&e->mu);
    /*
     * A code on screen stays: a Mac closes the pair-pin-start connection at once and sends the typed code on a new
     * one. The code goes when it is used, expires (ac_pin_tick) or is asked for again (counted as a wrong entry).
     */
    if (e->session != AC_SESSION_NONE) {
        emit(e, AC_EV_CONN_CLOSED, e->session, 0, 0, NULL, NULL);
        e->session = AC_SESSION_NONE;
        e->client_name[0] = e->client_model[0] = e->client_device_id[0] = '\0';
    }
    pthread_mutex_unlock(&e->mu);
}

/* ---- Store lookups ------------------------------------------------------------------------------------ */

/* Finds the record for device_id, or for pubkey when device_id is NULL. */
static bool store_find(ac_engine *e, const char *device_id, const char *pubkey, ac_paired_device *out) {
    size_t total = 0;
    if (e->store->list(e->store->ctx, NULL, 0, &total) != AC_OK || total == 0) {
        return false;
    }
    ac_paired_device *all = calloc(total, sizeof(*all));
    if (!all) {
        return false;
    }
    size_t count = 0;
    bool found = false;
    if (e->store->list(e->store->ctx, all, total, &count) == AC_OK) {
        if (count > total) {
            count = total;
        }
        for (size_t i = 0; i < count && !found; i++) {
            if ((device_id && strcmp(all[i].device_id, device_id) == 0) ||
                (!device_id && pubkey && strcmp(all[i].pubkey_b64, pubkey) == 0)) {
                *out = all[i];
                found = true;
            }
        }
    }
    free(all);
    return found;
}

/* Whether any record holds pubkey, and whether one of those is blocked. */
static bool store_key_known(ac_engine *e, const char *pubkey, bool *blocked) {
    *blocked = false;
    size_t total = 0;
    if (!pubkey || e->store->list(e->store->ctx, NULL, 0, &total) != AC_OK || total == 0) {
        return false;
    }
    ac_paired_device *all = calloc(total, sizeof(*all));
    if (!all) {
        return false;
    }
    size_t count = 0;
    bool known = false;
    if (e->store->list(e->store->ctx, all, total, &count) == AC_OK) {
        for (size_t i = 0; i < count && i < total; i++) {
            if (strcmp(all[i].pubkey_b64, pubkey) == 0) {
                known = true;
                *blocked = *blocked || all[i].blocked;
            }
        }
    }
    free(all);
    return known;
}

static bool expired(const ac_paired_device *d, int64_t now_s) {
    return d->expires_at != 0 && now_s >= d->expires_at;
}

/* The expiry of a pairing last used at now_s: pair_expiry_days from that use, 0 (never) when the setting is 0. */
static int64_t expiry_from(ac_engine *e, int64_t now_s) {
    pthread_mutex_lock(&e->mu);
    uint32_t days = e->cfg.pair_expiry_days;
    pthread_mutex_unlock(&e->mu);
    return days ? now_s + (int64_t) days * 86400 : 0;
}

/*
 * A known, valid pairing was just used to admit a connection: its expiry moves to pair_expiry_days after this
 * use, so a device only has to pair again after that long without use. paired_at keeps the pairing time. The
 * record is written back through add (an update for a known device id), then touch tells the store of the use.
 */
static void record_use(ac_engine *e, const ac_paired_device *known, int64_t now_s) {
    ac_paired_device d = *known;
    d.size = sizeof(d);
    d.expires_at = expiry_from(e, now_s);
    if (d.expires_at != known->expires_at) {
        e->store->add(e->store->ctx, &d);
    }
    e->store->touch(e->store->ctx, d.device_id, now_s);
}

/*
 * Emits CLIENT_REJECTED unless the same refusal (reason) for the same key, or device id when there is no key, was
 * emitted less than REJECT_QUIET_MS ago: a client replaying a blocked or expired key cannot flood the event queue,
 * and the owner still sees each device that is refused. The table keeps MAX_REJECT_SEEN refusals; one is replaced
 * only once its quiet window is over, so replaying more keys than the table holds cannot evict a key before it
 * comes back. A refusal that finds the table full of quiet entries is emitted only through one shared allowance
 * of one event per REJECT_QUIET_MS: whatever the number of keys, at most MAX_REJECT_SEEN + 1 events per window.
 */
static void emit_rejected(ac_engine *e, int32_t reason, const char *who, const char *name, const char *device_id) {
    pthread_mutex_lock(&e->mu);
    int64_t now = e->clock.mono_ms(e->clock.ctx);
    int32_t session = e->session;
    bool emit_it = true;
    if (who && *who) {
        reject_seen *slot = NULL;
        reject_seen *oldest = NULL;
        bool found = false;
        for (int i = 0; i < MAX_REJECT_SEEN; i++) {
            reject_seen *r = &e->rejects[i];
            if (r->used && r->reason == reason && strncmp(r->who, who, sizeof(r->who) - 1) == 0) {
                slot = r;
                found = true;
                break;
            }
            if (!r->used) {
                if (!slot) {
                    slot = r;
                }
            } else if (!oldest || r->at_ms < oldest->at_ms) {
                oldest = r;
            }
        }
        if (found) {
            emit_it = now - slot->at_ms >= REJECT_QUIET_MS;
        } else if (!slot && oldest && now - oldest->at_ms >= REJECT_QUIET_MS) {
            slot = oldest; /* its window is over: it may go */
        }
        if (!slot) {
            emit_it = !e->reject_overflow_used || now - e->reject_overflow_ms >= REJECT_QUIET_MS;
            if (emit_it) {
                e->reject_overflow_used = true;
                e->reject_overflow_ms = now;
            }
        } else if (emit_it) {
            slot->used = true;
            slot->reason = reason;
            slot->at_ms = now;
            ac_text_copy(slot->who, sizeof(slot->who), who);
        }
    }
    pthread_mutex_unlock(&e->mu);
    if (emit_it) {
        emit(e, AC_EV_CLIENT_REJECTED, session, reason, 0, name, device_id);
    }
}

/* ---- Hooks for pairing and admission ------------------------------------------------------------------ */

void ac_core_display_pin(ac_engine *e) {
    pthread_mutex_lock(&e->mu);
    if (e->running && e->cfg.access_mode == AC_ACCESS_PIN) {
        ac_pin_step st = ac_pin_request(&e->pin, &e->rng, e->clock.mono_ms(e->clock.ctx));
        apply_pin_step(e, &st);
    }
    pthread_mutex_unlock(&e->mu);
}

void ac_core_pin_entry_failed(ac_engine *e) {
    pthread_mutex_lock(&e->mu);
    if (e->running && e->cfg.access_mode == AC_ACCESS_PIN) {
        ac_pin_step st = ac_pin_wrong(&e->pin, &e->rng, e->clock.mono_ms(e->clock.ctx));
        apply_pin_step(e, &st);
    }
    pthread_mutex_unlock(&e->mu);
}

/*
 * pair-verify step 1: is this key a paired one? Called before the client proved it holds the key (step 2 checks
 * its signature), so this is no use of the pairing: the use is recorded once SETUP comes with the key proved
 * (ac_core_client_request). Anyone may replay a public key here.
 */
bool ac_core_check_register(ac_engine *e, const char *pubkey_b64) {
    if (!pubkey_b64) {
        return false;
    }
    ac_paired_device d;
    if (!store_find(e, NULL, pubkey_b64, &d)) {
        return false; /* unknown key: the client pairs with a PIN */
    }
    int64_t now = e->clock.wall_s(e->clock.ctx);
    if (d.blocked) {
        emit_rejected(e, AC_REJECT_BLOCKED, pubkey_b64, d.name, d.device_id);
        return false;
    }
    if (expired(&d, now)) {
        emit_rejected(e, AC_REJECT_EXPIRED, pubkey_b64, d.name, d.device_id);
        return false;
    }
    return e->store->check(e->store->ctx, d.device_id, pubkey_b64, now) == AC_OK;
}

/*
 * The lib paired a key with the PIN (pair-setup-pin on the client's connection) and the client set up a session
 * as that device id. In PIN mode the pairing is stored only when ac_core_client_request admitted that SETUP with
 * the code (the claim it left, used once): a code cancelled or expired after the lib checked it pairs nothing. A
 * device id already stored with another key is paired again only in PIN mode, where that pairing took the code on
 * screen: elsewhere a stored pairing is never replaced (its key is what keeps the device known, or blocked).
 */
void ac_core_register_client(ac_engine *e, const char *device_id, const char *pubkey_b64, const char *name) {
    if (!device_id || !*device_id || !pubkey_b64 || !*pubkey_b64) {
        return;
    }
    pthread_mutex_lock(&e->mu);
    bool pin_mode = e->cfg.access_mode == AC_ACCESS_PIN;
    /*
     * PIN mode: only the pairing whose SETUP took the code is stored (one claim, used once). A code cancelled or
     * expired between the lib's check and SETUP left no claim: ac_core_client_request refused that SETUP.
     */
    bool claimed = pin_mode && e->running && strcmp(e->pin_claim_pubkey, pubkey_b64) == 0 &&
                   strcmp(e->pin_claim_device_id, device_id) == 0;
    if (claimed) {
        e->pin_claim_pubkey[0] = e->pin_claim_device_id[0] = '\0';
    }
    pthread_mutex_unlock(&e->mu);
    if (pin_mode && !claimed) {
        ac_core_log(e, AC_LOG_WARN, "pairing refused: no code was taken for this key");
        return;
    }
    ac_paired_device old;
    if (!pin_mode && store_find(e, device_id, NULL, &old) && strcmp(old.pubkey_b64, pubkey_b64) != 0) {
        ac_core_log(e, AC_LOG_WARN, "pairing refused: the device id is paired with another key");
        return;
    }
    ac_paired_device d;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    ac_text_copy(d.device_id, sizeof(d.device_id), device_id);
    ac_text_copy(d.pubkey_b64, sizeof(d.pubkey_b64), pubkey_b64);
    ac_text_copy(d.name, sizeof(d.name), name);
    d.paired_at = e->clock.wall_s(e->clock.ctx);
    d.expires_at = expiry_from(e, d.paired_at); /* pairing is the first use */
    int rc = e->store->add(e->store->ctx, &d);

    pthread_mutex_lock(&e->mu);
    if (rc == AC_OK) {
        emit(e, AC_EV_CLIENT_PAIRED, e->session, 0, 0, name, device_id);
    } else {
        emit(e, AC_EV_ERROR, e->session, rc, 0, "the paired client could not be saved", NULL);
    }
    pthread_mutex_unlock(&e->mu);
}

/*
 * Access mode ASK. A client that proved a paired key (pair-verify with a stored key) is not asked. The optional
 * ac_policy hook answers first, synchronously: true admits at once. Otherwise the
 * engine emits AC_EV_ADMIT_REQUEST and blocks this connection thread until ac_decide answers or the timeout runs
 * out (a refusal). ac_stop refuses every waiting request.
 */
static bool ask(ac_engine *e, const char *device_id, const char *model, const char *name, int32_t *reason) {
    if (e->policy && e->policy->admit(e->policy->ctx, 0, device_id, name, model, 0)) {
        return true;
    }
    pthread_mutex_lock(&e->mu);
    pending_ask *slot = NULL;
    for (int i = 0; i < MAX_PENDING_ASK; i++) {
        if (!e->asks[i].used) {
            slot = &e->asks[i];
            break;
        }
    }
    if (!slot) {
        pthread_mutex_unlock(&e->mu);
        *reason = AC_REJECT_BUSY;
        return false;
    }
    uint32_t id = ++e->next_request;
    if (id == 0) {
        id = ++e->next_request;
    }
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->id = id;
    uint32_t timeout = e->ask_timeout_ms;
    emit(e, AC_EV_ADMIT_REQUEST, e->session, (int32_t) id, (int32_t) timeout, name, device_id);

    struct timespec deadline;
    clock_gettime(CLOCK_MONOTONIC, &deadline);
    deadline.tv_sec += timeout / 1000;
    deadline.tv_nsec += (long) (timeout % 1000) * 1000000L;
    deadline.tv_sec += deadline.tv_nsec / 1000000000L;
    deadline.tv_nsec %= 1000000000L;
    int rc = 0;
    while (!slot->decided && e->running && rc != ETIMEDOUT) {
        rc = pthread_cond_timedwait(&e->ask_cv, &e->mu, &deadline);
    }
    bool decided = slot->decided;
    bool admitted = decided && slot->answer && e->running;
    slot->used = false;
    pthread_mutex_unlock(&e->mu);
    *reason = admitted ? 0 : (decided ? AC_REJECT_DENIED : AC_REJECT_TIMEOUT);
    return admitted;
}

bool ac_core_client_request(ac_engine *e, const char *device_id, const char *model, const char *name,
                            const char *pubkey_b64, bool proved) {
    pubkey_b64 = pubkey_b64 && *pubkey_b64 ? pubkey_b64 : NULL;
    device_id = device_id ? device_id : "";
    model = model ? model : "";
    name = name ? name : "";
    pthread_mutex_lock(&e->mu);
    bool running = e->running;
    int32_t mode = e->cfg.access_mode;
    pthread_mutex_unlock(&e->mu);
    if (!running) {
        return false;
    }
    if (mode == AC_ACCESS_PIN && !proved) {
        /* The backend refuses such a SETUP itself; this is the second lock. A claimed device id proves nothing. */
        ac_core_log(e, AC_LOG_WARN, "session refused: the client proved no paired key");
        return false;
    }

    /*
     * Who the client is goes by the key it proved, never by the device id alone (sent in clear by anyone): the
     * record of that key, whose device id must be the one claimed. A device blocked by its key or by the id
     * claimed stays out.
     */
    bool key_blocked = false;
    bool key_known = store_key_known(e, pubkey_b64, &key_blocked);
    ac_paired_device d;
    bool id_known = *device_id && store_find(e, device_id, NULL, &d);
    const char *who = pubkey_b64 ? pubkey_b64 : device_id;
    if (key_blocked || (id_known && d.blocked)) {
        emit_rejected(e, AC_REJECT_BLOCKED, who, name, device_id);
        return false;
    }
    int64_t now = e->clock.wall_s(e->clock.ctx);
    bool own_key = pubkey_b64 && id_known && strcmp(d.pubkey_b64, pubkey_b64) == 0;
    bool paired = proved && own_key && !expired(&d, now);
    if (mode == AC_ACCESS_PIN) {
        /*
         * Proved with the key stored for this very device id; or proved with a key stored for no device, which
         * only a PIN pairing on this connection gives (the lib lets it set up only as the device id it paired
         * under). An expired pairing proved again is a PIN pairing too: the key check refuses expired keys.
         */
        bool fresh_pairing = proved && pubkey_b64 && !key_known;
        if (!(proved && own_key) && !fresh_pairing) {
            ac_core_log(e, AC_LOG_WARN, "session refused: the proved key is not paired with this device id");
            emit_rejected(e, AC_REJECT_DENIED, who, name, device_id);
            return false;
        }
    }
    bool admitted = true;
    int32_t reason = 0;
    if (mode == AC_ACCESS_ASK && !paired) {
        admitted = ask(e, device_id, model, name, &reason);
    }
    if (!admitted) {
        emit(e, AC_EV_CLIENT_REJECTED, current_session(e), reason, 0, name, device_id);
        return false;
    }
    if (paired) {
        record_use(e, &d, now); /* the key is proved: this is a use of the pairing */
    }

    pthread_mutex_lock(&e->mu);
    bool pin_pairing = mode == AC_ACCESS_PIN && !paired; /* a new key, or an expired pairing proved again */
    if (pin_pairing && !(e->running && ac_pin_may_pair(&e->pin, e->clock.mono_ms(e->clock.ctx)))) {
        /*
         * The lib checked the code, but it was cancelled or expired (past the grace), refused, replaced or used
         * since: decided under mu, with the code taken below in the same section, so a Cancel lands either before
         * (refused here) or after (nothing left to cancel).
         */
        pthread_mutex_unlock(&e->mu);
        ac_core_log(e, AC_LOG_WARN, "pairing refused: the code it was proved with no longer pairs");
        emit_rejected(e, AC_REJECT_DENIED, who, name, device_id);
        return false;
    }
    if (e->session != AC_SESSION_NONE) {
        emit(e, AC_EV_CONN_CLOSED, e->session, 0, 0, NULL, NULL); /* taken over by the new client */
    }
    e->session = next_session_locked(e);
    ac_text_copy(e->client_name, sizeof(e->client_name), name);
    ac_text_copy(e->client_model, sizeof(e->client_model), model);
    ac_text_copy(e->client_device_id, sizeof(e->client_device_id), device_id);
    emit(e, AC_EV_CLIENT_CONNECTED, e->session, 0, 0, name, model);
    if (pin_pairing) {
        ac_pin_step st = ac_pin_paired(&e->pin, &e->rng, e->clock.mono_ms(e->clock.ctx));
        apply_pin_step(e, &st); /* a code is used once */
        ac_text_copy(e->pin_claim_device_id, sizeof(e->pin_claim_device_id), device_id);
        ac_text_copy(e->pin_claim_pubkey, sizeof(e->pin_claim_pubkey), pubkey_b64);
    }
    pthread_mutex_unlock(&e->mu);
    return true;
}

static _Atomic(ac_core_log_handler) g_log_handler;

void ac_core_set_log_handler(ac_core_log_handler handler) {
    atomic_store(&g_log_handler, handler);
}

void ac_core_log(ac_engine *e, int level, const char *message) {
    (void) e;
    ac_core_log_handler handler = atomic_load(&g_log_handler);
    if (handler && message) {
        handler(level, message);
    }
}

int64_t ac_core_mono_ms(ac_engine *e) {
    return e->clock.mono_ms(e->clock.ctx);
}

/* ---- mDNS --------------------------------------------------------------------------------------------- */

/* The proxy port: the shim gives the token, the engine remembers the service and forwards to the platform. */
static int proxy_register(void *ctx, uint32_t token, const char *name, const char *regtype, uint16_t port,
                          const uint8_t *txt, size_t len) {
    ac_engine *e = ctx;
    if (!name || !regtype || (len > 0 && !txt)) {
        return AC_ERR_INVALID;
    }
    pthread_mutex_lock(&e->mu);
    mdns_reg *reg = NULL;
    for (int i = 0; i < MAX_MDNS; i++) {
        if (!e->regs[i].used) {
            reg = &e->regs[i];
            break;
        }
    }
    if (reg) {
        reg->used = true;
        reg->token = token;
        ac_text_copy(reg->regtype, sizeof(reg->regtype), regtype);
        ac_text_copy(reg->name, sizeof(reg->name), name);
    }
    pthread_mutex_unlock(&e->mu);
    int rc = reg ? e->mdns.register_service(e->mdns.ctx, token, name, regtype, port, txt, len) : AC_ERR_NOMEM;
    if (rc != AC_OK) {
        if (reg) {
            pthread_mutex_lock(&e->mu);
            reg->used = false;
            pthread_mutex_unlock(&e->mu);
        }
        emit(e, AC_EV_MDNS_FAILED, AC_SESSION_NONE, rc, 0, regtype, NULL);
    }
    return rc;
}

static void proxy_unregister(void *ctx, uint32_t token) {
    ac_engine *e = ctx;
    pthread_mutex_lock(&e->mu);
    bool found = false;
    for (int i = 0; i < MAX_MDNS; i++) {
        if (e->regs[i].used && e->regs[i].token == token) {
            e->regs[i].used = false;
            found = true;
        }
    }
    pthread_mutex_unlock(&e->mu);
    if (found) {
        e->mdns.unregister(e->mdns.ctx, token);
    }
}

const ac_mdns_port *ac_core_mdns_port(ac_engine *e) {
    return &e->mdns_proxy;
}

void ac_mdns_result(ac_engine *e, uint32_t token, bool ok) {
    if (!e) {
        return;
    }
    pthread_mutex_lock(&e->mu);
    for (int i = 0; i < MAX_MDNS; i++) {
        mdns_reg *r = &e->regs[i];
        if (r->used && r->token == token) {
            if (ok) {
                emit(e, AC_EV_MDNS_REGISTERED, AC_SESSION_NONE, 0, 0, r->regtype, r->name);
            } else {
                emit(e, AC_EV_MDNS_FAILED, AC_SESSION_NONE, AC_ERR_NETWORK, 0, r->regtype, NULL);
            }
            break;
        }
    }
    pthread_mutex_unlock(&e->mu);
}

/* ---- Housekeeping ------------------------------------------------------------------------------------- */

void ac_engine_tick(ac_engine *e) {
    if (!e) {
        return;
    }
    int64_t now = e->clock.mono_ms(e->clock.ctx);

    pthread_mutex_lock(&e->mu);
    uint32_t timeout_s = e->reset_timeout_s;
    void *bh = e->pending_disconnect ? bh_acquire_locked(e, false) : NULL; /* never waits: housekeeping goes on */
    e->pending_disconnect = false;
    if (e->running && e->cfg.access_mode == AC_ACCESS_PIN) {
        ac_pin_step st = ac_pin_tick(&e->pin, &e->rng, now);
        apply_pin_step(e, &st);
    }
    pthread_mutex_unlock(&e->mu);

    pthread_mutex_lock(&e->video_mu);
    int64_t feedback_ms = e->last_feedback_ms;
    pthread_mutex_unlock(&e->video_mu);
    audio_tick(e, now, timeout_s, feedback_ms);
    if (timeout_s > 0) {
        pthread_mutex_lock(&e->video_mu);
        /* AirPlay mirroring sends frames only when the screen changes, so a static picture is not a dead stream:
         * the watchdog waits while the client's feedback keeps coming, and keeps the last frame on screen. */
        int64_t alive = e->last_video_ms > e->last_feedback_ms ? e->last_video_ms : e->last_feedback_ms;
        bool stale = e->video_active && !e->video_paused && now - alive >= (int64_t) timeout_s * 1000;
        pthread_mutex_unlock(&e->video_mu);
        if (stale) {
            video_clear(e, AC_STOP_WATCHDOG, true);
        }
    }
    if (bh) {
        e->backend.disconnect(e->backend.ctx, bh);
        bh_release(e);
    }
}

static void *ticker_main(void *arg) {
    ac_engine *e = arg;
    pthread_mutex_lock(&e->tick_mu);
    while (!e->ticker_quit) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_nsec += (long) AC_TICK_MS * 1000000L;
        ts.tv_sec += ts.tv_nsec / 1000000000L;
        ts.tv_nsec %= 1000000000L;
        pthread_cond_timedwait(&e->tick_cv, &e->tick_mu, &ts);
        if (e->ticker_quit) {
            break;
        }
        pthread_mutex_unlock(&e->tick_mu);
        ac_engine_tick(e);
        pthread_mutex_lock(&e->tick_mu);
    }
    pthread_mutex_unlock(&e->tick_mu);
    return NULL;
}

/* ---- Configuration ------------------------------------------------------------------------------------ */

static bool config_valid(const ac_config *c) {
    if (!c || c->version != AC_CONFIG_VERSION || !c->name || !*c->name || !ac_device_id_valid(c->device_id)) {
        return false;
    }
    if (c->access_mode < AC_ACCESS_PIN || c->access_mode > AC_ACCESS_OPEN) {
        return false;
    }
    if (!c->keyfile_path || !*c->keyfile_path) {
        return false;
    }
    if (c->max_w == 0 || c->max_h == 0 || c->max_w > 0xFFFF || c->max_h > 0xFFFF || c->max_fps == 0 ||
        c->max_fps > 240) {
        return false;
    }
    if (c->av_offset_ms < -500 || c->av_offset_ms > 500) {
        return false;
    }
    if (c->log_level < AC_LOG_ERROR || c->log_level > AC_LOG_DEBUG) {
        return false;
    }
    return true;
}

static char *dup_or_null(const char *s) {
    return s ? strdup(s) : NULL;
}

/* Copies a validated configuration into the engine (strings owned). Called with mu held, or before threads. */
static bool config_apply(ac_engine *e, const ac_config *c) {
    char *keyfile = strdup(c->keyfile_path);
    if (!keyfile) {
        return false;
    }
    free(e->keyfile_path);
    e->keyfile_path = keyfile;
    e->cfg = *c;
    ac_text_copy(e->name, sizeof(e->name), c->name);
    ac_text_copy(e->device_id, sizeof(e->device_id), c->device_id);
    for (char *p = e->device_id; *p; p++) {
        if (*p >= 'A' && *p <= 'F') {
            *p = (char) (*p - 'A' + 'a'); /* lib/ expects a lower-case device id */
        }
    }
    e->cfg.name = e->name;
    e->cfg.device_id = e->device_id;
    e->cfg.keyfile_path = e->keyfile_path;
    e->cfg.store_path = e->store_path;
    e->reset_timeout_s = c->reset_timeout_s;
    e->av_offset_ms = c->av_offset_ms;
    ac_media_clock_set_offset_ms(&e->media_clock, c->av_offset_ms); /* live, lock-free */
    return true;
}

static bool port_ok(uint32_t size, size_t expected) {
    return size >= expected;
}

void ac_port_copy(void *dst, size_t dst_size, const void *src, uint32_t src_size) {
    memset(dst, 0, dst_size);
    if (src) {
        memcpy(dst, src, src_size < dst_size ? src_size : dst_size);
    }
    *(uint32_t *)dst = (uint32_t)dst_size;
}

static bool ports_valid(const ac_ports *p) {
    if (!p || !port_ok(p->size, sizeof(ac_ports)) || !p->events || !p->mdns || !p->video) {
        return false;
    }
    if (!port_ok(p->events->size, sizeof(ac_event_sink)) || !p->events->emit) {
        return false;
    }
    if (!port_ok(p->mdns->size, sizeof(ac_mdns_port)) || !p->mdns->register_service || !p->mdns->unregister) {
        return false;
    }
    const ac_video_sink *v = p->video;
    if (!port_ok(v->size, sizeof(ac_video_sink)) || !v->configure || !v->submit || !v->flush || !v->stop_and_clear) {
        return false;
    }
    const ac_audio_decoder *d = p->audio_decoder;
    if (d && (!port_ok(d->size, sizeof(*d)) || !d->open || !d->decode || !d->flush || !d->close)) {
        return false;
    }
    const ac_pcm_output *o = p->pcm;
    if (o && (!port_ok(o->size, sizeof(*o)) || !o->open || !o->start || !o->stop || !o->close)) {
        return false;
    }
    if (p->policy && (!port_ok(p->policy->size, sizeof(ac_policy)) || !p->policy->admit)) {
        return false;
    }
    const ac_store *s = p->store;
    if (s && (!port_ok(s->size, sizeof(*s)) || !s->check || !s->add || !s->touch || !s->list || !s->remove ||
              !s->set_blocked)) {
        return false;
    }
    return true;
}

/* ---- Lifecycle ---------------------------------------------------------------------------------------- */

static void engine_free(ac_engine *e) {
    ac_alac_destroy(e->alac);
    ac_cover_free(&e->cover);
    ac_media_clock_destroy(&e->media_clock);
    if (e->own_store) {
        ac_file_store_close(e->own_store);
    }
    free(e->keyfile_path);
    free(e->store_path);
    free(e);
}

static void ticker_join(ac_engine *e) {
    if (e->ticker_on) {
        pthread_mutex_lock(&e->tick_mu);
        e->ticker_quit = true;
        pthread_cond_signal(&e->tick_cv);
        pthread_mutex_unlock(&e->tick_mu);
        pthread_join(e->ticker, NULL);
        e->ticker_on = false;
    }
}

/* Undoes a create that failed once the queue, the locks and possibly the dispatcher and the ticker exist. */
static void engine_abort(ac_engine *e) {
    ticker_join(e);
    ac_queue_close(&e->queue);
    if (e->dispatcher_on) {
        pthread_join(e->dispatcher, NULL);
    }
    ac_queue_destroy(&e->queue);
    pthread_cond_destroy(&e->tick_cv);
    pthread_cond_destroy(&e->ask_cv);
    pthread_cond_destroy(&e->life_cv);
    pthread_mutex_destroy(&e->tick_mu);
    pthread_mutex_destroy(&e->video_mu);
    pthread_mutex_destroy(&e->audio_mu);
    pthread_mutex_destroy(&e->mu);
    engine_free(e);
}

ac_engine *ac_create_ex(const ac_config *config, const ac_ports *ports, const ac_engine_options *options) {
    if (!config_valid(config) || !ports_valid(ports)) {
        return NULL;
    }
    if (!ports->store && (!config->store_path || !*config->store_path)) {
        return NULL;
    }
    ac_engine *e = calloc(1, sizeof(*e));
    if (!e) {
        return NULL;
    }
    e->ns_clock = options && options->ns_clock ? options->ns_clock : ac_ns_clock_system();
    ac_media_clock_init(&e->media_clock, e->ns_clock);
    ac_cover_init(&e->cover);
    e->meta.duration_ms = -1;
    e->volume_gain = 1.0f;
    e->store_path = dup_or_null(config->store_path);
    if ((config->store_path && !e->store_path) || !config_apply(e, config)) {
        engine_free(e);
        return NULL;
    }
    e->events = *ports->events;
    e->mdns = *ports->mdns;
    e->mdns_proxy = (ac_mdns_port){sizeof(ac_mdns_port), e, proxy_register, proxy_unregister};
    ac_port_copy(&e->video, sizeof(e->video), ports->video, ports->video->size);
    const ac_audio_decoder *decoder = ports->audio_decoder;
    ac_port_copy(&e->audio_decoder, sizeof(e->audio_decoder), decoder, decoder ? decoder->size : 0);
    const ac_pcm_output *pcm = ports->pcm;
    ac_port_copy(&e->pcm, sizeof(e->pcm), pcm, pcm ? pcm->size : 0);
    e->policy = ports->policy;

    const ac_backend *backend = options && options->backend ? options->backend : ac_backend_default();
    if (backend) {
        e->backend = *backend;
        e->has_backend = true;
    }
    e->clock = options && options->clock ? *options->clock : *ac_clock_system();
    e->rng = options && options->rng ? *options->rng : *ac_rng_system();
    e->ask_timeout_ms = options && options->ask_timeout_ms ? options->ask_timeout_ms : AC_ASK_TIMEOUT_MS;
    e->session = AC_SESSION_NONE;
    e->last_session = options && options->last_session > 0 ? options->last_session : 0;

    uint32_t capacity = options && options->queue_capacity ? options->queue_capacity : AC_QUEUE_CAPACITY;
    uint32_t reserved = capacity / 16 ? capacity / 16 : 1;
    if (reserved > AC_QUEUE_RESERVED) {
        reserved = AC_QUEUE_RESERVED;
    }
    if (capacity <= reserved || !ac_queue_init(&e->queue, capacity, reserved)) {
        engine_free(e);
        return NULL;
    }
    pthread_mutex_init(&e->mu, NULL);
    pthread_mutex_init(&e->video_mu, NULL);
    pthread_mutex_init(&e->audio_mu, NULL);
    pthread_mutex_init(&e->tick_mu, NULL);
    pthread_condattr_t ask_attr;
    pthread_condattr_init(&ask_attr);
    pthread_condattr_setclock(&ask_attr, CLOCK_MONOTONIC);
    pthread_cond_init(&e->ask_cv, &ask_attr);
    pthread_condattr_destroy(&ask_attr);
    pthread_cond_init(&e->life_cv, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&e->tick_cv, &attr);
    pthread_condattr_destroy(&attr);

    if (pthread_create(&e->dispatcher, NULL, dispatcher_main, e) != 0) {
        engine_abort(e);
        return NULL;
    }
    e->dispatcher_on = true;

    /*
     * The ticker is the last thread: an engine without it would never expire a code on screen nor run the stream
     * watchdog and the audio housekeeping, so a ticker that cannot start fails the create. It needs nothing
     * from the store (ac_engine_tick reads it nowhere, and the engine is not running yet), so it starts before it.
     */
    if (!(options && options->no_ticker)) {
        if (pthread_create(&e->ticker, NULL, ticker_main, e) != 0) {
            engine_abort(e);
            return NULL;
        }
        e->ticker_on = true;
    }

    /*
     * The file store is opened last, once every step that can fail is behind us: opening an unreadable store sets
     * it aside (renamed to .corrupt), and that may only happen in an engine that is then created and reports it.
     * The dispatcher already runs here, so the AC_EV_ERROR below is always delivered. Only an out-of-memory open
     * can still fail, and it leaves the file in place.
     */
    int store_status = AC_OK;
    if (ports->store) {
        e->store = ports->store;
    } else {
        e->own_store = ac_file_store_open(e->store_path, &store_status);
        if (!e->own_store) {
            engine_abort(e);
            return NULL;
        }
        e->store = ac_file_store_port(e->own_store);
    }

    if (store_status != AC_OK) {
        emit(e, AC_EV_ERROR, AC_SESSION_NONE, store_status, 0,
             "the paired client store was unreadable and was set aside", NULL);
    }
    return e;
}

ac_engine *ac_create(const ac_config *config, const ac_ports *ports) {
    return ac_create_ex(config, ports, NULL);
}

int ac_start(ac_engine *e) {
    if (!e) {
        return AC_ERR_INVALID;
    }
    pthread_mutex_lock(&e->mu);
    while (e->stopping) {
        pthread_cond_wait(&e->life_cv, &e->mu); /* a stop in progress finishes before a new start */
    }
    if (e->running) {
        pthread_mutex_unlock(&e->mu);
        return AC_ERR_STATE;
    }
    if (!e->has_backend) {
        pthread_mutex_unlock(&e->mu);
        return AC_ERR_UNSUPPORTED;
    }
    /*
     * The backend reads the configuration while it starts, with mu released: it gets its own copy of every string,
     * so that an ac_reconfigure landing meanwhile frees or rewrites nothing it still reads.
     */
    char name[AC_NAME_MAX];
    char device_id[AC_DEVICE_ID_MAX];
    char *keyfile = strdup(e->keyfile_path);
    if (!keyfile) {
        pthread_mutex_unlock(&e->mu);
        return AC_ERR_NOMEM;
    }
    ac_text_copy(name, sizeof(name), e->name);
    ac_text_copy(device_id, sizeof(device_id), e->device_id);
    ac_config cfg = e->cfg;
    cfg.name = name;
    cfg.device_id = device_id;
    cfg.keyfile_path = keyfile;
    bool pin = e->cfg.access_mode == AC_ACCESS_PIN;
    if (pin) {
        ac_pin_init(&e->pin, &e->rng, e->clock.mono_ms(e->clock.ctx));
    }
    ac_backend_params params = {&cfg, pin ? (int32_t) e->pin.code : -1};
    e->conns = 0;
    e->session = AC_SESSION_NONE;
    e->pending_disconnect = false;
    e->running = true; /* hooks fired while the backend starts see a running engine */
    e->starting = true; /* ac_stop and the backend calls wait until the handle is known */
    pthread_mutex_unlock(&e->mu);

    pthread_mutex_lock(&e->video_mu);
    e->video_closed = false;
    pthread_mutex_unlock(&e->video_mu);
    pthread_mutex_lock(&e->audio_mu);
    e->audio_closed = false;
    pthread_mutex_unlock(&e->audio_mu);

    void *bh = NULL;
    uint16_t port = 0;
    int rc = e->backend.start(e->backend.ctx, e, &params, &bh, &port);
    free(keyfile);

    pthread_mutex_lock(&e->mu);
    e->starting = false;
    pthread_cond_broadcast(&e->life_cv);
    if (rc != AC_OK) {
        e->running = false;
        pthread_mutex_unlock(&e->mu);
        emit(e, AC_EV_ERROR, AC_SESSION_NONE, rc, 0, "the receiver could not start", NULL);
        return rc;
    }
    e->bh = bh;
    e->http_port = port;
    emit(e, AC_EV_STARTED, AC_SESSION_NONE, port, 0, NULL, NULL);
    pthread_mutex_unlock(&e->mu);
    return AC_OK;
}

/*
 * Waits for an ac_start in progress (its handle is then stopped like any other) and for another ac_stop. Once the
 * engine is marked stopped, no new backend call takes the handle; the calls already running on it (disconnect,
 * republish) finish before backend.stop frees it. The video sink is closed for the whole teardown, so a codec or a
 * frame the backend reports while it stops never configures it again.
 */
void ac_stop(ac_engine *e) {
    if (!e) {
        return;
    }
    pthread_mutex_lock(&e->mu);
    while (e->starting || e->stopping) {
        pthread_cond_wait(&e->life_cv, &e->mu);
    }
    if (!e->running) {
        pthread_mutex_unlock(&e->mu);
        return;
    }
    e->running = false;
    e->stopping = true;
    pthread_cond_broadcast(&e->ask_cv); /* waiting ASK requests are refused */
    /* Not tied to cfg.access_mode: ac_reconfigure has already applied the new mode when it calls this. */
    bool pin_shown = e->pin.shown;
    e->pin.shown = false;
    e->pin.pair_until_ms = 0;
    e->pin_claim_pubkey[0] = e->pin_claim_device_id[0] = '\0';
    void *bh = e->bh;
    e->bh = NULL; /* no hook nor control call finds the handle from here on */
    pthread_mutex_unlock(&e->mu);

    pthread_mutex_lock(&e->video_mu);
    e->video_closed = true;
    pthread_mutex_unlock(&e->video_mu);
    video_clear(e, AC_STOP_ENGINE_STOPPED, false);
    pthread_mutex_lock(&e->audio_mu);
    e->audio_closed = true; /* what the backend reports while it stops opens no session */
    audio_clear_locked(e, AC_STOP_ENGINE_STOPPED, false);
    pthread_mutex_unlock(&e->audio_mu);
    if (pin_shown) {
        emit(e, AC_EV_PIN_CLEARED, AC_SESSION_NONE, 0, 0, NULL, NULL);
    }

    pthread_mutex_lock(&e->mu);
    while (e->bh_calls > 0) {
        pthread_cond_wait(&e->life_cv, &e->mu); /* a disconnect or a republish still runs on the handle */
    }
    pthread_mutex_unlock(&e->mu);
    e->backend.stop(e->backend.ctx, bh); /* may call conn_destroy and friends: no lock held here */

    pthread_mutex_lock(&e->mu);
    e->conns = 0;
    if (e->session != AC_SESSION_NONE) {
        emit(e, AC_EV_CONN_CLOSED, e->session, 0, 0, NULL, NULL);
        e->session = AC_SESSION_NONE;
    }
    uint32_t leftover[MAX_MDNS];
    int n = 0;
    for (int i = 0; i < MAX_MDNS; i++) {
        if (e->regs[i].used) {
            leftover[n++] = e->regs[i].token;
        }
    }
    pthread_mutex_unlock(&e->mu);
    for (int i = 0; i < n; i++) {
        proxy_unregister(e, leftover[i]); /* a backend that forgot one */
    }

    pthread_mutex_lock(&e->mu);
    e->stopping = false;
    pthread_cond_broadcast(&e->life_cv);
    pthread_mutex_unlock(&e->mu);
}

void ac_destroy(ac_engine *e) {
    if (!e) {
        return;
    }
    ac_stop(e);
    ticker_join(e);
    ac_queue_wait_idle(&e->queue);
    ac_queue_close(&e->queue);
    if (e->dispatcher_on) {
        pthread_join(e->dispatcher, NULL);
    }
    ac_queue_destroy(&e->queue);
    pthread_cond_destroy(&e->tick_cv);
    pthread_cond_destroy(&e->ask_cv);
    pthread_cond_destroy(&e->life_cv);
    pthread_mutex_destroy(&e->tick_mu);
    pthread_mutex_destroy(&e->video_mu);
    pthread_mutex_destroy(&e->audio_mu);
    pthread_mutex_destroy(&e->mu);
    engine_free(e);
}

/* ---- Controls ----------------------------------------------------------------------------------------- */

int ac_decide(ac_engine *e, uint32_t request_id, bool admit) {
    if (!e) {
        return AC_ERR_INVALID;
    }
    int rc = AC_ERR_NOT_FOUND;
    pthread_mutex_lock(&e->mu);
    for (int i = 0; i < MAX_PENDING_ASK; i++) {
        pending_ask *a = &e->asks[i];
        if (a->used && a->id == request_id && !a->decided) {
            a->decided = true;
            a->answer = admit;
            rc = AC_OK;
            pthread_cond_broadcast(&e->ask_cv);
        }
    }
    pthread_mutex_unlock(&e->mu);
    return rc;
}

/* Called with mu held: the user refused the code on screen, if any. */
static void pin_cancel_locked(ac_engine *e) {
    if (e->running && e->cfg.access_mode == AC_ACCESS_PIN) {
        ac_pin_step st = ac_pin_cancelled(&e->pin, &e->rng, e->clock.mono_ms(e->clock.ctx));
        apply_pin_step(e, &st);
    }
}

int ac_pin_cancel(ac_engine *e) {
    if (!e) {
        return AC_ERR_INVALID;
    }
    pthread_mutex_lock(&e->mu);
    pin_cancel_locked(e);
    pthread_mutex_unlock(&e->mu);
    return AC_OK;
}

/* clear_pin: a local disconnect of every session is the user's refusal, so the code on screen goes with it. */
static int disconnect_sessions(ac_engine *e, int32_t session, bool clear_pin) {
    pthread_mutex_lock(&e->mu);
    if (!e->running) {
        pthread_mutex_unlock(&e->mu);
        return AC_ERR_STATE;
    }
    if (session != AC_SESSION_NONE && session != e->session) {
        pthread_mutex_unlock(&e->mu);
        return AC_ERR_NOT_FOUND;
    }
    if (clear_pin && session == AC_SESSION_NONE) {
        pin_cancel_locked(e);
    }
    void *bh = bh_acquire_locked(e, true);
    pthread_mutex_unlock(&e->mu);
    video_clear(e, AC_STOP_LOCAL_DISCONNECT, false); /* first, so the backend's own callbacks find nothing */
    audio_clear(e, AC_STOP_LOCAL_DISCONNECT, false);
    if (bh) {
        e->backend.disconnect(e->backend.ctx, bh);
        bh_release(e);
    }
    return AC_OK;
}

int ac_disconnect(ac_engine *e, int32_t session) {
    if (!e) {
        return AC_ERR_INVALID;
    }
    return disconnect_sessions(e, session, true);
}

int ac_set_muted(ac_engine *e, bool muted) {
    if (!e) {
        return AC_ERR_INVALID;
    }
    pthread_mutex_lock(&e->mu);
    e->muted = muted; /* kept for the next session too; never persisted */
    pthread_mutex_unlock(&e->mu);
    pthread_mutex_lock(&e->audio_mu);
    if (e->audio) {
        ac_gain_set_muted(ac_audio_pipeline_gain(e->audio), muted); /* the core's gain stage, with its ramp */
    }
    pthread_mutex_unlock(&e->audio_mu);
    return AC_OK;
}

int ac_set_av_offset_ms(ac_engine *e, int32_t offset_ms) {
    if (!e) {
        return AC_ERR_INVALID;
    }
    if (offset_ms < -500 || offset_ms > 500) {
        return AC_ERR_INVALID;
    }
    pthread_mutex_lock(&e->mu);
    e->av_offset_ms = offset_ms;
    e->cfg.av_offset_ms = offset_ms;
    ac_media_clock_set_offset_ms(&e->media_clock, offset_ms); /* both streams follow at their next unit */
    pthread_mutex_unlock(&e->mu);
    return AC_OK;
}

bool ac_engine_has(ac_engine *e, ac_optional which) {
    if (!e) {
        return false;
    }
    switch (which) {
    case AC_OPT_VIDEO_SUBMIT_TIMED:
        return e->video.submit_timed != NULL;
    case AC_OPT_AUDIO_DECODER:
        return e->audio_decoder.decode != NULL;
    case AC_OPT_PCM:
        return e->pcm.start != NULL;
    case AC_OPT_PCM_STATS:
        return e->pcm.stats != NULL;
    }
    return false;
}

bool ac_engine_muted(ac_engine *e) {
    pthread_mutex_lock(&e->mu);
    bool m = e->muted;
    pthread_mutex_unlock(&e->mu);
    return m;
}

int32_t ac_engine_av_offset_ms(ac_engine *e) {
    pthread_mutex_lock(&e->mu);
    int32_t v = e->av_offset_ms;
    pthread_mutex_unlock(&e->mu);
    return v;
}

static bool needs_restart(const ac_config *a, const ac_config *b) {
    return a->max_w != b->max_w || a->max_h != b->max_h || a->max_fps != b->max_fps || a->h265 != b->h265 ||
           a->access_mode != b->access_mode || a->takeover != b->takeover ||
           memcmp(a->ports, b->ports, sizeof(a->ports)) != 0 || strcasecmp(a->device_id, b->device_id) != 0 ||
           strcmp(a->keyfile_path, b->keyfile_path) != 0;
}

int ac_reconfigure(ac_engine *e, const ac_config *config) {
    if (!e || !config_valid(config)) {
        return AC_ERR_INVALID;
    }
    pthread_mutex_lock(&e->mu);
    bool restart = e->running && needs_restart(&e->cfg, config);
    bool rename = e->running && strcmp(e->name, config->name) != 0;
    if (!config_apply(e, config)) {
        pthread_mutex_unlock(&e->mu);
        return AC_ERR_NOMEM;
    }
    /* A rename republishes on the running handle (once a start in progress has it); a stop meanwhile drops it. */
    void *bh = rename && !restart ? bh_acquire_locked(e, true) : NULL;
    char name[AC_NAME_MAX];
    ac_text_copy(name, sizeof(name), e->name);
    pthread_mutex_unlock(&e->mu);

    if (restart) {
        ac_stop(e);
        return ac_start(e);
    }
    if (bh) {
        int rc = e->backend.republish(e->backend.ctx, bh, name);
        bh_release(e);
        return rc;
    }
    return AC_OK;
}

static bool current_client_is(ac_engine *e, const char *device_id) {
    pthread_mutex_lock(&e->mu);
    bool same = e->session != AC_SESSION_NONE && strcmp(e->client_device_id, device_id) == 0;
    pthread_mutex_unlock(&e->mu);
    return same;
}

int ac_store_list(ac_engine *e, ac_paired_device *out, size_t capacity, size_t *count) {
    if (!e || !count || (capacity > 0 && !out)) {
        return AC_ERR_INVALID;
    }
    return e->store->list(e->store->ctx, out, capacity, count);
}

int ac_store_remove(ac_engine *e, const char *device_id) {
    if (!e || !device_id) {
        return AC_ERR_INVALID;
    }
    return e->store->remove(e->store->ctx, device_id);
}

int ac_store_set_blocked(ac_engine *e, const char *device_id, bool blocked) {
    if (!e || !device_id) {
        return AC_ERR_INVALID;
    }
    int rc = e->store->set_blocked(e->store->ctx, device_id, blocked);
    if (rc == AC_OK && blocked && current_client_is(e, device_id)) {
        /* a blocked client does not keep the screen; a code on screen is another client's and stays */
        disconnect_sessions(e, AC_SESSION_NONE, false);
    }
    return rc;
}
