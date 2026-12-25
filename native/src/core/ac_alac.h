/*
 * Moonie AirCast: the ALAC decoder of the core, Apple's own decoder (native/third_party/alac) behind the
 * ac_audio_decoder port of aircast.h, for AC_AUDIO_ALAC only.
 *
 * AirPlay audio-only streams send one ALAC frame per RTP packet: 352 frames of 16-bit stereo at 44.1 kHz. The
 * decoder takes its configuration from a magic cookie (a 24-byte ALACSpecificConfig, optionally wrapped in its
 * 12-byte 'alac' atom header) or, when there is none, uses that AirPlay configuration. Only 16-bit mono or stereo
 * is accepted, which is all AirPlay sends.
 *
 * Every frame header is checked before Apple's decoder sees it (the decoder itself trusts its input), so a
 * malformed or truncated frame returns AC_ERR_INVALID and never reads or writes out of bounds.
 *
 * Not thread-safe: one decoder per audio stream, used from one thread at a time.
 */
#ifndef AC_ALAC_H
#define AC_ALAC_H

#include <stddef.h>
#include <stdint.h>

#include "aircast/aircast.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The AirPlay ALAC configuration, used when open gets no cookie. */
#define AC_ALAC_AIRPLAY_FRAME_LENGTH 352u
#define AC_ALAC_AIRPLAY_SAMPLE_RATE 44100u
#define AC_ALAC_AIRPLAY_CHANNELS 2u

/* Size of an ALACSpecificConfig, the cookie written by ac_alac_cookie_from_fmtp. */
#define AC_ALAC_COOKIE_SIZE 24u

/* Bounds accepted for a configuration's frame length. */
#define AC_ALAC_MIN_FRAME_LENGTH 32u
#define AC_ALAC_MAX_FRAME_LENGTH 4096u

/* The decoded fields of a configuration (big-endian on the wire). */
typedef struct ac_alac_config {
    uint32_t frame_length;
    uint8_t compatible_version;
    uint8_t bit_depth;
    uint8_t pb;
    uint8_t mb;
    uint8_t kb;
    uint8_t channels;
    uint16_t max_run;
    uint32_t max_frame_bytes;
    uint32_t avg_bit_rate;
    uint32_t sample_rate;
} ac_alac_config;

typedef struct ac_alac ac_alac;

/* A closed decoder, or NULL when memory runs out. */
ac_alac *ac_alac_create(void);

/* Closes and frees the decoder. NULL is accepted. */
void ac_alac_destroy(ac_alac *alac);

/*
 * Opens (or reopens) the decoder. cookie may be NULL (cookie_len 0): the AirPlay configuration with sample_rate
 * and channels is used. Otherwise cookie is a 24-byte ALACSpecificConfig or the same with its 'alac' atom header
 * (36 bytes); trailing channel layout data is ignored. sample_rate and channels must match the configuration.
 * AC_OK, AC_ERR_INVALID (bad or unsupported configuration), AC_ERR_NOMEM.
 */
int ac_alac_open(ac_alac *alac, const uint8_t *cookie, size_t cookie_len, uint32_t sample_rate,
                 uint32_t channels);

/*
 * Decodes one frame (one RTP payload) into at most cap frames of interleaved 16-bit PCM. *frames gets the frames
 * written (0 on error). AC_OK; AC_ERR_STATE when not open; AC_ERR_INVALID for a malformed or truncated frame, or
 * when the frame holds more than cap frames (nothing is written then).
 */
int ac_alac_decode(ac_alac *alac, const uint8_t *in, size_t len, int16_t *pcm, size_t cap, size_t *frames);

/* Forgets the stream position. ALAC frames are independent, so the decoder stays open and ready. */
void ac_alac_flush(ac_alac *alac);

/* Releases the decoder's buffers; it may be opened again. */
void ac_alac_close(ac_alac *alac);

/* The configuration in use. AC_OK, or AC_ERR_STATE when not open. */
int ac_alac_get_config(const ac_alac *alac, ac_alac_config *out);

/*
 * Parses a legacy RAOP "a=fmtp" ALAC line ("96 352 0 16 40 10 14 2 255 0 0 44100": payload type, frame length,
 * compatible version, bit depth, pb, mb, kb, channels, max run, max frame bytes, average bit rate, sample rate)
 * into a 24-byte cookie. AC_OK or AC_ERR_INVALID (wrong field count, a value out of its range).
 */
int ac_alac_cookie_from_fmtp(const char *fmtp, uint8_t cookie[AC_ALAC_COOKIE_SIZE]);

/*
 * Fills port with this decoder behind the ac_audio_decoder interface (ctx is alac). Its open accepts
 * AC_AUDIO_ALAC only (AC_ERR_UNSUPPORTED otherwise) and treats asc as the magic cookie.
 */
void ac_alac_port(ac_alac *alac, ac_audio_decoder *port);

#ifdef __cplusplus
}
#endif

#endif /* AC_ALAC_H */
