/*
 * Fake audio NDK for host tests: AMediaCodec and AMediaFormat for the AAC decoder, AAudio output streams and the
 * adapters' log, recording every call (see fake_audio_ndk.h). Only what the audio adapters use is implemented.
 */
#include "fake_audio_ndk.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>

#include "log_android.h"

#define NAME_MAX_LEN 64
#define REFUSE_MAX 8
#define OUTPUT_SLOTS 32
#define STREAMS_MAX 64

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static char g_log[FAKE_AUDIO_LOG_MAX][FAKE_AUDIO_LINE_MAX];
static int g_count;

static void record_locked(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void record_locked(const char *fmt, ...) {
    if (g_count >= FAKE_AUDIO_LOG_MAX) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_log[g_count], FAKE_AUDIO_LINE_MAX, fmt, ap);
    va_end(ap);
    g_count++;
}

/* ---- Codec state ------------------------------------------------------------------------------------------ */

struct AMediaFormat {
    int32_t channels;
    int32_t rate;
};

struct AMediaCodec {
    char name[NAME_MAX_LEN];
    int32_t channels; /* configured */
    int32_t rate;
    int inputs;       /* inputs queued since start or flush */
    int outputs_made; /* outputs made since creation */
    bool format_announced;
    int ready[OUTPUT_SLOTS]; /* slot indexes of outputs waiting to be dequeued, in order */
    int n_ready;
    bool slot_used[OUTPUT_SLOTS];
    int16_t *slot_data[OUTPUT_SLOTS];
    size_t slot_bytes[OUTPUT_SLOTS];
    uint8_t *input;
};

static char g_names[256];
static bool g_by_type = true;
static struct {
    char name[NAME_MAX_LEN];
    char step[16];
} g_refuse[REFUSE_MAX];
static int g_n_refuse;
static int g_out_frames = 480;
static int g_out_channels = 2;
static int g_priming;
static int g_input_timeouts;
static size_t g_input_size = 8192;
static int g_output_error;
static uint8_t g_last_input[8192];
static size_t g_last_input_len;
static int g_codecs_alive;

/* ---- AAudio state ----------------------------------------------------------------------------------------- */

struct AAudioStreamBuilderStruct {
    int32_t rate;
    int32_t channels;
    int32_t format;
    int32_t sharing;
    int32_t perf;
    int32_t usage;
    int32_t content;
    AAudioStream_dataCallback data;
    void *data_user;
    AAudioStream_errorCallback error;
    void *error_user;
};

struct AAudioStreamStruct {
    struct AAudioStreamBuilderStruct settings;
    int32_t rate;
    int32_t channels;
    int32_t burst;
    int32_t capacity;
    int32_t buffer;
    int32_t xruns;
    bool started;
    bool closed;
    bool in_callback;
    bool ts_ok;
    int64_t ts_position;
    int64_t ts_time;
};

static AAudioStream *g_streams[STREAMS_MAX]; /* every stream opened since the reset, kept until then */
static int g_n_streams;
static AAudioStream *g_current;
static int g_aa_fail_open;
static bool g_aa_fail_start;
static int32_t g_aa_burst = 192;
static int32_t g_aa_capacity = 8192;
static int32_t g_aa_rate;
static int32_t g_aa_channels;

void fake_audio_reset(void) {
    pthread_mutex_lock(&g_lock);
    g_count = 0;
    g_names[0] = '\0';
    g_by_type = true;
    g_n_refuse = 0;
    g_out_frames = 480;
    g_out_channels = 2;
    g_priming = 0;
    g_input_timeouts = 0;
    g_input_size = 8192;
    g_output_error = 0;
    g_last_input_len = 0;
    g_codecs_alive = 0;
    for (int i = 0; i < g_n_streams; i++) {
        free(g_streams[i]);
    }
    g_n_streams = 0;
    g_current = NULL;
    g_aa_fail_open = 0;
    g_aa_fail_start = false;
    g_aa_burst = 192;
    g_aa_capacity = 8192;
    g_aa_rate = 0;
    g_aa_channels = 0;
    pthread_mutex_unlock(&g_lock);
}

int fake_audio_count(void) {
    pthread_mutex_lock(&g_lock);
    int n = g_count;
    pthread_mutex_unlock(&g_lock);
    return n;
}

const char *fake_audio_line(int i) {
    static _Thread_local char copy[FAKE_AUDIO_LINE_MAX];
    pthread_mutex_lock(&g_lock);
    if (i >= 0 && i < g_count) {
        memcpy(copy, g_log[i], FAKE_AUDIO_LINE_MAX);
    } else {
        copy[0] = '\0';
    }
    pthread_mutex_unlock(&g_lock);
    return copy;
}

int fake_audio_find(const char *prefix, int from) {
    size_t n = strlen(prefix);
    pthread_mutex_lock(&g_lock);
    int found = -1;
    for (int i = from < 0 ? 0 : from; i < g_count; i++) {
        if (strncmp(g_log[i], prefix, n) == 0) {
            found = i;
            break;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return found;
}

int fake_audio_count_prefix(const char *prefix) {
    size_t n = strlen(prefix);
    pthread_mutex_lock(&g_lock);
    int count = 0;
    for (int i = 0; i < g_count; i++) {
        if (strncmp(g_log[i], prefix, n) == 0) {
            count++;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return count;
}

void fake_audio_dump(void) {
    pthread_mutex_lock(&g_lock);
    fprintf(stderr, "--- fake audio NDK call log (%d lines)\n", g_count);
    for (int i = 0; i < g_count; i++) {
        fprintf(stderr, "%4d %s\n", i, g_log[i]);
    }
    pthread_mutex_unlock(&g_lock);
}

/* ---- Log -------------------------------------------------------------------------------------------------- */

void ac_android_vlog(int32_t level, const char *fmt, va_list ap) {
    char text[FAKE_AUDIO_LINE_MAX];
    vsnprintf(text, sizeof text, fmt, ap);
    pthread_mutex_lock(&g_lock);
    record_locked("log %d %s", (int)level, text);
    pthread_mutex_unlock(&g_lock);
}

void ac_android_log(int32_t level, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    ac_android_vlog(level, fmt, ap);
    va_end(ap);
}

/* ---- Codec knobs ------------------------------------------------------------------------------------------ */

void fake_audio_codec_names(const char *names) {
    pthread_mutex_lock(&g_lock);
    snprintf(g_names, sizeof g_names, "%s", names ? names : "");
    pthread_mutex_unlock(&g_lock);
}

void fake_audio_codec_by_type(bool available) {
    pthread_mutex_lock(&g_lock);
    g_by_type = available;
    pthread_mutex_unlock(&g_lock);
}

void fake_audio_codec_refuse(const char *name, const char *step) {
    pthread_mutex_lock(&g_lock);
    if (g_n_refuse < REFUSE_MAX) {
        snprintf(g_refuse[g_n_refuse].name, NAME_MAX_LEN, "%s", name);
        snprintf(g_refuse[g_n_refuse].step, sizeof g_refuse[g_n_refuse].step, "%s", step);
        g_n_refuse++;
    }
    pthread_mutex_unlock(&g_lock);
}

void fake_audio_codec_output(int frames, int channels, int priming) {
    pthread_mutex_lock(&g_lock);
    g_out_frames = frames;
    g_out_channels = channels;
    g_priming = priming;
    pthread_mutex_unlock(&g_lock);
}

void fake_audio_codec_input_timeouts(int count) {
    pthread_mutex_lock(&g_lock);
    g_input_timeouts = count;
    pthread_mutex_unlock(&g_lock);
}

void fake_audio_codec_input_size(size_t size) {
    pthread_mutex_lock(&g_lock);
    g_input_size = size;
    pthread_mutex_unlock(&g_lock);
}

void fake_audio_codec_output_error(int status) {
    pthread_mutex_lock(&g_lock);
    g_output_error = status;
    pthread_mutex_unlock(&g_lock);
}

int16_t fake_audio_sample(int output, int frame, int channel) {
    int v = ((output + 1) * 100 + frame) % 30000;
    return (int16_t)(channel % 2 ? -v : v) + (int16_t)(channel / 2);
}

size_t fake_audio_last_input(uint8_t *out, size_t cap) {
    pthread_mutex_lock(&g_lock);
    size_t n = g_last_input_len < cap ? g_last_input_len : cap;
    memcpy(out, g_last_input, n);
    size_t total = g_last_input_len;
    pthread_mutex_unlock(&g_lock);
    return total;
}

int fake_audio_codecs_alive(void) {
    pthread_mutex_lock(&g_lock);
    int n = g_codecs_alive;
    pthread_mutex_unlock(&g_lock);
    return n;
}

static bool refused_locked(const char *name, const char *step) {
    for (int i = 0; i < g_n_refuse; i++) {
        if (strcmp(g_refuse[i].name, name) == 0 && strcmp(g_refuse[i].step, step) == 0) {
            return true;
        }
    }
    return false;
}

static bool name_known_locked(const char *name) {
    size_t n = strlen(name);
    const char *p = g_names;
    while (*p) {
        const char *end = strchr(p, ',');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len == n && strncmp(p, name, n) == 0) {
            return true;
        }
        p += len + (end ? 1 : 0);
    }
    return false;
}

/* ---- AMediaFormat ----------------------------------------------------------------------------------------- */

AMediaFormat *AMediaFormat_new(void) {
    return calloc(1, sizeof(AMediaFormat));
}

media_status_t AMediaFormat_delete(AMediaFormat *format) {
    free(format);
    return AMEDIA_OK;
}

void AMediaFormat_setInt32(AMediaFormat *format, const char *name, int32_t value) {
    if (strcmp(name, "channel-count") == 0) {
        format->channels = value;
    } else if (strcmp(name, "sample-rate") == 0) {
        format->rate = value;
    }
    pthread_mutex_lock(&g_lock);
    record_locked("format %s=%d", name, (int)value);
    pthread_mutex_unlock(&g_lock);
}

void AMediaFormat_setString(AMediaFormat *format, const char *name, const char *value) {
    (void)format;
    pthread_mutex_lock(&g_lock);
    record_locked("format %s=%s", name, value);
    pthread_mutex_unlock(&g_lock);
}

void AMediaFormat_setBuffer(AMediaFormat *format, const char *name, const void *data, size_t size) {
    (void)format;
    char hex[2 * 32 + 1];
    size_t n = size < 32 ? size : 32;
    for (size_t i = 0; i < n; i++) {
        snprintf(hex + 2 * i, 3, "%02x", ((const uint8_t *)data)[i]);
    }
    hex[2 * n] = '\0';
    pthread_mutex_lock(&g_lock);
    record_locked("format %s=%s", name, hex);
    pthread_mutex_unlock(&g_lock);
}

bool AMediaFormat_getInt32(AMediaFormat *format, const char *name, int32_t *out) {
    if (strcmp(name, "channel-count") == 0 && format->channels > 0) {
        *out = format->channels;
        return true;
    }
    if (strcmp(name, "sample-rate") == 0 && format->rate > 0) {
        *out = format->rate;
        return true;
    }
    return false;
}

/* ---- AMediaCodec ------------------------------------------------------------------------------------------ */

static AMediaCodec *new_codec_locked(const char *name) {
    AMediaCodec *codec = calloc(1, sizeof *codec);
    if (!codec) {
        abort();
    }
    snprintf(codec->name, sizeof codec->name, "%s", name);
    codec->input = calloc(1, g_input_size > 0 ? g_input_size : 1);
    if (!codec->input) {
        abort();
    }
    g_codecs_alive++;
    return codec;
}

AMediaCodec *AMediaCodec_createCodecByName(const char *name) {
    pthread_mutex_lock(&g_lock);
    AMediaCodec *codec = NULL;
    if (name_known_locked(name)) {
        record_locked("codec-by-name %s", name);
        codec = new_codec_locked(name);
    } else {
        record_locked("codec-by-name-missing %s", name);
    }
    pthread_mutex_unlock(&g_lock);
    return codec;
}

AMediaCodec *AMediaCodec_createDecoderByType(const char *mime_type) {
    pthread_mutex_lock(&g_lock);
    AMediaCodec *codec = NULL;
    if (g_by_type) {
        record_locked("codec-by-type %s", mime_type);
        codec = new_codec_locked(mime_type);
    } else {
        record_locked("codec-by-type-missing %s", mime_type);
    }
    pthread_mutex_unlock(&g_lock);
    return codec;
}

static void drop_outputs_locked(AMediaCodec *codec) {
    for (int i = 0; i < OUTPUT_SLOTS; i++) {
        free(codec->slot_data[i]);
        codec->slot_data[i] = NULL;
        codec->slot_used[i] = false;
    }
    codec->n_ready = 0;
}

media_status_t AMediaCodec_delete(AMediaCodec *codec) {
    pthread_mutex_lock(&g_lock);
    record_locked("delete %s", codec->name);
    drop_outputs_locked(codec);
    free(codec->input);
    free(codec);
    g_codecs_alive--;
    pthread_mutex_unlock(&g_lock);
    return AMEDIA_OK;
}

media_status_t AMediaCodec_configure(AMediaCodec *codec, const AMediaFormat *format, ANativeWindow *surface,
                                     AMediaCrypto *crypto, uint32_t flags) {
    (void)surface;
    (void)crypto;
    (void)flags;
    pthread_mutex_lock(&g_lock);
    media_status_t status = AMEDIA_OK;
    if (refused_locked(codec->name, "configure")) {
        record_locked("configure-refused %s", codec->name);
        status = AMEDIA_ERROR_UNSUPPORTED;
    } else {
        record_locked("configure %s", codec->name);
        codec->channels = format->channels;
        codec->rate = format->rate;
    }
    pthread_mutex_unlock(&g_lock);
    return status;
}

media_status_t AMediaCodec_start(AMediaCodec *codec) {
    pthread_mutex_lock(&g_lock);
    media_status_t status = AMEDIA_OK;
    if (refused_locked(codec->name, "start")) {
        record_locked("start-refused %s", codec->name);
        status = AMEDIA_ERROR_UNKNOWN;
    } else {
        record_locked("start %s", codec->name);
    }
    pthread_mutex_unlock(&g_lock);
    return status;
}

media_status_t AMediaCodec_stop(AMediaCodec *codec) {
    pthread_mutex_lock(&g_lock);
    record_locked("stop %s", codec->name);
    pthread_mutex_unlock(&g_lock);
    return AMEDIA_OK;
}

media_status_t AMediaCodec_flush(AMediaCodec *codec) {
    pthread_mutex_lock(&g_lock);
    record_locked("flush %s", codec->name);
    drop_outputs_locked(codec);
    codec->inputs = 0;
    pthread_mutex_unlock(&g_lock);
    return AMEDIA_OK;
}

ssize_t AMediaCodec_dequeueInputBuffer(AMediaCodec *codec, int64_t timeoutUs) {
    (void)codec;
    (void)timeoutUs;
    pthread_mutex_lock(&g_lock);
    ssize_t index = 0;
    if (g_input_timeouts > 0) {
        g_input_timeouts--;
        index = AMEDIACODEC_INFO_TRY_AGAIN_LATER;
    }
    pthread_mutex_unlock(&g_lock);
    return index;
}

uint8_t *AMediaCodec_getInputBuffer(AMediaCodec *codec, size_t idx, size_t *out_size) {
    (void)idx;
    pthread_mutex_lock(&g_lock);
    *out_size = g_input_size;
    pthread_mutex_unlock(&g_lock);
    return codec->input;
}

media_status_t AMediaCodec_queueInputBuffer(AMediaCodec *codec, size_t idx, off_t offset, size_t size, uint64_t time,
                                            uint32_t flags) {
    (void)idx;
    (void)offset;
    (void)flags;
    pthread_mutex_lock(&g_lock);
    record_locked("queue-input size=%zu pts=%llu", size, (unsigned long long)time);
    size_t n = size < sizeof g_last_input ? size : sizeof g_last_input;
    memcpy(g_last_input, codec->input, n);
    g_last_input_len = size;
    if (size > 0) {
        codec->inputs++;
        if (codec->inputs > g_priming) {
            int slot = -1;
            for (int i = 0; i < OUTPUT_SLOTS && slot < 0; i++) {
                if (!codec->slot_used[i]) {
                    slot = i;
                }
            }
            if (slot >= 0) {
                size_t bytes = sizeof(int16_t) * (size_t)g_out_frames * (size_t)g_out_channels;
                int16_t *data = malloc(bytes > 0 ? bytes : 1);
                if (!data) {
                    abort();
                }
                for (int f = 0; f < g_out_frames; f++) {
                    for (int c = 0; c < g_out_channels; c++) {
                        data[f * g_out_channels + c] = fake_audio_sample(codec->outputs_made, f, c);
                    }
                }
                codec->outputs_made++;
                codec->slot_used[slot] = true;
                codec->slot_data[slot] = data;
                codec->slot_bytes[slot] = bytes;
                codec->ready[codec->n_ready++] = slot;
            }
        }
    }
    pthread_mutex_unlock(&g_lock);
    return AMEDIA_OK;
}

ssize_t AMediaCodec_dequeueOutputBuffer(AMediaCodec *codec, AMediaCodecBufferInfo *info, int64_t timeoutUs) {
    (void)timeoutUs;
    pthread_mutex_lock(&g_lock);
    ssize_t result = AMEDIACODEC_INFO_TRY_AGAIN_LATER;
    if (g_output_error != 0) {
        result = g_output_error;
        g_output_error = 0;
    } else if (codec->n_ready > 0 && !codec->format_announced && g_out_channels != codec->channels) {
        codec->format_announced = true;
        result = AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED;
    } else if (codec->n_ready > 0) {
        int slot = codec->ready[0];
        memmove(codec->ready, codec->ready + 1, sizeof codec->ready[0] * (size_t)(codec->n_ready - 1));
        codec->n_ready--;
        info->offset = 0;
        info->size = (int32_t)codec->slot_bytes[slot];
        info->presentationTimeUs = 0;
        info->flags = 0;
        result = slot;
    }
    pthread_mutex_unlock(&g_lock);
    return result;
}

uint8_t *AMediaCodec_getOutputBuffer(AMediaCodec *codec, size_t idx, size_t *out_size) {
    pthread_mutex_lock(&g_lock);
    uint8_t *data = NULL;
    *out_size = 0;
    if (idx < OUTPUT_SLOTS && codec->slot_used[idx]) {
        data = (uint8_t *)codec->slot_data[idx];
        *out_size = codec->slot_bytes[idx];
    }
    pthread_mutex_unlock(&g_lock);
    return data;
}

AMediaFormat *AMediaCodec_getOutputFormat(AMediaCodec *codec) {
    AMediaFormat *format = calloc(1, sizeof *format);
    if (!format) {
        abort();
    }
    pthread_mutex_lock(&g_lock);
    format->channels = g_out_channels;
    format->rate = codec->rate;
    pthread_mutex_unlock(&g_lock);
    return format;
}

media_status_t AMediaCodec_releaseOutputBuffer(AMediaCodec *codec, size_t idx, bool render) {
    (void)render;
    pthread_mutex_lock(&g_lock);
    record_locked("release-output %zu", idx);
    if (idx < OUTPUT_SLOTS && codec->slot_used[idx]) {
        free(codec->slot_data[idx]);
        codec->slot_data[idx] = NULL;
        codec->slot_used[idx] = false;
    }
    pthread_mutex_unlock(&g_lock);
    return AMEDIA_OK;
}

/* ---- AAudio ----------------------------------------------------------------------------------------------- */

void fake_aa_fail_open(int count) {
    pthread_mutex_lock(&g_lock);
    g_aa_fail_open = count;
    pthread_mutex_unlock(&g_lock);
}

void fake_aa_fail_start(bool fail) {
    pthread_mutex_lock(&g_lock);
    g_aa_fail_start = fail;
    pthread_mutex_unlock(&g_lock);
}

void fake_aa_burst(int32_t frames) {
    pthread_mutex_lock(&g_lock);
    g_aa_burst = frames;
    pthread_mutex_unlock(&g_lock);
}

void fake_aa_capacity(int32_t frames) {
    pthread_mutex_lock(&g_lock);
    g_aa_capacity = frames;
    pthread_mutex_unlock(&g_lock);
}

void fake_aa_actual(int32_t rate, int32_t channels) {
    pthread_mutex_lock(&g_lock);
    g_aa_rate = rate;
    g_aa_channels = channels;
    pthread_mutex_unlock(&g_lock);
}

void fake_aa_timestamp(bool ok, int64_t position, int64_t time_ns) {
    pthread_mutex_lock(&g_lock);
    if (g_current) {
        g_current->ts_ok = ok;
        g_current->ts_position = position;
        g_current->ts_time = time_ns;
    }
    pthread_mutex_unlock(&g_lock);
}

void fake_aa_add_xruns(int32_t count) {
    pthread_mutex_lock(&g_lock);
    if (g_current) {
        g_current->xruns += count;
    }
    pthread_mutex_unlock(&g_lock);
}

int fake_aa_callback(int16_t *pcm, int32_t frames) {
    pthread_mutex_lock(&g_lock);
    AAudioStream *s = g_current;
    if (!s || !s->started || s->closed || !s->settings.data) {
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
    s->in_callback = true;
    AAudioStream_dataCallback cb = s->settings.data;
    void *user = s->settings.data_user;
    pthread_mutex_unlock(&g_lock);
    int result = cb(s, user, pcm, frames);
    pthread_mutex_lock(&g_lock);
    s->in_callback = false;
    if (result == AAUDIO_CALLBACK_RESULT_STOP) {
        s->started = false;
    }
    pthread_cond_broadcast(&g_cond);
    pthread_mutex_unlock(&g_lock);
    return result;
}

bool fake_aa_error(aaudio_result_t error) {
    pthread_mutex_lock(&g_lock);
    AAudioStream *s = g_current;
    if (!s || s->closed || !s->settings.error) {
        pthread_mutex_unlock(&g_lock);
        return false;
    }
    AAudioStream_errorCallback cb = s->settings.error;
    void *user = s->settings.error_user;
    pthread_mutex_unlock(&g_lock);
    cb(s, user, error);
    return true;
}

int fake_aa_streams_open(void) {
    pthread_mutex_lock(&g_lock);
    int n = 0;
    for (int i = 0; i < g_n_streams; i++) {
        n += g_streams[i]->closed ? 0 : 1;
    }
    pthread_mutex_unlock(&g_lock);
    return n;
}

int32_t fake_aa_buffer(void) {
    pthread_mutex_lock(&g_lock);
    int32_t n = g_current ? g_current->buffer : 0;
    pthread_mutex_unlock(&g_lock);
    return n;
}

bool fake_aa_started(void) {
    pthread_mutex_lock(&g_lock);
    bool started = g_current && g_current->started;
    pthread_mutex_unlock(&g_lock);
    return started;
}

aaudio_result_t AAudio_createStreamBuilder(AAudioStreamBuilder **builder) {
    *builder = calloc(1, sizeof **builder);
    return *builder ? AAUDIO_OK : AAUDIO_ERROR_NO_MEMORY;
}

void AAudioStreamBuilder_setDirection(AAudioStreamBuilder *builder, aaudio_direction_t direction) {
    (void)builder;
    (void)direction;
}

void AAudioStreamBuilder_setSampleRate(AAudioStreamBuilder *builder, int32_t sampleRate) {
    builder->rate = sampleRate;
}

void AAudioStreamBuilder_setChannelCount(AAudioStreamBuilder *builder, int32_t channelCount) {
    builder->channels = channelCount;
}

void AAudioStreamBuilder_setFormat(AAudioStreamBuilder *builder, aaudio_format_t format) {
    builder->format = format;
}

void AAudioStreamBuilder_setSharingMode(AAudioStreamBuilder *builder, aaudio_sharing_mode_t sharingMode) {
    builder->sharing = sharingMode;
}

void AAudioStreamBuilder_setPerformanceMode(AAudioStreamBuilder *builder, aaudio_performance_mode_t mode) {
    builder->perf = mode;
}

void AAudioStreamBuilder_setUsage(AAudioStreamBuilder *builder, aaudio_usage_t usage) {
    builder->usage = usage;
}

void AAudioStreamBuilder_setContentType(AAudioStreamBuilder *builder, aaudio_content_type_t contentType) {
    builder->content = contentType;
}

void AAudioStreamBuilder_setDataCallback(AAudioStreamBuilder *builder, AAudioStream_dataCallback callback,
                                         void *userData) {
    builder->data = callback;
    builder->data_user = userData;
}

void AAudioStreamBuilder_setErrorCallback(AAudioStreamBuilder *builder, AAudioStream_errorCallback callback,
                                          void *userData) {
    builder->error = callback;
    builder->error_user = userData;
}

aaudio_result_t AAudioStreamBuilder_openStream(AAudioStreamBuilder *builder, AAudioStream **stream) {
    pthread_mutex_lock(&g_lock);
    *stream = NULL;
    if (g_aa_fail_open > 0 || g_n_streams >= STREAMS_MAX) {
        if (g_aa_fail_open > 0) {
            g_aa_fail_open--;
        }
        record_locked("aa-open-fail");
        pthread_mutex_unlock(&g_lock);
        return AAUDIO_ERROR_UNAVAILABLE;
    }
    AAudioStream *s = calloc(1, sizeof *s);
    if (!s) {
        abort();
    }
    s->settings = *builder;
    s->rate = g_aa_rate ? g_aa_rate : builder->rate;
    s->channels = g_aa_channels ? g_aa_channels : builder->channels;
    s->burst = g_aa_burst;
    s->capacity = g_aa_capacity;
    s->buffer = g_aa_capacity;
    record_locked("aa-open rate=%d ch=%d fmt=%d share=%d perf=%d usage=%d content=%d", (int)builder->rate,
                  (int)builder->channels, (int)builder->format, (int)builder->sharing, (int)builder->perf,
                  (int)builder->usage, (int)builder->content);
    g_streams[g_n_streams++] = s;
    g_current = s;
    *stream = s;
    pthread_mutex_unlock(&g_lock);
    return AAUDIO_OK;
}

aaudio_result_t AAudioStreamBuilder_delete(AAudioStreamBuilder *builder) {
    free(builder);
    return AAUDIO_OK;
}

aaudio_result_t AAudioStream_close(AAudioStream *stream) {
    pthread_mutex_lock(&g_lock);
    while (stream->in_callback) {
        pthread_cond_wait(&g_cond, &g_lock);
    }
    record_locked("aa-close");
    stream->closed = true;
    stream->started = false;
    if (g_current == stream) {
        g_current = NULL;
    }
    pthread_mutex_unlock(&g_lock);
    return AAUDIO_OK;
}

aaudio_result_t AAudioStream_requestStart(AAudioStream *stream) {
    pthread_mutex_lock(&g_lock);
    aaudio_result_t result = AAUDIO_OK;
    if (g_aa_fail_start || stream->closed) {
        result = AAUDIO_ERROR_INVALID_STATE;
    } else {
        record_locked("aa-start");
        stream->started = true;
    }
    pthread_mutex_unlock(&g_lock);
    return result;
}

aaudio_result_t AAudioStream_requestStop(AAudioStream *stream) {
    pthread_mutex_lock(&g_lock);
    record_locked("aa-stop");
    stream->started = false;
    pthread_mutex_unlock(&g_lock);
    return AAUDIO_OK;
}

int32_t AAudioStream_getSampleRate(AAudioStream *stream) {
    pthread_mutex_lock(&g_lock);
    int32_t v = stream->rate;
    pthread_mutex_unlock(&g_lock);
    return v;
}

int32_t AAudioStream_getChannelCount(AAudioStream *stream) {
    pthread_mutex_lock(&g_lock);
    int32_t v = stream->channels;
    pthread_mutex_unlock(&g_lock);
    return v;
}

int32_t AAudioStream_getFramesPerBurst(AAudioStream *stream) {
    pthread_mutex_lock(&g_lock);
    int32_t v = stream->burst;
    pthread_mutex_unlock(&g_lock);
    return v;
}

int32_t AAudioStream_getBufferSizeInFrames(AAudioStream *stream) {
    pthread_mutex_lock(&g_lock);
    int32_t v = stream->buffer;
    pthread_mutex_unlock(&g_lock);
    return v;
}

int32_t AAudioStream_getBufferCapacityInFrames(AAudioStream *stream) {
    pthread_mutex_lock(&g_lock);
    int32_t v = stream->capacity;
    pthread_mutex_unlock(&g_lock);
    return v;
}

aaudio_result_t AAudioStream_setBufferSizeInFrames(AAudioStream *stream, int32_t numFrames) {
    pthread_mutex_lock(&g_lock);
    int32_t set = numFrames < 1 ? 1 : numFrames > stream->capacity ? stream->capacity : numFrames;
    stream->buffer = set;
    record_locked("aa-buffer %d -> %d", (int)numFrames, (int)set);
    pthread_mutex_unlock(&g_lock);
    return set;
}

int32_t AAudioStream_getXRunCount(AAudioStream *stream) {
    pthread_mutex_lock(&g_lock);
    int32_t v = stream->xruns;
    pthread_mutex_unlock(&g_lock);
    return v;
}

aaudio_result_t AAudioStream_getTimestamp(AAudioStream *stream, clockid_t clockid, int64_t *framePosition,
                                          int64_t *timeNanoseconds) {
    pthread_mutex_lock(&g_lock);
    aaudio_result_t result = AAUDIO_ERROR_INVALID_STATE;
    if (clockid == CLOCK_MONOTONIC && stream->ts_ok && !stream->closed) {
        *framePosition = stream->ts_position;
        *timeNanoseconds = stream->ts_time;
        result = AAUDIO_OK;
    }
    pthread_mutex_unlock(&g_lock);
    return result;
}
