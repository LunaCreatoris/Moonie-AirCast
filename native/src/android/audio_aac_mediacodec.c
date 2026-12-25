/* The Android AAC decoder over AMediaCodec. See audio_aac_mediacodec.h. */
#include "audio_aac_mediacodec.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>

#include "log_android.h"

#define AAC_MIME "audio/mp4a-latm"
#define KEY_MIME "mime"
#define KEY_SAMPLE_RATE "sample-rate"
#define KEY_CHANNEL_COUNT "channel-count"
#define KEY_AAC_PROFILE "aac-profile"
#define KEY_IS_ADTS "is-adts"
#define KEY_PCM_ENCODING "pcm-encoding"
#define KEY_CSD0 "csd-0"
#define PCM_ENCODING_16BIT 2
#define AOT_AAC_LC 2
#define AOT_ER_AAC_ELD 39
#define MAX_CHANNELS 2
#define MAX_DECODER_CHANNELS 8
/* Bound on the buffers read in one decode call: a misbehaving decoder cannot keep the caller looping. */
#define MAX_OUTPUTS_PER_CALL 16

/* Decoders tried by name, in order, before the type's default one. */
static const char *const DECODER_NAMES[] = {"c2.android.aac.decoder", "OMX.google.aac.decoder"};

struct ac_aac_mc {
    ac_audio_decoder port;
    pthread_mutex_t lock;
    int64_t input_timeout_us;
    int64_t output_timeout_us;
    AMediaCodec *codec;
    const char *name;
    int32_t codec_type;
    uint32_t rate;
    uint32_t channels;         /* channels returned to the caller */
    uint32_t decoder_channels; /* channels the decoder outputs */
    uint32_t frame_samples;    /* samples per access unit (pts steps) */
    int64_t pts_us;
    int16_t pending[AC_AAC_MC_PENDING_FRAMES * MAX_CHANNELS];
    size_t pending_frames;
    ac_aac_mc_stats stats;
};

static const uint32_t AAC_RATES[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                     22050, 16000, 12000, 11025, 8000,  7350};

typedef struct bit_writer {
    uint8_t *out;
    size_t cap;
    size_t bit;
} bit_writer;

static void put_bits(bit_writer *w, uint32_t value, int count) {
    for (int i = count - 1; i >= 0; i--) {
        size_t byte = w->bit / 8;
        if (byte < w->cap) {
            if ((value >> i) & 1u) {
                w->out[byte] |= (uint8_t)(0x80u >> (w->bit % 8));
            }
        }
        w->bit++;
    }
}

int ac_aac_build_asc(int32_t codec, uint32_t sample_rate, uint32_t channels, uint8_t *out, size_t cap, size_t *len) {
    if (!out || !len || channels < 1 || channels > 7) {
        return AC_ERR_INVALID;
    }
    int rate_index = -1;
    for (size_t i = 0; i < sizeof AAC_RATES / sizeof AAC_RATES[0]; i++) {
        if (AAC_RATES[i] == sample_rate) {
            rate_index = (int)i;
        }
    }
    if (rate_index < 0) {
        return AC_ERR_INVALID;
    }
    size_t need = codec == AC_AUDIO_AAC_ELD ? 4 : codec == AC_AUDIO_AAC_LC ? 2 : 0;
    if (need == 0 || cap < need) {
        return AC_ERR_INVALID;
    }
    memset(out, 0, need);
    bit_writer w = {out, cap, 0};
    if (codec == AC_AUDIO_AAC_LC) {
        put_bits(&w, AOT_AAC_LC, 5);
        put_bits(&w, (uint32_t)rate_index, 4);
        put_bits(&w, channels, 4);
        put_bits(&w, 0, 3); /* GASpecificConfig: 1024 frames, no core coder, no extension */
    } else {
        put_bits(&w, 31, 5); /* escape: the object type follows on 6 bits, minus 32 */
        put_bits(&w, AOT_ER_AAC_ELD - 32, 6);
        put_bits(&w, (uint32_t)rate_index, 4);
        put_bits(&w, channels, 4);
        put_bits(&w, 1, 1); /* ELDSpecificConfig: frameLengthFlag, 480 samples */
        put_bits(&w, 0, 3); /* no section, scale factor or spectral data resilience */
        put_bits(&w, 0, 1); /* no LD SBR */
        put_bits(&w, 0, 4); /* ELDEXT_TERM */
        put_bits(&w, 0, 2); /* epConfig 0 */
    }
    *len = need;
    return AC_OK;
}

/* ---- Decoder lifetime ------------------------------------------------------------------------------------- */

static void close_locked(ac_aac_mc *d) {
    if (d->codec) {
        AMediaCodec_stop(d->codec);
        AMediaCodec_delete(d->codec);
        d->codec = NULL;
    }
    d->name = "";
    d->pending_frames = 0;
}

/* Configures and starts one candidate; deletes it and returns false when it refuses. */
static bool start_candidate(ac_aac_mc *d, AMediaCodec *codec, const AMediaFormat *format, const char *name) {
    media_status_t status = AMediaCodec_configure(codec, format, NULL, NULL, 0);
    if (status == AMEDIA_OK) {
        status = AMediaCodec_start(codec);
    }
    if (status != AMEDIA_OK) {
        ac_android_log(AC_LOG_WARN, "audio: AAC decoder %s refused (%d)", name, status);
        AMediaCodec_delete(codec);
        return false;
    }
    d->codec = codec;
    d->name = name;
    return true;
}

static int dec_open(void *ctx, int32_t codec_type, const uint8_t *asc, size_t asc_len, uint32_t sample_rate,
                    uint32_t channels) {
    ac_aac_mc *d = ctx;
    if ((codec_type != AC_AUDIO_AAC_LC && codec_type != AC_AUDIO_AAC_ELD) || sample_rate == 0 ||
        sample_rate > 192000 || channels < 1 || channels > MAX_CHANNELS || (!asc && asc_len > 0)) {
        return AC_ERR_INVALID;
    }
    uint8_t built[4];
    if (!asc || asc_len == 0) {
        if (ac_aac_build_asc(codec_type, sample_rate, channels, built, sizeof built, &asc_len) != AC_OK) {
            return AC_ERR_INVALID;
        }
        asc = built;
    }
    pthread_mutex_lock(&d->lock);
    close_locked(d);
    AMediaFormat *format = AMediaFormat_new();
    if (!format) {
        pthread_mutex_unlock(&d->lock);
        return AC_ERR_NOMEM;
    }
    AMediaFormat_setString(format, KEY_MIME, AAC_MIME);
    AMediaFormat_setInt32(format, KEY_SAMPLE_RATE, (int32_t)sample_rate);
    AMediaFormat_setInt32(format, KEY_CHANNEL_COUNT, (int32_t)channels);
    AMediaFormat_setInt32(format, KEY_AAC_PROFILE, codec_type == AC_AUDIO_AAC_ELD ? AOT_ER_AAC_ELD : AOT_AAC_LC);
    AMediaFormat_setInt32(format, KEY_IS_ADTS, 0);
    AMediaFormat_setInt32(format, KEY_PCM_ENCODING, PCM_ENCODING_16BIT);
    AMediaFormat_setBuffer(format, KEY_CSD0, asc, asc_len);

    bool started = false;
    for (size_t i = 0; !started && i < sizeof DECODER_NAMES / sizeof DECODER_NAMES[0]; i++) {
        AMediaCodec *codec = AMediaCodec_createCodecByName(DECODER_NAMES[i]);
        started = codec && start_candidate(d, codec, format, DECODER_NAMES[i]);
    }
    if (!started) {
        AMediaCodec *codec = AMediaCodec_createDecoderByType(AAC_MIME);
        started = codec && start_candidate(d, codec, format, AAC_MIME);
    }
    AMediaFormat_delete(format);
    if (!started) {
        pthread_mutex_unlock(&d->lock);
        ac_android_log(AC_LOG_ERROR, "audio: no AAC decoder for %s",
                       codec_type == AC_AUDIO_AAC_ELD ? "AAC-ELD" : "AAC-LC");
        return AC_ERR_UNSUPPORTED;
    }
    d->codec_type = codec_type;
    d->rate = sample_rate;
    d->channels = channels;
    d->decoder_channels = channels;
    d->frame_samples = codec_type == AC_AUDIO_AAC_ELD ? 480 : 1024;
    d->pts_us = 0;
    d->pending_frames = 0;
    ac_android_log(AC_LOG_INFO, "audio: %s %u Hz %u ch on %s", codec_type == AC_AUDIO_AAC_ELD ? "AAC-ELD" : "AAC-LC",
                   sample_rate, channels, d->name);
    pthread_mutex_unlock(&d->lock);
    return AC_OK;
}

/* ---- Decoding --------------------------------------------------------------------------------------------- */

/* Converts one decoded frame (decoder_channels samples) to channels samples. */
static void convert_frame(const int16_t *in, uint32_t in_ch, int16_t *out, uint32_t out_ch) {
    if (in_ch == out_ch) {
        memcpy(out, in, sizeof *in * out_ch);
    } else if (in_ch == 1) {
        for (uint32_t c = 0; c < out_ch; c++) {
            out[c] = in[0];
        }
    } else if (out_ch == 1) {
        out[0] = (int16_t)(((int32_t)in[0] + (int32_t)in[1]) / 2);
    } else {
        memcpy(out, in, sizeof *in * out_ch); /* extra channels dropped */
    }
}

/* Hands one decoded buffer to the caller's PCM, the rest to the pending buffer. */
static void take_output(ac_aac_mc *d, const uint8_t *data, size_t bytes, int16_t *pcm, size_t cap, size_t *frames) {
    uint32_t in_ch = d->decoder_channels;
    size_t in_frames = bytes / (sizeof(int16_t) * in_ch);
    for (size_t i = 0; i < in_frames; i++) {
        int16_t sample[MAX_DECODER_CHANNELS];
        memcpy(sample, data + i * sizeof(int16_t) * in_ch, sizeof(int16_t) * in_ch);
        if (*frames < cap) {
            convert_frame(sample, in_ch, pcm + *frames * d->channels, d->channels);
            (*frames)++;
        } else if (d->pending_frames < AC_AAC_MC_PENDING_FRAMES) {
            convert_frame(sample, in_ch, d->pending + d->pending_frames * d->channels, d->channels);
            d->pending_frames++;
        } else {
            d->stats.frames_dropped++;
        }
    }
}

static void read_output_format(ac_aac_mc *d) {
    AMediaFormat *format = AMediaCodec_getOutputFormat(d->codec);
    if (!format) {
        return;
    }
    int32_t ch = 0;
    int32_t rate = 0;
    int32_t encoding = PCM_ENCODING_16BIT;
    if (AMediaFormat_getInt32(format, KEY_CHANNEL_COUNT, &ch) && ch >= 1 && ch <= MAX_DECODER_CHANNELS) {
        d->decoder_channels = (uint32_t)ch;
    }
    if (AMediaFormat_getInt32(format, KEY_SAMPLE_RATE, &rate) && rate > 0 && (uint32_t)rate != d->rate) {
        ac_android_log(AC_LOG_WARN, "audio: AAC decoder outputs %d Hz, %u Hz expected", rate, d->rate);
    }
    if (AMediaFormat_getInt32(format, KEY_PCM_ENCODING, &encoding) && encoding != PCM_ENCODING_16BIT) {
        ac_android_log(AC_LOG_WARN, "audio: AAC decoder PCM encoding %d, 16-bit expected", encoding);
    }
    AMediaFormat_delete(format);
}

static int dec_decode(void *ctx, const uint8_t *in, size_t len, int16_t *pcm, size_t cap, size_t *frames) {
    ac_aac_mc *d = ctx;
    if (!frames) {
        return AC_ERR_INVALID;
    }
    *frames = 0;
    if (!in || len == 0 || !pcm || cap == 0) {
        return AC_ERR_INVALID;
    }
    pthread_mutex_lock(&d->lock);
    if (!d->codec) {
        pthread_mutex_unlock(&d->lock);
        return AC_ERR_STATE;
    }
    /* PCM left from the previous call first, in order. */
    size_t from_pending = d->pending_frames < cap ? d->pending_frames : cap;
    if (from_pending > 0) {
        memcpy(pcm, d->pending, sizeof(int16_t) * d->channels * from_pending);
        memmove(d->pending, d->pending + from_pending * d->channels,
                sizeof(int16_t) * d->channels * (d->pending_frames - from_pending));
        d->pending_frames -= from_pending;
        *frames = from_pending;
    }

    int result = AC_OK;
    bool queued = false;
    ssize_t index = AMediaCodec_dequeueInputBuffer(d->codec, d->input_timeout_us);
    if (index >= 0) {
        size_t size = 0;
        uint8_t *buffer = AMediaCodec_getInputBuffer(d->codec, (size_t)index, &size);
        if (!buffer || size < len) {
            /* Give the buffer back empty: the unit cannot be decoded. */
            AMediaCodec_queueInputBuffer(d->codec, (size_t)index, 0, 0, (uint64_t)d->pts_us, 0);
            result = buffer ? AC_ERR_INVALID : AC_ERR_IO;
        } else {
            memcpy(buffer, in, len);
            if (AMediaCodec_queueInputBuffer(d->codec, (size_t)index, 0, len, (uint64_t)d->pts_us, 0) == AMEDIA_OK) {
                queued = true;
                d->stats.units++;
                d->pts_us += (int64_t)d->frame_samples * 1000000 / (int64_t)d->rate;
            } else {
                result = AC_ERR_IO;
            }
        }
    } else if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
        d->stats.input_timeouts++;
        result = AC_ERR_TIMEOUT;
    } else {
        result = AC_ERR_IO;
    }

    int64_t timeout = queued ? d->output_timeout_us : 0;
    for (int n = 0; n < MAX_OUTPUTS_PER_CALL; n++) {
        AMediaCodecBufferInfo info;
        ssize_t out = AMediaCodec_dequeueOutputBuffer(d->codec, &info, timeout);
        if (out >= 0) {
            size_t size = 0;
            uint8_t *data = AMediaCodec_getOutputBuffer(d->codec, (size_t)out, &size);
            if (data && !(info.flags & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG) && info.offset >= 0 && info.size > 0 &&
                (size_t)info.offset + (size_t)info.size <= size) {
                take_output(d, data + info.offset, (size_t)info.size, pcm, cap, frames);
            }
            AMediaCodec_releaseOutputBuffer(d->codec, (size_t)out, false);
            timeout = 0;
        } else if (out == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
            read_output_format(d);
        } else if (out == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
            continue;
        } else if (out == AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
            break;
        } else {
            result = AC_ERR_IO;
            break;
        }
    }
    d->stats.frames_out += *frames;
    pthread_mutex_unlock(&d->lock);
    return result;
}

static void dec_flush(void *ctx) {
    ac_aac_mc *d = ctx;
    pthread_mutex_lock(&d->lock);
    if (d->codec) {
        AMediaCodec_flush(d->codec);
    }
    d->pending_frames = 0;
    pthread_mutex_unlock(&d->lock);
}

static void dec_close(void *ctx) {
    ac_aac_mc *d = ctx;
    pthread_mutex_lock(&d->lock);
    close_locked(d);
    pthread_mutex_unlock(&d->lock);
}

/* ---- Public ----------------------------------------------------------------------------------------------- */

ac_aac_mc *ac_aac_mc_create(const ac_aac_mc_options *options) {
    ac_aac_mc *d = calloc(1, sizeof *d);
    if (!d) {
        return NULL;
    }
    pthread_mutex_init(&d->lock, NULL);
    d->input_timeout_us = 10000;
    d->output_timeout_us = 2000;
    if (options && options->size >= sizeof *options) {
        if (options->input_timeout_us > 0) {
            d->input_timeout_us = options->input_timeout_us;
        }
        if (options->output_timeout_us > 0) {
            d->output_timeout_us = options->output_timeout_us;
        }
    }
    d->name = "";
    d->port.size = sizeof d->port;
    d->port.ctx = d;
    d->port.open = dec_open;
    d->port.decode = dec_decode;
    d->port.flush = dec_flush;
    d->port.close = dec_close;
    return d;
}

void ac_aac_mc_destroy(ac_aac_mc *dec) {
    if (!dec) {
        return;
    }
    dec_close(dec);
    pthread_mutex_destroy(&dec->lock);
    free(dec);
}

const ac_audio_decoder *ac_aac_mc_decoder(ac_aac_mc *dec) {
    return dec ? &dec->port : NULL;
}

const char *ac_aac_mc_name(ac_aac_mc *dec) {
    if (!dec) {
        return "";
    }
    pthread_mutex_lock(&dec->lock);
    const char *name = dec->name;
    pthread_mutex_unlock(&dec->lock);
    return name;
}

void ac_aac_mc_get_stats(ac_aac_mc *dec, ac_aac_mc_stats *out) {
    if (!dec || !out) {
        return;
    }
    pthread_mutex_lock(&dec->lock);
    *out = dec->stats;
    pthread_mutex_unlock(&dec->lock);
}
