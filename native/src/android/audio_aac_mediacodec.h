/*
 * The Android AAC decoder: an ac_audio_decoder (aircast.h) that decodes AAC-LC and AAC-ELD access units with
 * AMediaCodec ("audio/mp4a-latm", raw frames, no ADTS) into interleaved 16-bit PCM.
 *
 * - open picks the decoder by name, in this order: c2.android.aac.decoder, OMX.google.aac.decoder (both are the
 *   platform's software FDK decoder, which handles ELD; some vendor hardware AAC decoders do not), and only then
 *   the default decoder for the type. A candidate that cannot be created, configured or started is skipped.
 * - The AudioSpecificConfig goes in as csd-0. With no asc given, open builds it from the codec, rate and channel
 *   count (ac_aac_build_asc): F8 E8 50 00 for AAC-ELD and 12 10 for AAC-LC at 44.1 kHz stereo, the values the
 *   AirPlay sender uses.
 * - decode queues one access unit (waiting at most input_timeout_us for an input buffer), then collects every
 *   decoded buffer ready, waiting at most output_timeout_us for the first one. The decoder's delay means the first
 *   units give no PCM. PCM that does not fit in cap is kept for the next call (up to AC_AAC_MC_PENDING_FRAMES
 *   frames; beyond that it is dropped and counted). Decoded audio with another channel count than the one opened
 *   is converted (mono to both channels, stereo averaged to mono, extra channels dropped).
 *   Returns AC_OK, AC_ERR_STATE when not open, AC_ERR_INVALID for bad arguments or a unit larger than the
 *   decoder's input buffer, AC_ERR_TIMEOUT when no input buffer came in time (the unit is lost), AC_ERR_IO when the
 *   decoder failed. *frames is always set, also on an error (PCM decoded from earlier units may come out).
 * - flush drops the decoder's state and the pending PCM (the csd stays, the platform resubmits it); close deletes
 *   the decoder. All functions are thread-safe.
 */
#ifndef AIRCAST_ANDROID_AUDIO_AAC_MEDIACODEC_H
#define AIRCAST_ANDROID_AUDIO_AAC_MEDIACODEC_H

#include <stddef.h>
#include <stdint.h>

#include "aircast/aircast.h"

#define AC_AAC_MC_PENDING_FRAMES 4096

typedef struct ac_aac_mc ac_aac_mc;

typedef struct ac_aac_mc_options {
    uint32_t size;             /* sizeof(ac_aac_mc_options) */
    int64_t input_timeout_us;  /* wait for an input buffer; 0: 10000 */
    int64_t output_timeout_us; /* wait for the first decoded buffer of a call; 0: 2000 */
} ac_aac_mc_options;

/* Statistics of the decoder (tests, logs). */
typedef struct ac_aac_mc_stats {
    uint64_t units;          /* access units queued */
    uint64_t frames_out;     /* PCM frames returned */
    uint64_t frames_dropped; /* PCM frames lost to a full pending buffer */
    uint64_t input_timeouts; /* units lost for want of an input buffer */
} ac_aac_mc_stats;

/* Creates a decoder port; options may be NULL. Returns NULL when memory runs out. */
ac_aac_mc *ac_aac_mc_create(const ac_aac_mc_options *options);

/* Closes the decoder if open and frees it. NULL is accepted. */
void ac_aac_mc_destroy(ac_aac_mc *dec);

/* The ac_audio_decoder to give to ac_create. Valid until ac_aac_mc_destroy. */
const ac_audio_decoder *ac_aac_mc_decoder(ac_aac_mc *dec);

/* The name of the decoder in use (the type's mime for the default one), or "" when not open. */
const char *ac_aac_mc_name(ac_aac_mc *dec);

void ac_aac_mc_get_stats(ac_aac_mc *dec, ac_aac_mc_stats *out);

/*
 * Writes the AudioSpecificConfig of an AirPlay AAC stream: AAC-LC (object type 2) or AAC-ELD (object type 39,
 * 480-sample frames, no resilience tools, no extensions). sample_rate must be one of the standard AAC rates and
 * channels 1..7. Returns AC_OK and sets *len, or AC_ERR_INVALID (bad codec, rate, channels, or cap too small).
 */
int ac_aac_build_asc(int32_t codec, uint32_t sample_rate, uint32_t channels, uint8_t *out, size_t cap, size_t *len);

#endif
