/* The Android PCM output over AAudio, pull mode. See audio_aaudio.h. */
#include "audio_aaudio.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <aaudio/AAudio.h>

#include "log_android.h"

#define MAX_CHANNELS 2
#define RETRY_NS INT64_C(250000000)
#define NS_PER_S INT64_C(1000000000)

struct ac_aaudio {
    ac_pcm_output port;
    int64_t (*now_ns)(void *clock_ctx);
    void *clock_ctx;
    uint32_t max_buffer_ms;
    bool manual_restart;

    /* Control state, under lock. */
    pthread_mutex_t lock;
    bool opened;
    bool playing;
    uint32_t rate;
    uint32_t channels;
    ac_pcm_pull_fn pull;
    void *pull_ctx;

    /* Restart thread. */
    pthread_mutex_t wake_lock;
    pthread_cond_t wake;
    bool quit;
    bool has_thread;
    pthread_t thread;

    /* Shared with the AAudio callbacks: atomics only. */
    _Atomic(AAudioStream *) stream;
    atomic_bool restart_pending;
    atomic_int_least64_t stream_written; /* frames written to the current stream */
    atomic_int_least64_t base;           /* frames written to the streams before it */
    atomic_int_least32_t burst;
    atomic_int_least32_t buffer_frames;
    atomic_int_least32_t max_frames;
    atomic_int_least32_t last_xruns;    /* underruns of the current stream already acted on */
    atomic_uint_least64_t xrun_base;    /* underruns of the streams before it */
    atomic_uint_least32_t restarts;
};

static int64_t monotonic_ns(void *ctx) {
    (void)ctx;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * NS_PER_S + ts.tv_nsec;
}

/* ---- AAudio callbacks (AAudio's threads; never block) ----------------------------------------------------- */

static void grow_buffer(ac_aaudio *a, AAudioStream *stream) {
    int32_t current = atomic_load(&a->buffer_frames);
    int32_t want = current + atomic_load(&a->burst);
    int32_t max = atomic_load(&a->max_frames);
    if (want > max) {
        want = max;
    }
    if (want > current) {
        aaudio_result_t size = AAudioStream_setBufferSizeInFrames(stream, want);
        if (size > 0) {
            atomic_store(&a->buffer_frames, size);
        }
    }
}

static aaudio_data_callback_result_t on_data(AAudioStream *stream, void *user, void *audio, int32_t frames) {
    ac_aaudio *a = user;
    if (frames <= 0) {
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    if (stream != atomic_load(&a->stream)) {
        /* A stream being replaced: play silence and let it end. */
        memset(audio, 0, sizeof(int16_t) * (size_t)frames * a->channels);
        return AAUDIO_CALLBACK_RESULT_STOP;
    }
    int64_t written = atomic_load(&a->stream_written);
    int64_t position = 0;
    int64_t time_ns = 0;
    int64_t first_ns;
    if (AAudioStream_getTimestamp(stream, CLOCK_MONOTONIC, &position, &time_ns) == AAUDIO_OK && time_ns > 0 &&
        position >= 0) {
        first_ns = time_ns + (written - position) * NS_PER_S / (int64_t)a->rate;
    } else {
        /* No timestamp (warming up, route change): what is written now is heard after the buffer. */
        first_ns = a->now_ns(a->clock_ctx) + (int64_t)atomic_load(&a->buffer_frames) * NS_PER_S / (int64_t)a->rate;
    }
    a->pull(a->pull_ctx, audio, (uint32_t)frames, first_ns);
    atomic_store(&a->stream_written, written + frames);

    int32_t xruns = AAudioStream_getXRunCount(stream);
    if (xruns > atomic_load(&a->last_xruns)) {
        atomic_store(&a->last_xruns, xruns);
        grow_buffer(a, stream);
    }
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

static void on_error(AAudioStream *stream, void *user, aaudio_result_t error) {
    ac_aaudio *a = user;
    (void)error;
    if (stream != atomic_load(&a->stream)) {
        return;
    }
    atomic_store(&a->restart_pending, true);
    pthread_mutex_lock(&a->wake_lock);
    pthread_cond_signal(&a->wake);
    pthread_mutex_unlock(&a->wake_lock);
}

/* ---- Streams (under lock) --------------------------------------------------------------------------------- */

static int open_stream_locked(ac_aaudio *a, AAudioStream **out) {
    AAudioStreamBuilder *builder = NULL;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder) {
        return AC_ERR_IO;
    }
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setSampleRate(builder, (int32_t)a->rate);
    AAudioStreamBuilder_setChannelCount(builder, (int32_t)a->channels);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_MEDIA);
    AAudioStreamBuilder_setContentType(builder, AAUDIO_CONTENT_TYPE_MUSIC);
    AAudioStreamBuilder_setDataCallback(builder, on_data, a);
    AAudioStreamBuilder_setErrorCallback(builder, on_error, a);
    AAudioStream *stream = NULL;
    aaudio_result_t result = AAudioStreamBuilder_openStream(builder, &stream);
    AAudioStreamBuilder_delete(builder);
    if (result != AAUDIO_OK || !stream) {
        ac_android_log(AC_LOG_ERROR, "audio: AAudio stream refused (%d)", result);
        return AC_ERR_IO;
    }
    int32_t rate = AAudioStream_getSampleRate(stream);
    int32_t channels = AAudioStream_getChannelCount(stream);
    if (rate != (int32_t)a->rate || channels != (int32_t)a->channels) {
        ac_android_log(AC_LOG_ERROR, "audio: AAudio stream opened at %d Hz %d ch, %u Hz %u ch asked", rate, channels,
                       a->rate, a->channels);
        AAudioStream_close(stream);
        return AC_ERR_UNSUPPORTED;
    }
    int32_t burst = AAudioStream_getFramesPerBurst(stream);
    int32_t capacity = AAudioStream_getBufferCapacityInFrames(stream);
    if (burst <= 0) {
        burst = 192;
    }
    int32_t max = (int32_t)((int64_t)a->rate * a->max_buffer_ms / 1000);
    if (capacity > 0 && max > capacity) {
        max = capacity;
    }
    if (max < 2 * burst) {
        max = 2 * burst;
    }
    int32_t size = AAudioStream_setBufferSizeInFrames(stream, 2 * burst);
    if (size <= 0) {
        size = AAudioStream_getBufferSizeInFrames(stream);
    }
    atomic_store(&a->burst, burst);
    atomic_store(&a->max_frames, max);
    atomic_store(&a->buffer_frames, size > 0 ? size : 2 * burst);
    atomic_store(&a->last_xruns, 0);
    atomic_store(&a->stream_written, 0);
    *out = stream;
    return AC_OK;
}

/* Closes the current stream, keeping its frame and underrun counts. */
static void close_stream_locked(ac_aaudio *a) {
    AAudioStream *stream = atomic_exchange(&a->stream, NULL);
    if (!stream) {
        return;
    }
    int32_t xruns = AAudioStream_getXRunCount(stream);
    AAudioStream_close(stream); /* returns once its callback is done */
    if (xruns > 0) {
        atomic_fetch_add(&a->xrun_base, (uint64_t)xruns);
    }
    atomic_fetch_add(&a->base, atomic_exchange(&a->stream_written, 0));
}

static bool restart_locked(ac_aaudio *a) {
    if (!atomic_exchange(&a->restart_pending, false) || !a->opened) {
        return false;
    }
    close_stream_locked(a);
    AAudioStream *stream = NULL;
    if (open_stream_locked(a, &stream) != AC_OK) {
        atomic_store(&a->restart_pending, true);
        return false;
    }
    atomic_store(&a->stream, stream);
    if (a->playing && AAudioStream_requestStart(stream) != AAUDIO_OK) {
        ac_android_log(AC_LOG_WARN, "audio: AAudio stream did not start again");
        atomic_store(&a->restart_pending, true);
    }
    atomic_fetch_add(&a->restarts, 1);
    ac_android_log(AC_LOG_INFO, "audio: AAudio stream restarted (route change)");
    return true;
}

static void *restart_thread(void *arg) {
    ac_aaudio *a = arg;
    pthread_mutex_lock(&a->wake_lock);
    while (!a->quit) {
        if (!atomic_load(&a->restart_pending)) {
            pthread_cond_wait(&a->wake, &a->wake_lock);
            continue;
        }
        pthread_mutex_unlock(&a->wake_lock);
        pthread_mutex_lock(&a->lock);
        restart_locked(a);
        pthread_mutex_unlock(&a->lock);
        pthread_mutex_lock(&a->wake_lock);
        if (atomic_load(&a->restart_pending) && !a->quit) {
            /* The reopen failed: try again a little later. */
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until);
            int64_t ns = (int64_t)until.tv_nsec + RETRY_NS;
            until.tv_sec += (time_t)(ns / NS_PER_S);
            until.tv_nsec = (long)(ns % NS_PER_S);
            int rc = 0;
            while (!a->quit && rc != ETIMEDOUT) {
                rc = pthread_cond_timedwait(&a->wake, &a->wake_lock, &until);
            }
        }
    }
    pthread_mutex_unlock(&a->wake_lock);
    return NULL;
}

/* ---- ac_pcm_output ---------------------------------------------------------------------------------------- */

static int out_open(void *ctx, uint32_t sample_rate, uint32_t channels, ac_pcm_pull_fn pull, void *pull_ctx) {
    ac_aaudio *a = ctx;
    if (sample_rate == 0 || sample_rate > 192000 || channels < 1 || channels > MAX_CHANNELS || !pull) {
        return AC_ERR_INVALID;
    }
    pthread_mutex_lock(&a->lock);
    if (a->opened) {
        pthread_mutex_unlock(&a->lock);
        return AC_ERR_STATE;
    }
    a->rate = sample_rate;
    a->channels = channels;
    a->pull = pull;
    a->pull_ctx = pull_ctx;
    a->playing = false;
    atomic_store(&a->restart_pending, false);
    atomic_store(&a->base, 0);
    atomic_store(&a->xrun_base, 0);
    AAudioStream *stream = NULL;
    int result = open_stream_locked(a, &stream);
    if (result == AC_OK) {
        atomic_store(&a->stream, stream);
        a->opened = true;
        ac_android_log(AC_LOG_INFO, "audio: AAudio %u Hz %u ch, burst %d, buffer %d", sample_rate, channels,
                       (int)atomic_load(&a->burst), (int)atomic_load(&a->buffer_frames));
    }
    pthread_mutex_unlock(&a->lock);
    return result;
}

static int out_start(void *ctx) {
    ac_aaudio *a = ctx;
    pthread_mutex_lock(&a->lock);
    int result = AC_OK;
    if (!a->opened) {
        result = AC_ERR_STATE;
    } else {
        AAudioStream *stream = atomic_load(&a->stream);
        /* With no stream (a restart under way) the next stream starts playing. */
        if (stream && AAudioStream_requestStart(stream) != AAUDIO_OK) {
            result = AC_ERR_IO;
        } else {
            a->playing = true;
        }
    }
    pthread_mutex_unlock(&a->lock);
    return result;
}

static void out_stop(void *ctx) {
    ac_aaudio *a = ctx;
    pthread_mutex_lock(&a->lock);
    a->playing = false;
    AAudioStream *stream = atomic_load(&a->stream);
    if (stream) {
        AAudioStream_requestStop(stream);
    }
    pthread_mutex_unlock(&a->lock);
}

static void out_close(void *ctx) {
    ac_aaudio *a = ctx;
    pthread_mutex_lock(&a->lock);
    atomic_store(&a->restart_pending, false);
    close_stream_locked(a);
    a->opened = false;
    a->playing = false;
    pthread_mutex_unlock(&a->lock);
}

static void out_stats(void *ctx, ac_pcm_stats *out) {
    ac_aaudio *a = ctx;
    if (!out || out->size == 0) {
        return;
    }
    ac_pcm_stats s;
    memset(&s, 0, sizeof s);
    s.frame_position = -1;
    pthread_mutex_lock(&a->lock);
    AAudioStream *stream = atomic_load(&a->stream);
    int64_t base = atomic_load(&a->base);
    s.underruns = atomic_load(&a->xrun_base);
    if (stream) {
        int64_t position = 0;
        int64_t time_ns = 0;
        if (AAudioStream_getTimestamp(stream, CLOCK_MONOTONIC, &position, &time_ns) == AAUDIO_OK && time_ns > 0 &&
            position >= 0) {
            s.frame_position = base + position;
            s.time_ns = time_ns;
        }
        int32_t xruns = AAudioStream_getXRunCount(stream);
        if (xruns > 0) {
            s.underruns += (uint64_t)xruns;
        }
    }
    s.frames_written = (uint64_t)(base + atomic_load(&a->stream_written));
    if (a->opened) {
        s.buffer_frames = (uint32_t)atomic_load(&a->buffer_frames);
        s.burst_frames = (uint32_t)atomic_load(&a->burst);
    }
    pthread_mutex_unlock(&a->lock);
    uint32_t size = out->size < sizeof s ? out->size : (uint32_t)sizeof s;
    s.size = out->size;
    memcpy(out, &s, size);
}

/* ---- Public ----------------------------------------------------------------------------------------------- */

ac_aaudio *ac_aaudio_create(const ac_aaudio_options *options) {
    ac_aaudio *a = calloc(1, sizeof *a);
    if (!a) {
        return NULL;
    }
    a->now_ns = monotonic_ns;
    a->max_buffer_ms = 100;
    if (options && options->size >= sizeof *options) {
        if (options->now_ns) {
            a->now_ns = options->now_ns;
            a->clock_ctx = options->clock_ctx;
        }
        if (options->max_buffer_ms > 0) {
            a->max_buffer_ms = options->max_buffer_ms;
        }
        a->manual_restart = options->manual_restart;
    }
    pthread_mutex_init(&a->lock, NULL);
    pthread_mutex_init(&a->wake_lock, NULL);
    pthread_cond_init(&a->wake, NULL);
    atomic_init(&a->stream, NULL);
    atomic_init(&a->restart_pending, false);
    atomic_init(&a->stream_written, 0);
    atomic_init(&a->base, 0);
    atomic_init(&a->burst, 0);
    atomic_init(&a->buffer_frames, 0);
    atomic_init(&a->max_frames, 0);
    atomic_init(&a->last_xruns, 0);
    atomic_init(&a->xrun_base, 0);
    atomic_init(&a->restarts, 0);
    if (!a->manual_restart) {
        if (pthread_create(&a->thread, NULL, restart_thread, a) != 0) {
            pthread_cond_destroy(&a->wake);
            pthread_mutex_destroy(&a->wake_lock);
            pthread_mutex_destroy(&a->lock);
            free(a);
            return NULL;
        }
        a->has_thread = true;
    }
    a->port.size = sizeof a->port;
    a->port.ctx = a;
    a->port.open = out_open;
    a->port.start = out_start;
    a->port.stop = out_stop;
    a->port.close = out_close;
    a->port.stats = out_stats;
    return a;
}

void ac_aaudio_destroy(ac_aaudio *out) {
    if (!out) {
        return;
    }
    out_close(out);
    if (out->has_thread) {
        pthread_mutex_lock(&out->wake_lock);
        out->quit = true;
        pthread_cond_signal(&out->wake);
        pthread_mutex_unlock(&out->wake_lock);
        pthread_join(out->thread, NULL);
    }
    pthread_cond_destroy(&out->wake);
    pthread_mutex_destroy(&out->wake_lock);
    pthread_mutex_destroy(&out->lock);
    free(out);
}

const ac_pcm_output *ac_aaudio_output(ac_aaudio *out) {
    return out ? &out->port : NULL;
}

bool ac_aaudio_service(ac_aaudio *out) {
    if (!out) {
        return false;
    }
    pthread_mutex_lock(&out->lock);
    bool restarted = restart_locked(out);
    pthread_mutex_unlock(&out->lock);
    return restarted;
}

uint32_t ac_aaudio_restarts(ac_aaudio *out) {
    return out ? atomic_load(&out->restarts) : 0;
}
