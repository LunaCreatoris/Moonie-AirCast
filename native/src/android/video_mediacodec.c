/* The Android video sink over AMediaCodec and ANativeWindow; see video_mediacodec.h. */
#include "video_mediacodec.h"

#include <errno.h>
#include <stdio.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <android/hardware_buffer.h>
#include <media/NdkImageReader.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>

#include "annexb.h"
/* Saturating time arithmetic shared with the engine core: stream and present times come from the sender. */
#include "../core/ac_sat.h"
#include "log_android.h"

/* MediaFormat keys, spelled out: the strings are stable across API levels, unlike some NDK constants. */
#define KEY_MIME "mime"
#define KEY_WIDTH "width"
#define KEY_HEIGHT "height"
/* AMEDIAFORMAT_KEY_DISPLAY_CROP (API 28): the shown part of the coded picture, an inclusive rectangle. */
#define KEY_CROP "crop"
#define KEY_MAX_WIDTH "max-width"
#define KEY_MAX_HEIGHT "max-height"
#define KEY_MAX_INPUT_SIZE "max-input-size"
#define KEY_LOW_LATENCY "low-latency"
#define KEY_PRIORITY "priority"

#define DEFAULT_INPUT_TIMEOUT_US 10000
/* Total wait for an input buffer before a unit is dropped as a last resort (see sink_submit). */
#define DEFAULT_INPUT_BUDGET_US 250000
/* How often a waiting submit looks whether a control call (window, configure, clear) wants the lock. */
#define CONTROL_POLL_NS (500 * 1000)
#define DRAIN_TIMEOUT_US 10000
#define DEFAULT_WIDTH 1920
#define DEFAULT_HEIGHT 1080
#define MIN_INPUT_SIZE (2u * 1024u * 1024u)
#define PARAMS_MAX 4096
#define PENDING_MAX 64
#define AV_OFFSET_LIMIT_MS 500
#define NS_PER_MS INT64_C(1000000)
#define NS_PER_S INT64_C(1000000000)
/* A frame later than this re-anchors the timeline (shown at once) instead of piling up late frames. */
#define LATE_REANCHOR_NS (100 * NS_PER_MS)
/* A frame planned further ahead than this (beyond the A/V delay) re-anchors the timeline and shows at once: an output
 * buffer released for a later time stays with the window until then, and a decoder short of output buffers stops
 * taking input. A timestamp jump is the extreme case. */
#define RENDER_AHEAD_MAX_NS (60 * NS_PER_MS)
/* A present time (submit_timed) further ahead than this is not trusted: the frame shows at once (counted early). */
#define PRESENT_AHEAD_MAX_NS (1 * NS_PER_S)

/* Images of the placeholder window: the decoder never renders into it, so one is enough, and more fails the move.
 * A decoder only moves onto a window that holds back no more buffers than the window it was set up with: on the
 * Nvidia Shield, a reader of 2 images holds 3, one more than a SurfaceView, and setOutputSurface fails (-22). */
#define PLACEHOLDER_IMAGES 1

/* How often the per-reason counters are written to the log (debug level). */
#define TRACE_PERIOD_NS (2 * NS_PER_S)

/* Why a unit was dropped; each reason has its own counter in the trace. */
enum drop_reason {
    DROP_NOT_CONFIGURED,
    DROP_NO_DECODER,
    DROP_WAIT_RANDOM_ACCESS,
    DROP_INPUT_TIMEOUT,
    DROP_TOO_BIG,
    DROP_INVALID,
    DROP_REASONS
};

/* Counters for the debug trace, reset after each line. */
typedef struct trace_window {
    uint64_t in;
    uint64_t queued;
    uint64_t out;
    uint64_t dropped[DROP_REASONS];
    int64_t input_wait_max_us; /* longest wait for an input buffer */
    uint64_t input_stalls;     /* submits that waited more than one input timeout */
    int64_t ahead_max_ns;      /* furthest a frame was scheduled ahead of now when released */
    int64_t late_max_ns;       /* latest a frame was when it left the decoder (target before now) */
    uint64_t reanchor_late;
    uint64_t reanchor_early;
    uint64_t random_access; /* random access pictures (IDR / IRAP) submitted */
    uint64_t blind;         /* units fed to a (re)started decoder before any random access picture */
    uint64_t offscreen;     /* pictures decoded while detached, released without rendering */
    uint64_t late;          /* timed frames decoded after their present time, shown at once */
    uint64_t timed;         /* frames shown at their present time (submit_timed) */
    int64_t arrival_gap_max_ns; /* longest gap between two submits */
    int64_t last_submit_ns;
    int64_t start_ns;
} trace_window;

/* When a unit was submitted, to measure submit-to-render latency. */
typedef struct pending_unit {
    int64_t pts_us;
    int64_t submit_ns;
    bool used;
} pending_unit;

/* The present time a queued unit asked for (0: none, the timeline decides), found again by its pts at output. */
typedef struct present_unit {
    int64_t pts_us;
    int64_t present_ns;
    bool used;
} present_unit;

struct ac_mc_video {
    ac_video_sink sink;
    int64_t (*now_ns)(void *ctx);
    void *clock_ctx;
    bool manual_drain;
    int64_t input_timeout_us;
    int64_t input_budget_us;
    /* Control calls (window, configure, clear, destroy) waiting for lock: a submit waiting for an input buffer
     * hands the lock over between two waits. */
    atomic_int control_waiting;

    /* Guarded by lock: the decoder, the window and the configuration. */
    pthread_mutex_t lock;
    AMediaCodec *codec;
    ANativeWindow *window;
    /* While no window is attached, the running decoder renders into this reader's window (see set_window). */
    AImageReader *placeholder;
    bool configured;        /* a configuration is set (the decoder may wait for a window) */
    int32_t codec_type;     /* ac_codec */
    uint32_t width;
    uint32_t height;
    bool need_random_access;
    bool inject_params;
    uint8_t params[PARAMS_MAX];
    size_t params_len;
    int32_t params_codec;
    pthread_t drain_thread;
    bool drain_running;
    atomic_bool drain_stop;
    atomic_bool offscreen; /* the decoder is on the placeholder: release its pictures without rendering */

    /* Guarded by stats_lock: counters and the render timeline, shared with the drain thread. */
    pthread_mutex_t stats_lock;
    int32_t stats_codec;
    uint32_t stats_width;
    uint32_t stats_height;
    uint64_t frames_in;
    uint64_t frames_out;
    uint64_t frames_dropped;
    uint64_t window_frames;
    uint64_t window_bytes;
    int64_t window_start_ns;
    uint32_t fps_x100;
    uint32_t bitrate_kbps;
    uint32_t latency_us;
    bool anchored;
    int64_t anchor_local_ns;
    int64_t anchor_pts_ns;
    int32_t av_offset_ms;
    pending_unit pending[PENDING_MAX];
    size_t pending_next;
    /* Kept through a flush (unlike pending): a flush resets the timeline, not the times the sender asked for. */
    present_unit presents[PENDING_MAX];
    size_t presents_next;
    uint64_t frames_late;
    trace_window trace;
};

static int64_t monotonic_ns(void *ctx) {
    (void)ctx;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * NS_PER_S + ts.tv_nsec;
}

static int64_t now(const ac_mc_video *v) {
    return v->now_ns(v->clock_ctx);
}

/* Takes lock for a control call: a submit waiting for an input buffer lets it in between two waits. */
static void control_lock(ac_mc_video *v) {
    atomic_fetch_add(&v->control_waiting, 1);
    pthread_mutex_lock(&v->lock);
    atomic_fetch_sub(&v->control_waiting, 1);
}

/* ---- Statistics (stats_lock) -------------------------------------------------------------------------------- */

static void reset_timeline_locked(ac_mc_video *v) {
    v->anchored = false;
    memset(v->pending, 0, sizeof v->pending);
    v->pending_next = 0;
}

static void reset_timeline(ac_mc_video *v) {
    pthread_mutex_lock(&v->stats_lock);
    reset_timeline_locked(v);
    pthread_mutex_unlock(&v->stats_lock);
}

static void reset_stats(ac_mc_video *v, int32_t codec, uint32_t width, uint32_t height) {
    pthread_mutex_lock(&v->stats_lock);
    v->stats_codec = codec;
    v->stats_width = width;
    v->stats_height = height;
    v->frames_in = 0;
    v->frames_out = 0;
    v->frames_dropped = 0;
    v->window_frames = 0;
    v->window_bytes = 0;
    v->window_start_ns = now(v);
    v->fps_x100 = 0;
    v->bitrate_kbps = 0;
    v->latency_us = 0;
    v->frames_late = 0;
    memset(v->presents, 0, sizeof v->presents);
    v->presents_next = 0;
    reset_timeline_locked(v);
    pthread_mutex_unlock(&v->stats_lock);
}

/* The present time queued with the unit of this pts (newest first), 0 when none was given. */
static int64_t present_of_locked(const ac_mc_video *v, int64_t pts_us) {
    for (size_t k = 1; k <= PENDING_MAX; k++) {
        const present_unit *p = &v->presents[(v->presents_next + PENDING_MAX - k) % PENDING_MAX];
        if (p->used && p->pts_us == pts_us) {
            return p->present_ns;
        }
    }
    return 0;
}

/*
 * Where the frame with presentation time pts_ns is shown, on the local monotonic clock. A frame queued with a
 * present time (submit_timed) is shown at that time: the A/V offset is already in it, and it is neither capped at
 * RENDER_AHEAD_MAX_NS nor re-anchored when late, since the sender's clock, not the decoder's output, sets the pace.
 * A late one shows at once and is counted; one beyond PRESENT_AHEAD_MAX_NS is not trusted and shows at once. Each
 * timed frame moves the anchor to itself, so a frame with no present time that follows keeps the same pace.
 * A frame with no present time follows the timeline anchored at the first frame (as submit does).
 */
static int64_t render_time_locked(ac_mc_video *v, int64_t pts_ns, int64_t now_ns) {
    int64_t delay = v->av_offset_ms < 0 ? -(int64_t)v->av_offset_ms * NS_PER_MS : 0;
    int64_t present = present_of_locked(v, pts_ns / 1000);
    if (present > 0) {
        int64_t target = present;
        if (ac_sat_sub64(now_ns, target) > v->trace.late_max_ns) {
            v->trace.late_max_ns = ac_sat_sub64(now_ns, target);
        }
        if (target < now_ns) {
            v->frames_late++;
            v->trace.late++;
            target = now_ns;
        } else if (target > now_ns + PRESENT_AHEAD_MAX_NS) {
            v->trace.reanchor_early++;
            target = now_ns;
        } else {
            v->trace.timed++;
        }
        if (target - now_ns > v->trace.ahead_max_ns) {
            v->trace.ahead_max_ns = target - now_ns;
        }
        v->anchored = true;
        v->anchor_local_ns = ac_sat_sub64(target, delay);
        v->anchor_pts_ns = pts_ns;
        return target;
    }
    if (!v->anchored) {
        v->anchored = true;
        v->anchor_local_ns = now_ns;
        v->anchor_pts_ns = pts_ns;
    }
    /* Saturated, a hostile jump of the stream time lands beyond the bounds below and re-anchors. */
    int64_t target = ac_sat_add64(ac_sat_add64(v->anchor_local_ns, ac_sat_sub64(pts_ns, v->anchor_pts_ns)), delay);
    if (ac_sat_sub64(now_ns, target) > v->trace.late_max_ns) {
        v->trace.late_max_ns = ac_sat_sub64(now_ns, target);
    }
    if (target < now_ns - LATE_REANCHOR_NS) {
        v->trace.reanchor_late++;
    } else if (target > now_ns + delay + RENDER_AHEAD_MAX_NS) {
        v->trace.reanchor_early++;
    }
    if (target < now_ns - LATE_REANCHOR_NS || target > now_ns + delay + RENDER_AHEAD_MAX_NS) {
        v->anchor_local_ns = now_ns;
        v->anchor_pts_ns = pts_ns;
        target = now_ns + delay;
    }
    if (ac_sat_sub64(target, now_ns) > v->trace.ahead_max_ns) {
        v->trace.ahead_max_ns = ac_sat_sub64(target, now_ns);
    }
    return target < now_ns ? now_ns : target;
}

static void note_render_locked(ac_mc_video *v, int64_t pts_us, int64_t render_ns) {
    v->frames_out++;
    v->window_frames++;
    v->trace.out++;
    for (size_t i = 0; i < PENDING_MAX; i++) {
        pending_unit *p = &v->pending[i];
        if (p->used && p->pts_us == pts_us) {
            int64_t latency = (render_ns - p->submit_ns) / 1000;
            uint32_t sample = latency < 0 ? 0 : (latency > UINT32_MAX ? UINT32_MAX : (uint32_t)latency);
            /* Moving average over about the last eight frames. */
            v->latency_us = v->latency_us == 0 ? sample
                                                : (uint32_t)((int64_t)v->latency_us +
                                                             ((int64_t)sample - (int64_t)v->latency_us) / 8);
            p->used = false;
            break;
        }
    }
}

/* Writes the trace line when its period is over. Called with stats_lock held; fills line (empty: nothing due). */
static void trace_due_locked(ac_mc_video *v, int64_t t, char *line, size_t cap) {
    line[0] = 0;
    trace_window *w = &v->trace;
    if (w->start_ns == 0) {
        w->start_ns = t;
        return;
    }
    if (t - w->start_ns < TRACE_PERIOD_NS) {
        return;
    }
    snprintf(line, cap,
             "video: trace in=%llu queued=%llu out=%llu"
             " drop[noconf=%llu nodec=%llu waitidr=%llu timeout=%llu big=%llu invalid=%llu]"
             " rap=%llu inwait_max=%lldus stall=%llu ahead_max=%lldms late_max=%lldms"
             " reanchor[late=%llu early=%llu] gap_max=%lldms blind=%llu offscreen=%llu timed=%llu late=%llu",
             (unsigned long long)w->in, (unsigned long long)w->queued, (unsigned long long)w->out,
             (unsigned long long)w->dropped[DROP_NOT_CONFIGURED], (unsigned long long)w->dropped[DROP_NO_DECODER],
             (unsigned long long)w->dropped[DROP_WAIT_RANDOM_ACCESS],
             (unsigned long long)w->dropped[DROP_INPUT_TIMEOUT],
             (unsigned long long)w->dropped[DROP_TOO_BIG], (unsigned long long)w->dropped[DROP_INVALID],
             (unsigned long long)w->random_access,
             (long long)w->input_wait_max_us, (unsigned long long)w->input_stalls,
             (long long)(w->ahead_max_ns / NS_PER_MS), (long long)(w->late_max_ns / NS_PER_MS),
             (unsigned long long)w->reanchor_late, (unsigned long long)w->reanchor_early,
             (long long)(w->arrival_gap_max_ns / NS_PER_MS), (unsigned long long)w->blind,
             (unsigned long long)w->offscreen, (unsigned long long)w->timed, (unsigned long long)w->late);
    int64_t last = w->last_submit_ns;
    memset(w, 0, sizeof *w);
    w->start_ns = t;
    w->last_submit_ns = last;
}

static void note_submit(ac_mc_video *v, size_t len, int64_t pts_us, int drop, int64_t wait_us, bool stalled,
                        bool rap, bool blind) {
    bool queued = drop < 0;
    char line[512];
    pthread_mutex_lock(&v->stats_lock);
    int64_t t = now(v);
    v->frames_in++;
    v->window_bytes += len;
    v->trace.in++;
    v->trace.random_access += rap ? 1u : 0u;
    v->trace.input_stalls += stalled ? 1u : 0u;
    v->trace.blind += blind ? 1u : 0u;
    if (v->trace.last_submit_ns != 0 && t - v->trace.last_submit_ns > v->trace.arrival_gap_max_ns) {
        v->trace.arrival_gap_max_ns = t - v->trace.last_submit_ns;
    }
    v->trace.last_submit_ns = t;
    if (wait_us > v->trace.input_wait_max_us) {
        v->trace.input_wait_max_us = wait_us;
    }
    if (queued) {
        v->trace.queued++;
    } else {
        v->trace.dropped[drop]++;
    }
    if (queued) {
        pending_unit *p = &v->pending[v->pending_next];
        p->pts_us = pts_us;
        p->submit_ns = t;
        p->used = true;
        v->pending_next = (v->pending_next + 1) % PENDING_MAX;
    } else {
        v->frames_dropped++;
    }
    trace_due_locked(v, t, line, sizeof line);
    pthread_mutex_unlock(&v->stats_lock);
    if (line[0]) {
        ac_android_log(AC_LOG_DEBUG, "%s", line);
    }
}

static void sink_stats(void *ctx, ac_video_stats *out) {
    ac_mc_video *v = ctx;
    if (!out) {
        return;
    }
    ac_video_stats s;
    memset(&s, 0, sizeof s);
    pthread_mutex_lock(&v->stats_lock);
    int64_t t = now(v);
    int64_t elapsed = t - v->window_start_ns;
    if (elapsed >= NS_PER_S) {
        v->fps_x100 = (uint32_t)((v->window_frames * 100u * (uint64_t)NS_PER_S) / (uint64_t)elapsed);
        v->bitrate_kbps = (uint32_t)((v->window_bytes * 8u * (uint64_t)NS_PER_S) / (uint64_t)elapsed / 1000u);
        v->window_frames = 0;
        v->window_bytes = 0;
        v->window_start_ns = t;
    }
    s.codec = v->stats_codec;
    s.width = v->stats_width;
    s.height = v->stats_height;
    s.frames_in = v->frames_in;
    s.frames_out = v->frames_out;
    s.frames_dropped = v->frames_dropped;
    s.fps_x100 = v->fps_x100;
    s.bitrate_kbps = v->bitrate_kbps;
    s.decode_latency_us = v->latency_us;
    pthread_mutex_unlock(&v->stats_lock);
    /* A caller built against an older, shorter struct gets only the fields it knows. */
    size_t n = out->size == 0 || out->size > sizeof s ? sizeof s : out->size;
    s.size = (uint32_t)n;
    memcpy(out, &s, n);
}

/* ---- Drain ------------------------------------------------------------------------------------------------ */

/*
 * The shown size of a decoded picture of w x h (its coded size): the crop rectangle the decoder gives, when it lies
 * inside the coded picture. A decoder pads the coded size (498 x 1080 decodes as 512 x 1088); the padding is not
 * shown, so the stats (the mirror's shape, the nerd strip) must not count it.
 */
static void crop_to_display(AMediaFormat *format, int32_t *w, int32_t *h) {
    int32_t left = 0;
    int32_t top = 0;
    int32_t right = 0;
    int32_t bottom = 0;
    if (AMediaFormat_getRect(format, KEY_CROP, &left, &top, &right, &bottom) && left >= 0 && top >= 0 &&
        right >= left && bottom >= top && right < *w && bottom < *h) {
        *w = right - left + 1;
        *h = bottom - top + 1;
    }
}

static int drain_codec(ac_mc_video *v, AMediaCodec *codec, int64_t timeout_us) {
    AMediaCodecBufferInfo info;
    ssize_t index = AMediaCodec_dequeueOutputBuffer(codec, &info, timeout_us);
    if (index >= 0) {
        if (info.size <= 0 && (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM)) {
            AMediaCodec_releaseOutputBuffer(codec, (size_t)index, false);
            return 1;
        }
        if (atomic_load(&v->offscreen)) {
            /* Decoded to keep the reference pictures current; there is nothing to show it on. */
            pthread_mutex_lock(&v->stats_lock);
            v->trace.offscreen++;
            pthread_mutex_unlock(&v->stats_lock);
            AMediaCodec_releaseOutputBuffer(codec, (size_t)index, false);
            return 1;
        }
        pthread_mutex_lock(&v->stats_lock);
        int64_t t = now(v);
        int64_t render = render_time_locked(v, ac_sat_mul64(info.presentationTimeUs, 1000), t);
        note_render_locked(v, info.presentationTimeUs, render);
        pthread_mutex_unlock(&v->stats_lock);
        AMediaCodec_releaseOutputBufferAtTime(codec, (size_t)index, render);
        return 1;
    }
    if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
        AMediaFormat *format = AMediaCodec_getOutputFormat(codec);
        int32_t w = 0;
        int32_t h = 0;
        if (format) {
            if (AMediaFormat_getInt32(format, KEY_WIDTH, &w) && AMediaFormat_getInt32(format, KEY_HEIGHT, &h) &&
                w > 0 && h > 0) {
                crop_to_display(format, &w, &h);
                pthread_mutex_lock(&v->stats_lock);
                v->stats_width = (uint32_t)w;
                v->stats_height = (uint32_t)h;
                pthread_mutex_unlock(&v->stats_lock);
            }
            AMediaFormat_delete(format);
        }
        ac_android_log(AC_LOG_DEBUG, "video: output format changed (%dx%d)", w, h);
        return 0;
    }
    if (index != AMEDIACODEC_INFO_TRY_AGAIN_LATER && index != AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
        /* A decoder error answers at once: back off instead of spinning. */
        struct timespec ts = {0, 5 * 1000 * 1000};
        nanosleep(&ts, NULL);
    }
    return 0;
}

static void *drain_main(void *arg) {
    ac_mc_video *v = arg;
    AMediaCodec *codec = v->codec; /* fixed while the thread runs: it is joined before the codec changes */
    while (!atomic_load(&v->drain_stop)) {
        drain_codec(v, codec, DRAIN_TIMEOUT_US);
    }
    return NULL;
}

static int start_drain_locked(ac_mc_video *v) {
    if (v->manual_drain || v->drain_running) {
        return AC_OK;
    }
    atomic_store(&v->drain_stop, false);
    if (pthread_create(&v->drain_thread, NULL, drain_main, v) != 0) {
        return AC_ERR_NOMEM;
    }
    v->drain_running = true;
    return AC_OK;
}

static void stop_drain_locked(ac_mc_video *v) {
    if (!v->drain_running) {
        return;
    }
    atomic_store(&v->drain_stop, true);
    pthread_join(v->drain_thread, NULL);
    v->drain_running = false;
}

/* ---- Decoder lifetime (lock) -------------------------------------------------------------------------------- */

static const char *mime_of(int32_t codec) {
    return codec == AC_CODEC_H265 ? "video/hevc" : "video/avc";
}

static void delete_placeholder_locked(ac_mc_video *v) {
    if (v->placeholder) {
        AImageReader_delete(v->placeholder);
        v->placeholder = NULL;
    }
    atomic_store(&v->offscreen, false);
}

static void delete_codec_locked(ac_mc_video *v) {
    if (v->codec) {
        stop_drain_locked(v);
        AMediaCodec_stop(v->codec);
        AMediaCodec_delete(v->codec);
        v->codec = NULL;
    }
    delete_placeholder_locked(v); /* after the decoder: it may still render into the placeholder */
}

/* The placeholder's window, created on first use at the stream's size; NULL when it cannot be created. */
static ANativeWindow *placeholder_window_locked(ac_mc_video *v) {
    if (!v->placeholder) {
        AImageReader *reader = NULL;
        media_status_t status =
            AImageReader_newWithUsage((int32_t)v->width, (int32_t)v->height, AIMAGE_FORMAT_PRIVATE,
                                      AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE, PLACEHOLDER_IMAGES, &reader);
        if (status != AMEDIA_OK || !reader) {
            ac_android_log(AC_LOG_WARN, "video: no placeholder window (%d)", status);
            return NULL;
        }
        v->placeholder = reader;
    }
    ANativeWindow *window = NULL;
    if (AImageReader_getWindow(v->placeholder, &window) != AMEDIA_OK) {
        return NULL;
    }
    return window;
}

/*
 * Moves the running decoder onto window, or onto the placeholder when window is NULL, so the decoder and its
 * reference pictures survive a detach: the client sends one IDR per stream, so a new decoder could only guess the
 * picture back from P slices. The drain thread is stopped around the move, so no picture is rendered into the
 * placeholder and none is lost to the real window. False when the move failed (the decoder is left as it was).
 */
static bool move_codec_locked(ac_mc_video *v, ANativeWindow *window) {
    ANativeWindow *target = window ? window : placeholder_window_locked(v);
    if (!target) {
        return false;
    }
    stop_drain_locked(v);
    bool moved = AMediaCodec_setOutputSurface(v->codec, target) == AMEDIA_OK;
    if (moved) {
        atomic_store(&v->offscreen, window == NULL);
        if (window) {
            reset_timeline(v); /* frames decoded off screen moved the clock on */
            if (v->placeholder) {
                AImageReader_delete(v->placeholder);
                v->placeholder = NULL;
            }
        }
    }
    if (start_drain_locked(v) != AC_OK) {
        return false;
    }
    return moved;
}

/* Starts a decoder for the current configuration on the current window. */
static int start_codec_locked(ac_mc_video *v) {
    AMediaCodec *codec = AMediaCodec_createDecoderByType(mime_of(v->codec_type));
    if (!codec) {
        ac_android_log(AC_LOG_ERROR, "video: no decoder for %s", mime_of(v->codec_type));
        return AC_ERR_UNSUPPORTED;
    }
    AMediaFormat *format = AMediaFormat_new();
    if (!format) {
        AMediaCodec_delete(codec);
        return AC_ERR_NOMEM;
    }
    uint32_t max_w = v->width > DEFAULT_WIDTH ? v->width : DEFAULT_WIDTH;
    uint32_t max_h = v->height > DEFAULT_HEIGHT ? v->height : DEFAULT_HEIGHT;
    uint32_t input_size = v->width * v->height * 3u / 2u;
    if (input_size < MIN_INPUT_SIZE) {
        input_size = MIN_INPUT_SIZE;
    }
    AMediaFormat_setString(format, KEY_MIME, mime_of(v->codec_type));
    AMediaFormat_setInt32(format, KEY_WIDTH, (int32_t)v->width);
    AMediaFormat_setInt32(format, KEY_HEIGHT, (int32_t)v->height);
    AMediaFormat_setInt32(format, KEY_MAX_WIDTH, (int32_t)max_w);
    AMediaFormat_setInt32(format, KEY_MAX_HEIGHT, (int32_t)max_h);
    AMediaFormat_setInt32(format, KEY_MAX_INPUT_SIZE, (int32_t)input_size);
    AMediaFormat_setInt32(format, KEY_LOW_LATENCY, 1);
    AMediaFormat_setInt32(format, KEY_PRIORITY, 0); /* real time */
    media_status_t status = AMediaCodec_configure(codec, format, v->window, NULL, 0);
    AMediaFormat_delete(format);
    if (status != AMEDIA_OK) {
        /* Most often the window is still connected to another producer (a CPU lock, an EGL surface, an old
         * decoder): the decoder cannot render into it, and the screen would stay black. */
        ac_android_log(AC_LOG_ERROR, "video: decoder %s cannot be configured on the window (%d), is another producer "
                       "still connected to it?", mime_of(v->codec_type), status);
        AMediaCodec_delete(codec);
        return AC_ERR_IO;
    }
    status = AMediaCodec_start(codec);
    if (status != AMEDIA_OK) {
        ac_android_log(AC_LOG_ERROR, "video: decoder %s failed to start (%d)", mime_of(v->codec_type), status);
        AMediaCodec_delete(codec);
        return AC_ERR_IO;
    }
    v->codec = codec;
    v->need_random_access = true;
    v->inject_params = true;
    reset_timeline(v);
    int r = start_drain_locked(v);
    if (r != AC_OK) {
        delete_codec_locked(v);
        return r;
    }
    ac_android_log(AC_LOG_INFO, "video: %s %ux%u started", mime_of(v->codec_type), v->width, v->height);
    return AC_OK;
}

/*
 * Fills the window with opaque black and posts it, through EGL, and leaves no producer connected to it. The window
 * must not be connected to a decoder. A window takes one producer API at a time: a CPU lock (ANativeWindow_lock)
 * would connect the CPU API for good, as the NDK has no call to disconnect it, and the next session's decoder could
 * not connect (configure fails, "already connected"). An EGL window surface disconnects when it is destroyed and no
 * longer current, so every path below ends with the surface released. The display stays initialized: it is shared
 * with the process's UI renderer, and eglTerminate would be the UI's to call.
 */
static void paint_black_locked(ac_mc_video *v) {
    ANativeWindow *window = v->window;
    if (!window) {
        return;
    }
    /* Back to the window's own size in an RGBA format: the decoder may have left a YUV geometry. */
    ANativeWindow_setBuffersGeometry(window, 0, 0, WINDOW_FORMAT_RGBA_8888);
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, NULL, NULL)) {
        ac_android_log(AC_LOG_WARN, "video: no EGL display to clear the window (0x%x)", (unsigned)eglGetError());
        return;
    }
    static const EGLint config_attribs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                                            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
                                            EGL_NONE};
    static const EGLint context_attribs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLConfig config = NULL;
    EGLint configs = 0;
    if (!eglChooseConfig(display, config_attribs, &config, 1, &configs) || configs < 1) {
        ac_android_log(AC_LOG_WARN, "video: no EGL config to clear the window (0x%x)", (unsigned)eglGetError());
        return;
    }
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attribs);
    if (context == EGL_NO_CONTEXT) {
        ac_android_log(AC_LOG_WARN, "video: no EGL context to clear the window (0x%x)", (unsigned)eglGetError());
        return;
    }
    EGLSurface surface = eglCreateWindowSurface(display, config, window, NULL);
    if (surface == EGL_NO_SURFACE) {
        ac_android_log(AC_LOG_WARN, "video: cannot open the window to clear it (0x%x)", (unsigned)eglGetError());
        eglDestroyContext(display, context);
        return;
    }
    if (eglMakeCurrent(display, surface, surface, context)) {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        if (!eglSwapBuffers(display, surface)) {
            ac_android_log(AC_LOG_WARN, "video: cannot post the cleared window (0x%x)", (unsigned)eglGetError());
        }
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    } else {
        ac_android_log(AC_LOG_WARN, "video: cannot draw into the window to clear it (0x%x)", (unsigned)eglGetError());
    }
    /* Destroying the surface disconnects the window, which is free again for the next decoder. */
    eglDestroySurface(display, surface);
    eglDestroyContext(display, context);
    eglReleaseThread();
}

/* ---- Sink ------------------------------------------------------------------------------------------------- */

static int sink_configure(void *ctx, int32_t codec, uint32_t width, uint32_t height) {
    ac_mc_video *v = ctx;
    if (codec != AC_CODEC_H264 && codec != AC_CODEC_H265) {
        return AC_ERR_INVALID;
    }
    if (width == 0 || height == 0) {
        width = DEFAULT_WIDTH;
        height = DEFAULT_HEIGHT;
    }
    control_lock(v);
    if (v->configured && v->codec_type == codec && v->width == width && v->height == height) {
        pthread_mutex_unlock(&v->lock);
        return AC_OK;
    }
    delete_codec_locked(v);
    if (v->params_codec != codec) {
        v->params_len = 0;
    }
    v->codec_type = codec;
    v->width = width;
    v->height = height;
    v->configured = true;
    reset_stats(v, codec, width, height);
    int r = AC_OK;
    if (v->window) {
        r = start_codec_locked(v);
        if (r != AC_OK) {
            v->configured = false;
        }
    } else {
        ac_android_log(AC_LOG_INFO, "video: %s %ux%u waits for a window", mime_of(codec), width, height);
    }
    pthread_mutex_unlock(&v->lock);
    return r;
}

static void remember_params_locked(ac_mc_video *v, const uint8_t *data, size_t len) {
    size_t n = ac_annexb_extract_params(v->codec_type, data, len, v->params, sizeof v->params);
    if (n > 0) {
        v->params_len = n;
        v->params_codec = v->codec_type;
    }
}

/*
 * Feeds one unit to the decoder. Compressed units are never dropped for a short decoder stall: the client sends one
 * random access picture per stream, so a lost P slice breaks every picture after it until the next one. When no
 * input buffer is free, the wait goes on in input_timeout_us steps up to input_budget_us in all (the UxPlay mirror
 * thread waits, and the TCP stream backs up meanwhile); between two steps, lock is handed to any waiting control
 * call, and everything is checked again (the decoder may have moved, been replaced or deleted). Only past the budget
 * is the unit dropped, counted as a timeout and logged as a warning.
 */
static int submit_unit(ac_mc_video *v, const uint8_t *annexb, size_t len, int64_t pts_ns, int64_t present_ns,
                       uint32_t flags) {
    if (!annexb || len == 0) {
        return AC_ERR_INVALID;
    }
    int64_t pts_us = pts_ns / 1000;
    int tries = 0;
    int64_t wait_start = 0;
    int64_t wait_us = 0;
    pthread_mutex_lock(&v->lock);
    for (;;) {
        if (!v->configured) {
            pthread_mutex_unlock(&v->lock);
            note_submit(v, len, pts_us, DROP_NOT_CONFIGURED, wait_us, tries > 1, false, false);
            return AC_ERR_STATE;
        }
        if (annexb[0] != 0) {
            /* No start code: UxPlay sets the first byte to 1 when it could not decrypt the unit. Feeding it would
             * corrupt the picture, so it is dropped like UxPlay's own renderer does. */
            pthread_mutex_unlock(&v->lock);
            note_submit(v, len, pts_us, DROP_INVALID, 0, false, false, false);
            return AC_OK;
        }
        ac_annexb_info info = ac_annexb_scan(v->codec_type, annexb, len);
        if (flags & AC_UNIT_KEYFRAME) {
            info.has_random_access = true; /* the sender knows its random access pictures */
        }
        if (info.has_params) {
            remember_params_locked(v, annexb, len);
        }
        /* A (re)started decoder without a random access picture yet still decodes when the parameter sets are
         * known: the client sends one IDR per stream, so waiting for the next one would freeze the picture for
         * good. The picture comes back as the client's P slices refresh it. Only a decoder with no parameter sets
         * at all waits. */
        bool have_params = v->params_len > 0 && v->params_codec == v->codec_type;
        if (!v->codec || (v->need_random_access && !info.has_random_access && !info.has_params && !have_params)) {
            int reason = v->codec ? DROP_WAIT_RANDOM_ACCESS : DROP_NO_DECODER; /* read under the lock */
            pthread_mutex_unlock(&v->lock);
            note_submit(v, len, pts_us, reason, wait_us, tries > 1, info.has_random_access, false);
            return AC_OK;
        }
        bool blind = v->need_random_access && !info.has_random_access;
        if (tries == 0) {
            wait_start = now(v);
        }
        ssize_t index = AMediaCodec_dequeueInputBuffer(v->codec, v->input_timeout_us);
        tries++;
        wait_us = (now(v) - wait_start) / 1000;
        if (index < 0) {
            bool spent = (int64_t)tries * v->input_timeout_us >= v->input_budget_us || wait_us >= v->input_budget_us;
            if (index != AMEDIACODEC_INFO_TRY_AGAIN_LATER || spent) {
                pthread_mutex_unlock(&v->lock);
                ac_android_log(AC_LOG_WARN,
                               "video: no input buffer after %lld us (%d tries, code %zd): unit of %zu bytes"
                               " dropped, the picture may break until the next random access picture",
                               (long long)wait_us, tries, index, len);
                note_submit(v, len, pts_us, DROP_INPUT_TIMEOUT, wait_us, tries > 1, info.has_random_access, false);
                return AC_ERR_TIMEOUT;
            }
            /* Hand lock over to a control call waiting for it, then look at everything again. */
            pthread_mutex_unlock(&v->lock);
            while (atomic_load(&v->control_waiting) > 0) {
                struct timespec ts = {0, CONTROL_POLL_NS};
                nanosleep(&ts, NULL);
            }
            pthread_mutex_lock(&v->lock);
            continue;
        }
        size_t capacity = 0;
        uint8_t *buffer = AMediaCodec_getInputBuffer(v->codec, (size_t)index, &capacity);
        bool inject = v->inject_params && !info.has_params && v->params_len > 0 && v->params_codec == v->codec_type;
        size_t prefix = inject ? v->params_len : 0;
        if (!buffer || prefix + len > capacity) {
            /* Give the buffer back empty: the unit is dropped. */
            AMediaCodec_queueInputBuffer(v->codec, (size_t)index, 0, 0, (uint64_t)pts_us, 0);
            pthread_mutex_unlock(&v->lock);
            ac_android_log(AC_LOG_WARN, "video: unit of %zu bytes does not fit the input buffer (%zu)", len,
                           capacity);
            note_submit(v, len, pts_us, DROP_TOO_BIG, wait_us, tries > 1, info.has_random_access, false);
            return AC_ERR_NOMEM;
        }
        if (prefix > 0) {
            memcpy(buffer, v->params, prefix);
        }
        memcpy(buffer + prefix, annexb, len);
        /* Before queueing: the drain thread may take the picture out at once and look its present time up. */
        pthread_mutex_lock(&v->stats_lock);
        present_unit *pu = &v->presents[v->presents_next];
        pu->pts_us = pts_us;
        pu->present_ns = present_ns > 0 ? present_ns : 0;
        pu->used = true;
        v->presents_next = (v->presents_next + 1) % PENDING_MAX;
        pthread_mutex_unlock(&v->stats_lock);
        AMediaCodec_queueInputBuffer(v->codec, (size_t)index, 0, prefix + len, (uint64_t)pts_us, 0);
        if (info.has_random_access) {
            v->need_random_access = false;
        }
        v->inject_params = false; /* once in front of the first unit is enough: the decoder keeps them */
        pthread_mutex_unlock(&v->lock);
        note_submit(v, len, pts_us, -1, wait_us, tries > 1, info.has_random_access, blind);
        return AC_OK;
    }
}

static int sink_submit(void *ctx, const uint8_t *annexb, size_t len, int64_t pts_ns) {
    return submit_unit(ctx, annexb, len, pts_ns, 0, 0);
}

/*
 * submit with the sender's timing (ac_media_unit, aircast.h): the same input path as sink_submit, so a compressed
 * unit is never dropped for a short stall; only the render time differs (see render_time_locked). present_ns 0
 * falls back to the timeline. AC_UNIT_DISCONTINUITY forgets the timeline's anchor before the unit; AC_UNIT_KEYFRAME
 * marks the unit as a random access picture even when the scan does not see one.
 */
static int sink_submit_timed(void *ctx, const ac_media_unit *unit) {
    ac_mc_video *v = ctx;
    if (!unit || unit->size < sizeof *unit) {
        return AC_ERR_INVALID;
    }
    if (unit->flags & AC_UNIT_DISCONTINUITY) {
        pthread_mutex_lock(&v->stats_lock);
        v->anchored = false;
        pthread_mutex_unlock(&v->stats_lock);
    }
    return submit_unit(v, unit->data, unit->len, unit->pts_ns, unit->present_ns, unit->flags);
}

/*
 * Resets the render timeline only. UxPlay calls video_flush whenever any connection closes (lib/raop.c
 * conn_destroy), also a second client's short GET /info or pair-pin-start connection while a mirror runs. The
 * client sends one IDR per stream and some hardware decoders output nothing from P slices without references, so
 * flushing the decoder would lose the picture for good. A real end of the stream comes as stop_and_clear.
 */
static void sink_flush(void *ctx) {
    ac_mc_video *v = ctx;
    reset_timeline(v);
}

static void sink_stop_and_clear(void *ctx, int32_t reason) {
    ac_mc_video *v = ctx;
    control_lock(v);
    delete_codec_locked(v); /* first: a window still connected to the decoder cannot be locked */
    v->configured = false;
    if (reason != AC_STOP_WATCHDOG) {
        /* The session is over; after a watchdog clear it goes on, and its frames may come back as P slices. */
        v->params_len = 0;
        v->params_codec = 0;
    }
    reset_stats(v, 0, 0, 0);
    paint_black_locked(v);
    pthread_mutex_unlock(&v->lock);
    ac_android_log(AC_LOG_INFO, "video: stopped and cleared (reason %d)", reason);
}

/* ---- Public API ------------------------------------------------------------------------------------------- */

ac_mc_video *ac_mc_video_create(const ac_mc_options *options) {
    ac_mc_video *v = calloc(1, sizeof *v);
    if (!v) {
        return NULL;
    }
    v->now_ns = monotonic_ns;
    v->input_timeout_us = DEFAULT_INPUT_TIMEOUT_US;
    v->input_budget_us = DEFAULT_INPUT_BUDGET_US;
    if (options && options->size >= sizeof *options) {
        if (options->now_ns) {
            v->now_ns = options->now_ns;
            v->clock_ctx = options->clock_ctx;
        }
        v->manual_drain = options->manual_drain;
        if (options->input_timeout_us > 0) {
            v->input_timeout_us = options->input_timeout_us;
        }
        if (options->input_budget_us > 0) {
            v->input_budget_us = options->input_budget_us;
        }
    }
    if (pthread_mutex_init(&v->lock, NULL) != 0) {
        free(v);
        return NULL;
    }
    if (pthread_mutex_init(&v->stats_lock, NULL) != 0) {
        pthread_mutex_destroy(&v->lock);
        free(v);
        return NULL;
    }
    atomic_init(&v->drain_stop, false);
    atomic_init(&v->offscreen, false);
    atomic_init(&v->control_waiting, 0);
    v->sink.size = sizeof v->sink;
    v->sink.ctx = v;
    v->sink.configure = sink_configure;
    v->sink.submit = sink_submit;
    v->sink.flush = sink_flush;
    v->sink.stop_and_clear = sink_stop_and_clear;
    v->sink.stats = sink_stats;
    v->sink.submit_timed = sink_submit_timed;
    v->window_start_ns = now(v);
    return v;
}

void ac_mc_video_destroy(ac_mc_video *v) {
    if (!v) {
        return;
    }
    control_lock(v);
    delete_codec_locked(v);
    if (v->window) {
        ANativeWindow_release(v->window);
        v->window = NULL;
    }
    pthread_mutex_unlock(&v->lock);
    pthread_mutex_destroy(&v->stats_lock);
    pthread_mutex_destroy(&v->lock);
    free(v);
}

const ac_video_sink *ac_mc_video_sink(ac_mc_video *v) {
    return v ? &v->sink : NULL;
}

void ac_mc_video_set_window(ac_mc_video *v, ANativeWindow *window) {
    control_lock(v);
    if (window == v->window) {
        pthread_mutex_unlock(&v->lock);
        return;
    }
    if (window) {
        ANativeWindow_acquire(window);
    }
    ANativeWindow *old = v->window;
    if (v->codec && !move_codec_locked(v, window)) {
        /* The decoder could not move: no decoder may touch the old window once this returns. */
        delete_codec_locked(v);
    }
    v->window = window;
    if (!v->codec && window && v->configured && start_codec_locked(v) != AC_OK) {
        v->configured = false;
    }
    if (old) {
        ANativeWindow_release(old);
    }
    pthread_mutex_unlock(&v->lock);
    ac_android_log(AC_LOG_INFO, "video: window %s", window ? "attached" : "detached");
}

void ac_mc_video_set_av_offset_ms(ac_mc_video *v, int32_t offset_ms) {
    if (offset_ms < -AV_OFFSET_LIMIT_MS) {
        offset_ms = -AV_OFFSET_LIMIT_MS;
    }
    if (offset_ms > AV_OFFSET_LIMIT_MS) {
        offset_ms = AV_OFFSET_LIMIT_MS;
    }
    pthread_mutex_lock(&v->stats_lock);
    v->av_offset_ms = offset_ms;
    pthread_mutex_unlock(&v->stats_lock);
}

int ac_mc_video_drain_once(ac_mc_video *v, int64_t timeout_us) {
    pthread_mutex_lock(&v->lock);
    int r = v->codec ? drain_codec(v, v->codec, timeout_us) : 0;
    pthread_mutex_unlock(&v->lock);
    return r;
}
