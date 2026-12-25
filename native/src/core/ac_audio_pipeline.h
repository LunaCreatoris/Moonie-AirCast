/*
 * Moonie AirCast native core: the audio pipeline, from compressed packets to the PCM output's pull. Drift is
 * corrected in the pull without resampling, and gain and mute are applied to the PCM here, in the core.
 *
 *   protocol audio thread                                   PCM output real-time thread
 *   ac_audio_pipeline_push_packet                           ac_audio_pipeline_pull (an ac_pcm_pull_fn)
 *     -> ac_media_clock_base_ns (target time)                 -> picks the frames due at first_ns
 *     -> ac_audio_decoder port (decode)                       -> drift correction (below)
 *     -> lock-free queue of timed PCM chunks  ------------->  -> gain and mute (ac_gain)
 *
 * Decoding goes through the ac_audio_decoder port only: the platform's AAC decoder, or a core-side
 * implementation of the same port (ALAC). The pipeline opens it at create and closes it at destroy.
 *
 * Timing: each chunk carries base_ns (ac_media_clock_base_ns, the user's offset excluded) and pts_ns (the
 * sender's time). A frame is due at base_ns + ac_media_clock_offset_ns(AUDIO) + index / rate, the offset read
 * live on every pull. The error e = (when the output will play the next frame) - (when it is due):
 *   |e| < AC_AUDIO_DEADBAND_MS                 nothing (once correcting, until |e| < AC_AUDIO_SETTLED_MS);
 *   AC_AUDIO_DEADBAND_MS..AC_AUDIO_RESYNC_MS   drop (late) or repeat (early) at most AC_AUDIO_MAX_CORRECTION_PCT
 *                                              percent of each block (2 ms per 20 ms), spliced with a
 *                                              AC_AUDIO_CROSSFADE_MS crossfade, no resampling;
 *   >= AC_AUDIO_RESYNC_MS, an underrun, a discontinuity, a flush
 *                                              hard resync: late frames are skipped, early ones wait in silence.
 * A gap in the sender's timeline (lost packets) becomes silence of the same length, an overlap is skipped. When
 * the output cannot tell first_ns (0), the audio plays in order without correction.
 *
 * Threads: push_packet, push_pcm and flush belong to one producer thread at a time; pull to the output's thread
 * (it never blocks, never allocates, never logs). stats, the gain and ac_audio_pipeline_frames_queued may be read
 * from any thread.
 */
#ifndef AIRCAST_CORE_AUDIO_PIPELINE_H
#define AIRCAST_CORE_AUDIO_PIPELINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aircast/aircast.h"
#include "ac_media_clock.h"
#include "ac_volume.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AC_AUDIO_MAX_CHANNELS 2
#define AC_AUDIO_CHUNK_FRAMES 1024u   /* frames per queued chunk (bigger decodes are split) */
#define AC_AUDIO_QUEUE_CHUNKS 256u    /* queue size, a power of two: >= 2 s of 352-frame ALAC packets */
#define AC_AUDIO_DECODE_FRAMES 4096u  /* the most frames one packet may decode to */
#define AC_AUDIO_BLOCK_FRAMES 1024u   /* pull works on blocks of at most this many frames */
#define AC_AUDIO_DEADBAND_MS 15
#define AC_AUDIO_SETTLED_MS 5
#define AC_AUDIO_RESYNC_MS 300
#define AC_AUDIO_MAX_CORRECTION_PCT 10
#define AC_AUDIO_CROSSFADE_MS 1
#define AC_AUDIO_GAP_MS 2             /* a timeline gap or overlap below this is jitter, ignored */

/*
 * The configuration of the AudioSpecificConfig-like blob the decoders expect for each AirPlay codec, as UxPlay's
 * renderer passes them (audio_renderer.c): AAC-ELD F8E85000, AAC-LC 1210, ALAC the 24-byte ALACSpecificConfig
 * (frame length 352, 16 bits, pb 40, mb 10, kb 14, 2 channels, 44100 Hz). Returns AC_OK or AC_ERR_INVALID.
 */
int ac_audio_default_asc(int32_t codec, const uint8_t **asc, size_t *len);

typedef struct ac_audio_pipeline_params {
    int32_t codec;                    /* ac_audio_codec */
    uint32_t sample_rate;             /* 44100 for AirPlay */
    uint32_t channels;                /* 1 or 2 */
    const uint8_t *asc;               /* NULL: ac_audio_default_asc(codec) */
    size_t asc_len;
    const ac_audio_decoder *decoder;  /* complete port (open, decode, flush, close); NULL: push_pcm only */
    ac_media_clock *clock;            /* required; shared with the video side */
    const ac_ns_clock *time;          /* NULL: the system clocks (for latency_us only) */
} ac_audio_pipeline_params;

typedef struct ac_audio_pipeline ac_audio_pipeline;

/*
 * Allocates the queue and opens the decoder (decoder->open(codec, asc, rate, channels)). NULL on a bad parameter,
 * an allocation failure or a decoder that fails to open.
 */
ac_audio_pipeline *ac_audio_pipeline_create(const ac_audio_pipeline_params *params);

/* Closes the decoder and frees everything. The PCM output must have stopped pulling first. NULL is a no-op. */
void ac_audio_pipeline_destroy(ac_audio_pipeline *pipeline);

/*
 * One compressed packet (one access unit) stamped with the sender's time and its local conversion (see
 * ac_media_clock.h). Decodes it and queues the PCM. AC_OK; AC_ERR_STATE when the media clock is stopped;
 * AC_ERR_UNSUPPORTED without a decoder; the decoder's error when it fails; AC_ERR_NOMEM when the queue is full.
 * Every packet not queued counts in packets_dropped. PCM the decoder returns together with an error is queued
 * all the same; every decoder error but AC_ERR_TIMEOUT (no input buffer in time) counts in decode_errors.
 */
int ac_audio_pipeline_push_packet(ac_audio_pipeline *pipeline, const uint8_t *data, size_t len, int64_t remote_ns,
                                  int64_t local_ns);

/*
 * Already decoded PCM (frames interleaved frames) whose first frame has the sender time pts_ns and is due at
 * base_ns (user's offset excluded, never 0); flags AC_MEDIA_DISCONTINUITY restarts the timing here. Same
 * returns as push_packet. For core-side decoders that bypass the port, and for the tests.
 */
int ac_audio_pipeline_push_pcm(ac_audio_pipeline *pipeline, const int16_t *pcm, size_t frames, int64_t pts_ns,
                               int64_t base_ns, uint32_t flags);

/* Forgets every queued frame and flushes the decoder (the sender paused, skipped or seeked). Producer thread. */
void ac_audio_pipeline_flush(ac_audio_pipeline *pipeline);

/* The ac_pcm_pull_fn: pass ac_audio_pipeline_pull with the pipeline as pull_ctx to ac_pcm_output.open. */
uint32_t ac_audio_pipeline_pull(void *pipeline, int16_t *pcm, uint32_t frames, int64_t first_ns);

/* The gain stage: ac_gain_set / ac_gain_set_muted on it from any thread. */
ac_gain *ac_audio_pipeline_gain(ac_audio_pipeline *pipeline);

/* Frames waiting in the queue (approximate while the threads run). */
uint32_t ac_audio_pipeline_frames_queued(ac_audio_pipeline *pipeline);

/* Decoder failures so far, timeouts excluded (the engine decides when to stop with AC_STOP_AUDIO_DECODER). */
uint64_t ac_audio_pipeline_decode_errors(ac_audio_pipeline *pipeline);

/* Decoder calls so far that gave PCM out, an error with it included (the engine's bound on a run of timeouts). */
uint64_t ac_audio_pipeline_decoded_units(ac_audio_pipeline *pipeline);

/*
 * Fills out (a whole ac_audio_stats): codec, sample_rate, channels, packets_in, packets_dropped,
 * av_offset_ms, sync_error_us (the last error measured, + = late), latency_us (first_ns - now at the last pull),
 * underruns, corrections, volume_db_x100 (the target gain), muted.
 */
void ac_audio_pipeline_stats(ac_audio_pipeline *pipeline, ac_audio_stats *out);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_CORE_AUDIO_PIPELINE_H */
