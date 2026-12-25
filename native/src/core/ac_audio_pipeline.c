/* Moonie AirCast native core: the audio pipeline (decode, timed queue, drift correction, gain). See the header. */
#include "ac_audio_pipeline.h"
#include "ac_sat.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "ac_internal.h"

#define NS_PER_S 1000000000LL
#define DISCONTINUITY AC_MEDIA_DISCONTINUITY
#define SCRATCH_FRAMES (AC_AUDIO_BLOCK_FRAMES + AC_AUDIO_BLOCK_FRAMES * AC_AUDIO_MAX_CORRECTION_PCT / 100 + 8)

static const uint8_t k_asc_eld[] = {0xF8, 0xE8, 0x50, 0x00};
static const uint8_t k_asc_lc[] = {0x12, 0x10};
static const uint8_t k_asc_alac[] = {0x00, 0x00, 0x01, 0x60, 0x00, 0x10, 0x28, 0x0A, 0x0E, 0x02, 0x00, 0xFF,
                                     0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xAC, 0x44};

int ac_audio_default_asc(int32_t codec, const uint8_t **asc, size_t *len) {
    const uint8_t *data;
    size_t size;
    switch (codec) {
    case AC_AUDIO_ALAC:
        data = k_asc_alac;
        size = sizeof(k_asc_alac);
        break;
    case AC_AUDIO_AAC_LC:
        data = k_asc_lc;
        size = sizeof(k_asc_lc);
        break;
    case AC_AUDIO_AAC_ELD:
        data = k_asc_eld;
        size = sizeof(k_asc_eld);
        break;
    default:
        return AC_ERR_INVALID;
    }
    if (asc) {
        *asc = data;
    }
    if (len) {
        *len = size;
    }
    return AC_OK;
}

typedef struct audio_chunk {
    int64_t pts_ns;
    int64_t base_ns;
    uint32_t frames;
    uint32_t flags;
    int16_t pcm[AC_AUDIO_CHUNK_FRAMES * AC_AUDIO_MAX_CHANNELS];
} audio_chunk;

typedef enum read_status {
    READ_OK = 0,
    READ_EMPTY = 1, /* the queue ran dry */
    READ_BREAK = 2  /* the timeline restarts: resync before reading on */
} read_status;

struct ac_audio_pipeline {
    int32_t codec;
    uint32_t rate;
    uint32_t channels;
    const ac_audio_decoder *decoder;
    bool decoder_open;
    ac_media_clock *clock;
    const ac_ns_clock *time;

    audio_chunk *ring;
    atomic_uint head; /* written by the producer */
    atomic_uint tail; /* written by the consumer */
    atomic_uint flush_seq;
    atomic_uint flush_head;
    atomic_llong queued_frames;
    int16_t *decode_buf; /* producer only */

    /* Consumer (pull) state. */
    unsigned flush_seen;
    uint32_t read_pos;
    bool entered;
    bool synced;
    bool timed;
    bool correcting;
    bool have_expect;
    bool starved; /* ran dry and has not played a frame since: one underrun per episode */
    int64_t expect_pts;
    uint32_t pending_silence;
    int16_t scratch[SCRATCH_FRAMES * AC_AUDIO_MAX_CHANNELS];

    atomic_ullong packets_in;
    atomic_ullong packets_dropped;
    atomic_ullong underruns;
    atomic_ullong corrections;
    atomic_ullong decode_errors;
    atomic_ullong decoded_units; /* decoder calls that gave PCM out */
    atomic_int sync_error_us;
    atomic_uint latency_us;
    ac_gain gain;
};

static int64_t frames_to_ns(const ac_audio_pipeline *p, int64_t frames) {
    return frames * NS_PER_S / (int64_t) p->rate;
}

/* ns >= 0, rounded to the nearest frame (frame times are themselves rounded down to the ns). */
static int64_t ns_to_frames(const ac_audio_pipeline *p, int64_t ns) {
    /* Beyond ~2.7 hours the exact count does not matter (everything queued is skipped or waited for). */
    const int64_t max_ns = 10000LL * NS_PER_S;
    if (ns > max_ns) {
        ns = max_ns;
    }
    return (ns * (int64_t) p->rate + NS_PER_S / 2) / NS_PER_S;
}

static bool decoder_complete(const ac_audio_decoder *d) {
    return AC_COVERS(d, ac_audio_decoder, close) && d->open && d->decode && d->close;
}

ac_audio_pipeline *ac_audio_pipeline_create(const ac_audio_pipeline_params *params) {
    if (!params || !params->clock || params->sample_rate == 0 || params->channels == 0 ||
        params->channels > AC_AUDIO_MAX_CHANNELS) {
        return NULL;
    }
    if (params->decoder && !decoder_complete(params->decoder)) {
        return NULL;
    }
    ac_audio_pipeline *p = calloc(1, sizeof(*p));
    if (!p) {
        return NULL;
    }
    p->codec = params->codec;
    p->rate = params->sample_rate;
    p->channels = params->channels;
    p->decoder = params->decoder;
    p->clock = params->clock;
    p->time = params->time ? params->time : ac_ns_clock_system();
    p->ring = calloc(AC_AUDIO_QUEUE_CHUNKS, sizeof(audio_chunk));
    p->decode_buf = calloc((size_t) AC_AUDIO_DECODE_FRAMES * AC_AUDIO_MAX_CHANNELS, sizeof(int16_t));
    atomic_init(&p->head, 0);
    atomic_init(&p->tail, 0);
    atomic_init(&p->flush_seq, 0);
    atomic_init(&p->flush_head, 0);
    atomic_init(&p->queued_frames, 0);
    atomic_init(&p->packets_in, 0);
    atomic_init(&p->packets_dropped, 0);
    atomic_init(&p->underruns, 0);
    atomic_init(&p->corrections, 0);
    atomic_init(&p->decode_errors, 0);
    atomic_init(&p->decoded_units, 0);
    atomic_init(&p->sync_error_us, 0);
    atomic_init(&p->latency_us, 0);
    ac_gain_init(&p->gain);
    if (!p->ring || !p->decode_buf) {
        ac_audio_pipeline_destroy(p);
        return NULL;
    }
    if (p->decoder) {
        const uint8_t *asc = params->asc;
        size_t asc_len = params->asc_len;
        if (!asc && ac_audio_default_asc(p->codec, &asc, &asc_len) != AC_OK) {
            ac_audio_pipeline_destroy(p);
            return NULL;
        }
        if (p->decoder->open(p->decoder->ctx, p->codec, asc, asc_len, p->rate, p->channels) != AC_OK) {
            ac_audio_pipeline_destroy(p);
            return NULL;
        }
        p->decoder_open = true;
    }
    return p;
}

void ac_audio_pipeline_destroy(ac_audio_pipeline *p) {
    if (!p) {
        return;
    }
    if (p->decoder_open) {
        p->decoder->close(p->decoder->ctx);
    }
    free(p->ring);
    free(p->decode_buf);
    free(p);
}

/* ---- Producer ----------------------------------------------------------------------------------------- */

int ac_audio_pipeline_push_pcm(ac_audio_pipeline *p, const int16_t *pcm, size_t frames, int64_t pts_ns,
                               int64_t base_ns, uint32_t flags) {
    if (!p || (!pcm && frames > 0) || base_ns == 0) {
        if (p) {
            atomic_fetch_add_explicit(&p->packets_dropped, 1, memory_order_relaxed);
        }
        return AC_ERR_INVALID;
    }
    size_t done = 0;
    while (done < frames) {
        unsigned h = atomic_load_explicit(&p->head, memory_order_relaxed);
        unsigned t = atomic_load_explicit(&p->tail, memory_order_acquire);
        if (h - t >= AC_AUDIO_QUEUE_CHUNKS) {
            atomic_fetch_add_explicit(&p->packets_dropped, 1, memory_order_relaxed);
            return AC_ERR_NOMEM;
        }
        audio_chunk *c = &p->ring[h & (AC_AUDIO_QUEUE_CHUNKS - 1)];
        size_t n = frames - done;
        if (n > AC_AUDIO_CHUNK_FRAMES) {
            n = AC_AUDIO_CHUNK_FRAMES;
        }
        int64_t shift = frames_to_ns(p, (int64_t) done);
        /* Both times come from the sender: saturated, they read as a gap or a target far off (resync). */
        c->pts_ns = ac_sat_add64(pts_ns, shift);
        c->base_ns = ac_sat_add64(base_ns, shift);
        c->frames = (uint32_t) n;
        c->flags = done == 0 ? flags : 0;
        memcpy(c->pcm, pcm + done * p->channels, n * p->channels * sizeof(int16_t));
        atomic_fetch_add_explicit(&p->queued_frames, (long long) n, memory_order_relaxed);
        atomic_store_explicit(&p->head, h + 1, memory_order_release);
        done += n;
    }
    return AC_OK;
}

int ac_audio_pipeline_push_packet(ac_audio_pipeline *p, const uint8_t *data, size_t len, int64_t remote_ns,
                                  int64_t local_ns) {
    if (!p) {
        return AC_ERR_INVALID;
    }
    atomic_fetch_add_explicit(&p->packets_in, 1, memory_order_relaxed);
    if (!p->decoder_open) {
        atomic_fetch_add_explicit(&p->packets_dropped, 1, memory_order_relaxed);
        return AC_ERR_UNSUPPORTED;
    }
    if (!data || len == 0) {
        atomic_fetch_add_explicit(&p->packets_dropped, 1, memory_order_relaxed);
        return AC_ERR_INVALID;
    }
    uint32_t flags = 0;
    int64_t base = ac_media_clock_base_ns(p->clock, AC_MEDIA_AUDIO, remote_ns, local_ns, &flags);
    if (base == 0) {
        atomic_fetch_add_explicit(&p->packets_dropped, 1, memory_order_relaxed);
        return AC_ERR_STATE;
    }
    size_t frames = 0;
    int rc = p->decoder->decode(p->decoder->ctx, data, len, p->decode_buf, AC_AUDIO_DECODE_FRAMES, &frames);
    if (frames > AC_AUDIO_DECODE_FRAMES) {
        atomic_fetch_add_explicit(&p->decode_errors, 1, memory_order_relaxed);
        atomic_fetch_add_explicit(&p->packets_dropped, 1, memory_order_relaxed);
        return rc != AC_OK ? rc : AC_ERR_INVALID;
    }
    /* The decoder port sets *frames on an error too: PCM of earlier units that decoded fine is still played. */
    int queued = AC_OK;
    if (frames > 0) {
        atomic_fetch_add_explicit(&p->decoded_units, 1, memory_order_relaxed);
        queued = ac_audio_pipeline_push_pcm(p, p->decode_buf, frames, remote_ns, base, flags);
    }
    if (rc != AC_OK) {
        /* AC_ERR_TIMEOUT: no input buffer came in time. This unit is lost but the decoder is healthy, so it is
         * not a decoder failure (the engine stops the audio after too many of those in a row). */
        if (rc != AC_ERR_TIMEOUT) {
            atomic_fetch_add_explicit(&p->decode_errors, 1, memory_order_relaxed);
        }
        /* One packet, one drop: PCM refused by ac_audio_pipeline_push_pcm already counted this packet. */
        if (queued == AC_OK) {
            atomic_fetch_add_explicit(&p->packets_dropped, 1, memory_order_relaxed);
        }
        return rc;
    }
    return queued; /* AC_OK with no frames: the decoder is priming (AAC delay), nothing to play yet */
}

void ac_audio_pipeline_flush(ac_audio_pipeline *p) {
    if (!p) {
        return;
    }
    unsigned h = atomic_load_explicit(&p->head, memory_order_relaxed);
    /* Release: the chunks below h are written before the target that tells the consumer to drop them. */
    atomic_store_explicit(&p->flush_head, h, memory_order_release);
    atomic_fetch_add_explicit(&p->flush_seq, 1, memory_order_release);
    if (p->decoder_open && p->decoder->flush) {
        p->decoder->flush(p->decoder->ctx);
    }
}

/* ---- Consumer (the PCM output's real-time thread) ----------------------------------------------------- */

static void take_flush(ac_audio_pipeline *p) {
    unsigned seq = atomic_load_explicit(&p->flush_seq, memory_order_acquire);
    if (seq == p->flush_seen) {
        return;
    }
    p->flush_seen = seq;
    /*
     * Acquire, not relaxed: the target may come from a later flush than seq (the producer flushes again between
     * the two loads), so the acquire on flush_seq does not order the chunks it covers. Reading their frames below
     * needs the acquire that pairs with the release store of that very target. A later flush seen this way is taken
     * again on the next pull, where it only restarts the timing (nothing is left below its target).
     */
    unsigned target = atomic_load_explicit(&p->flush_head, memory_order_acquire);
    unsigned t = atomic_load_explicit(&p->tail, memory_order_relaxed);
    /* Only forward: chunks pushed after the flush may already have been played (the producer does not wait). */
    if ((int) (target - t) > 0) {
        long long dropped = -(long long) p->read_pos; /* what was read of the tail chunk is counted down already */
        while ((int) (target - t) > 0) {
            dropped += p->ring[t & (AC_AUDIO_QUEUE_CHUNKS - 1)].frames;
            t++;
        }
        atomic_fetch_sub_explicit(&p->queued_frames, dropped, memory_order_relaxed);
        atomic_store_explicit(&p->tail, t, memory_order_release);
        p->read_pos = 0;
        p->entered = false;
    }
    p->synced = false;
    p->correcting = false;
    p->have_expect = false;
    p->pending_silence = 0;
}

static audio_chunk *tail_chunk(ac_audio_pipeline *p) {
    unsigned t = atomic_load_explicit(&p->tail, memory_order_relaxed);
    unsigned h = atomic_load_explicit(&p->head, memory_order_acquire);
    if (h == t) {
        return NULL;
    }
    return &p->ring[t & (AC_AUDIO_QUEUE_CHUNKS - 1)];
}

static void pop_chunk(ac_audio_pipeline *p) {
    unsigned t = atomic_load_explicit(&p->tail, memory_order_relaxed);
    atomic_store_explicit(&p->tail, t + 1, memory_order_release);
    p->read_pos = 0;
    p->entered = false;
}

/* Moves the read point forward in the tail chunk (frames counted down from the queue). */
static void advance(ac_audio_pipeline *p, audio_chunk *c, uint32_t n) {
    p->read_pos += n;
    p->expect_pts = ac_sat_add64(c->pts_ns, frames_to_ns(p, p->read_pos));
    p->have_expect = true;
    atomic_fetch_sub_explicit(&p->queued_frames, (long long) n, memory_order_relaxed);
}

/* Makes the next frame (or gap silence) ready: enters new chunks, turning gaps into silence and overlaps into
 * skips. READ_BREAK when the timeline restarts while synced. */
static read_status prepare(ac_audio_pipeline *p) {
    for (;;) {
        if (p->pending_silence > 0) {
            return READ_OK;
        }
        audio_chunk *c = tail_chunk(p);
        if (!c) {
            return READ_EMPTY;
        }
        if (p->read_pos >= c->frames) {
            pop_chunk(p);
            continue;
        }
        if (p->entered) {
            return READ_OK;
        }
        p->entered = true;
        if (p->read_pos == 0 && (c->flags & DISCONTINUITY)) {
            p->have_expect = false;
            if (p->synced) {
                return READ_BREAK;
            }
            return READ_OK;
        }
        if (p->read_pos != 0 || !p->have_expect) {
            return READ_OK;
        }
        int64_t gap = ac_sat_sub64(c->pts_ns, p->expect_pts);
        const int64_t gap_min = (int64_t) AC_AUDIO_GAP_MS * 1000000;
        if (gap >= (int64_t) AC_AUDIO_RESYNC_MS * 1000000 || gap <= -(int64_t) AC_AUDIO_RESYNC_MS * 1000000) {
            p->have_expect = false;
            if (p->synced) {
                return READ_BREAK;
            }
            return READ_OK;
        }
        if (gap > gap_min) {
            p->pending_silence = (uint32_t) ns_to_frames(p, gap);
            return READ_OK;
        }
        if (gap < -gap_min) {
            int64_t skip = ns_to_frames(p, ac_sat_neg64(gap));
            uint32_t n = skip >= c->frames ? c->frames : (uint32_t) skip;
            advance(p, c, n);
            continue;
        }
        return READ_OK;
    }
}

/* When the next frame is due, the user's offset included. prepare() returned READ_OK. */
static int64_t next_target(ac_audio_pipeline *p, int64_t offset_ns) {
    audio_chunk *c = tail_chunk(p);
    return ac_sat_add64(ac_sat_add64(c->base_ns, offset_ns),
                        frames_to_ns(p, (int64_t) p->read_pos - (int64_t) p->pending_silence));
}

/* Reads up to count frames of the timeline into dst (NULL: skip them). Stops early on an empty queue or a break. */
static uint32_t read_frames(ac_audio_pipeline *p, int16_t *dst, uint32_t count, read_status *status) {
    uint32_t got = 0;
    *status = READ_OK;
    while (got < count) {
        read_status st = prepare(p);
        if (st != READ_OK) {
            *status = st;
            break;
        }
        if (p->pending_silence > 0) {
            uint32_t n = count - got < p->pending_silence ? count - got : p->pending_silence;
            if (dst) {
                memset(dst + (size_t) got * p->channels, 0, (size_t) n * p->channels * sizeof(int16_t));
            }
            p->pending_silence -= n;
            got += n;
            continue;
        }
        audio_chunk *c = tail_chunk(p);
        uint32_t n = c->frames - p->read_pos;
        if (n > count - got) {
            n = count - got;
        }
        if (dst) {
            memcpy(dst + (size_t) got * p->channels, c->pcm + (size_t) p->read_pos * p->channels,
                   (size_t) n * p->channels * sizeof(int16_t));
        }
        advance(p, c, n);
        p->starved = false;
        got += n;
    }
    return got;
}

static void zero(ac_audio_pipeline *p, int16_t *out, uint32_t frames) {
    memset(out, 0, (size_t) frames * p->channels * sizeof(int16_t));
}

/* After a short read: an empty queue while playing is an underrun; both restart the timing. */
static void short_read(ac_audio_pipeline *p, read_status st) {
    if (st == READ_EMPTY && !p->starved) {
        p->starved = true;
        atomic_fetch_add_explicit(&p->underruns, 1, memory_order_relaxed);
    }
    p->synced = false;
    p->correcting = false;
}

static void store_error(ac_audio_pipeline *p, int64_t e) {
    int64_t us = e / 1000;
    if (us > INT32_MAX) {
        us = INT32_MAX;
    } else if (us < INT32_MIN) {
        us = INT32_MIN;
    }
    atomic_store_explicit(&p->sync_error_us, (int) us, memory_order_relaxed);
}

/* Not synced, timed: skip what is late, wait in silence for what is early, then play. */
static uint32_t sync_block(ac_audio_pipeline *p, int16_t *out, uint32_t n, int64_t t, int64_t offset_ns) {
    for (int guard = 0; guard < 64; guard++) {
        if (prepare(p) != READ_OK) {
            zero(p, out, n);
            return 0;
        }
        int64_t e = ac_sat_sub64(t, next_target(p, offset_ns));
        if (e > 0) {
            int64_t late = ns_to_frames(p, e);
            if (late > 0) {
                read_status st;
                read_frames(p, NULL, late > (int64_t) UINT32_MAX ? UINT32_MAX : (uint32_t) late, &st);
                continue;
            }
            e = 0;
        }
        store_error(p, e);
        int64_t wait = ns_to_frames(p, ac_sat_neg64(e));
        if (wait >= (int64_t) n) {
            zero(p, out, n);
            return 0;
        }
        uint32_t s = (uint32_t) wait;
        zero(p, out, s);
        p->synced = true;
        p->timed = true;
        p->correcting = false;
        read_status st;
        uint32_t got = read_frames(p, out + (size_t) s * p->channels, n - s, &st);
        if (got < n - s) {
            zero(p, out + (size_t) (s + got) * p->channels, n - s - got);
            short_read(p, st);
        }
        return got;
    }
    zero(p, out, n);
    return 0;
}

/* Crossfade length for a block of n frames. */
static uint32_t crossfade_frames(const ac_audio_pipeline *p, uint32_t n) {
    uint32_t x = p->rate * AC_AUDIO_CROSSFADE_MS / 1000;
    return x > n / 4 ? n / 4 : x;
}

static int16_t mix(int16_t a, int16_t b, uint32_t i, uint32_t x) {
    int32_t wb = (int32_t) i + 1, wa = (int32_t) x + 1 - wb;
    return (int16_t) (((int32_t) a * wa + (int32_t) b * wb) / ((int32_t) x + 1));
}

/* Plays n frames out of n + d (late: d dropped) or n - d (early: d repeated), spliced mid-block. */
static uint32_t splice_block(ac_audio_pipeline *p, int16_t *out, uint32_t n, uint32_t d, bool drop) {
    uint32_t ch = p->channels;
    uint32_t need = drop ? n + d : n - d;
    read_status st;
    uint32_t got = read_frames(p, p->scratch, need, &st);
    if (got < need) {
        uint32_t keep = got < n ? got : n;
        memcpy(out, p->scratch, (size_t) keep * ch * sizeof(int16_t));
        zero(p, out + (size_t) keep * ch, n - keep);
        short_read(p, st);
        return keep;
    }
    const int16_t *sc = p->scratch;
    uint32_t s = n / 2, x = crossfade_frames(p, n);
    memcpy(out, sc, (size_t) s * ch * sizeof(int16_t));
    for (uint32_t i = 0; i < x; i++) {
        for (uint32_t c = 0; c < ch; c++) {
            int16_t a = sc[(size_t) (s + i) * ch + c];
            int16_t b = drop ? sc[(size_t) (s + d + i) * ch + c] : sc[(size_t) (s - d + i) * ch + c];
            out[(size_t) (s + i) * ch + c] = mix(a, b, i, x);
        }
    }
    uint32_t from = drop ? s + x + d : s + x - d;
    memcpy(out + (size_t) (s + x) * ch, sc + (size_t) from * ch, (size_t) (n - s - x) * ch * sizeof(int16_t));
    atomic_fetch_add_explicit(&p->corrections, 1, memory_order_relaxed);
    return n;
}

/* Synced: play n frames, correcting the drift when timed. */
static uint32_t play_block(ac_audio_pipeline *p, int16_t *out, uint32_t n, int64_t t, int64_t offset_ns) {
    read_status st = prepare(p);
    if (st == READ_EMPTY) {
        zero(p, out, n);
        short_read(p, st);
        return 0;
    }
    if (st == READ_BREAK) {
        p->synced = false;
        p->correcting = false;
        if (t != 0) {
            return sync_block(p, out, n, t, offset_ns);
        }
        p->synced = true;
    }
    uint32_t d = 0;
    bool drop = false;
    if (t != 0) {
        int64_t e = ac_sat_sub64(t, next_target(p, offset_ns));
        store_error(p, e);
        int64_t mag = ac_sat_abs64(e);
        if (mag >= (int64_t) AC_AUDIO_RESYNC_MS * 1000000) {
            atomic_fetch_add_explicit(&p->corrections, 1, memory_order_relaxed);
            p->synced = false;
            return sync_block(p, out, n, t, offset_ns);
        }
        if (p->correcting && mag < (int64_t) AC_AUDIO_SETTLED_MS * 1000000) {
            p->correcting = false;
        } else if (!p->correcting && mag >= (int64_t) AC_AUDIO_DEADBAND_MS * 1000000) {
            p->correcting = true;
        }
        if (p->correcting) {
            int64_t want = ns_to_frames(p, mag);
            int64_t cap = (int64_t) n * AC_AUDIO_MAX_CORRECTION_PCT / 100;
            d = (uint32_t) (want < cap ? want : cap);
            drop = e > 0;
        }
    }
    if (d > 0 && crossfade_frames(p, n) > 0) {
        return splice_block(p, out, n, d, drop);
    }
    uint32_t got = read_frames(p, out, n, &st);
    if (got < n) {
        zero(p, out + (size_t) got * p->channels, n - got);
        short_read(p, st);
    }
    return got;
}

static uint32_t render(ac_audio_pipeline *p, int16_t *out, uint32_t n, int64_t t, int64_t offset_ns) {
    if (t == 0) {
        /* The output cannot tell when it plays: in order, no correction. */
        if (!p->synced) {
            p->synced = true;
            p->timed = false;
            p->correcting = false;
        }
        return play_block(p, out, n, 0, offset_ns);
    }
    if (p->synced && !p->timed) {
        p->synced = false;
    }
    if (!p->synced) {
        return sync_block(p, out, n, t, offset_ns);
    }
    return play_block(p, out, n, t, offset_ns);
}

uint32_t ac_audio_pipeline_pull(void *pipeline, int16_t *pcm, uint32_t frames, int64_t first_ns) {
    ac_audio_pipeline *p = pipeline;
    if (!p || !pcm || frames == 0) {
        return 0;
    }
    take_flush(p);
    if (first_ns != 0) {
        int64_t lat = ac_sat_sub64(first_ns, p->time->mono_ns(p->time->ctx)) / 1000;
        atomic_store_explicit(&p->latency_us, lat <= 0 ? 0u : lat >= UINT32_MAX ? UINT32_MAX : (unsigned) lat,
                              memory_order_relaxed);
    }
    int64_t offset_ns = ac_media_clock_offset_ns(p->clock, AC_MEDIA_AUDIO);
    uint32_t real = 0;
    for (uint32_t pos = 0; pos < frames;) {
        uint32_t n = frames - pos < AC_AUDIO_BLOCK_FRAMES ? frames - pos : AC_AUDIO_BLOCK_FRAMES;
        int64_t t = first_ns != 0 ? ac_sat_add64(first_ns, frames_to_ns(p, pos)) : 0;
        real += render(p, pcm + (size_t) pos * p->channels, n, t, offset_ns);
        pos += n;
    }
    ac_gain_apply(&p->gain, pcm, frames, p->channels, p->rate);
    return real;
}

/* ---- Any thread --------------------------------------------------------------------------------------- */

ac_gain *ac_audio_pipeline_gain(ac_audio_pipeline *p) {
    return &p->gain;
}

uint32_t ac_audio_pipeline_frames_queued(ac_audio_pipeline *p) {
    long long q = atomic_load_explicit(&p->queued_frames, memory_order_relaxed);
    return q <= 0 ? 0u : (uint32_t) q;
}

uint64_t ac_audio_pipeline_decode_errors(ac_audio_pipeline *p) {
    return atomic_load_explicit(&p->decode_errors, memory_order_relaxed);
}

uint64_t ac_audio_pipeline_decoded_units(ac_audio_pipeline *p) {
    return atomic_load_explicit(&p->decoded_units, memory_order_relaxed);
}

void ac_audio_pipeline_stats(ac_audio_pipeline *p, ac_audio_stats *out) {
    if (!p || !out) {
        return;
    }
    out->codec = p->codec;
    out->sample_rate = p->rate;
    out->channels = p->channels;
    out->packets_in = atomic_load_explicit(&p->packets_in, memory_order_relaxed);
    out->packets_dropped = atomic_load_explicit(&p->packets_dropped, memory_order_relaxed);
    out->av_offset_ms = ac_media_clock_offset_ms(p->clock);
    out->sync_error_us = atomic_load_explicit(&p->sync_error_us, memory_order_relaxed);
    out->latency_us = atomic_load_explicit(&p->latency_us, memory_order_relaxed);
    out->underruns = atomic_load_explicit(&p->underruns, memory_order_relaxed);
    out->corrections = atomic_load_explicit(&p->corrections, memory_order_relaxed);
    out->volume_db_x100 = ac_volume_gain_to_db_x100(ac_gain_get(&p->gain));
    out->muted = ac_gain_muted(&p->gain);
}
