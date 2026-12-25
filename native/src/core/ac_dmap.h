/*
 * Moonie AirCast native core: what the sender says about the track (its metadata and its cover).
 *
 * Three pieces the client sends with SET_PARAMETER while audio plays (UxPlay raop_handlers.h, then the
 * audio_set_metadata, audio_set_coverart and audio_set_progress callbacks):
 *   - DMAP metadata (application/x-dmap-tagged): ac_dmap_parse reads the title, artist and album;
 *   - the cover image (image/jpeg or image/png): ac_cover keeps one copy, up to AC_COVER_ART_MAX bytes;
 *   - the progress ("progress: start/current/end" in RTP frames): ac_progress turns it into milliseconds and
 *     extrapolates the position while the track plays.
 *
 * None of these is thread-safe: the engine holds its own lock around them. None keeps a pointer to the caller's
 * buffers.
 */
#ifndef AIRCAST_CORE_DMAP_H
#define AIRCAST_CORE_DMAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bytes kept for each text field, NUL included. Longer text is cut on a UTF-8 character boundary. */
#define AC_DMAP_TEXT_MAX 256
/* Nesting accepted in a DMAP buffer (mlit inside mlcl inside ...); deeper is malformed. */
#define AC_DMAP_MAX_DEPTH 8

typedef struct ac_track_meta {
    char title[AC_DMAP_TEXT_MAX];  /* DMAP minm */
    char artist[AC_DMAP_TEXT_MAX]; /* DMAP asar */
    char album[AC_DMAP_TEXT_MAX];  /* DMAP asal */
    int64_t duration_ms;           /* DMAP astm, -1 when absent */
} ac_track_meta;

/*
 * Parses a DMAP buffer: items of a 4-byte tag, a 4-byte big-endian length and the data; the containers mlit,
 * mlcl, mdcl, cmst, mcon and msrv are entered, unknown items are skipped. Text is UTF-8: invalid sequences and
 * control characters become U+FFFD, the text stops at an embedded NUL. All or nothing: on AC_OK, out holds what
 * was found (missing fields empty); on AC_ERR_INVALID (an item running past its container, too deep a nesting,
 * a NULL buffer with len > 0) out is cleared. An empty buffer is valid and clears out.
 */
int ac_dmap_parse(const uint8_t *buf, size_t len, ac_track_meta *out);

/* The cover image. */
typedef struct ac_cover {
    uint8_t *data;
    size_t len;
    int32_t generation; /* bumped on every change, from 0 */
} ac_cover;

void ac_cover_init(ac_cover *cover);
void ac_cover_free(ac_cover *cover);

/*
 * Replaces the image with a copy of len bytes. len 0 (or data NULL) clears it. Returns AC_OK (the generation
 * moved), AC_ERR_INVALID when len > AC_COVER_ART_MAX (ignored: the previous image stays), AC_ERR_NOMEM.
 */
int ac_cover_set(ac_cover *cover, const uint8_t *data, size_t len);

/*
 * As ac_cover_art (aircast.h): *len (may be NULL) gets the size in every case. Returns the generation,
 * AC_ERR_INVALID when cap is too small (nothing copied) or AC_ERR_NOT_FOUND when there is no image.
 */
int32_t ac_cover_copy(const ac_cover *cover, uint8_t *out, size_t cap, size_t *len);

/* The track's progress. */
typedef struct ac_progress {
    bool known;
    int64_t position_ms; /* at set_ns */
    int64_t duration_ms;
    int64_t set_ns;      /* CLOCK_MONOTONIC time of the report */
} ac_progress;

/*
 * Reads "progress: start/current/end" (RTP frame counts, 32-bit, wrapping) at sample_rate. position =
 * (current - start) / rate, duration = (end - start) / rate, both modulo 2^32, the position clamped to the
 * duration. Returns AC_OK, or AC_ERR_INVALID (out->known false) when sample_rate is 0 or end == start.
 */
int ac_progress_set(ac_progress *out, uint32_t start, uint32_t current, uint32_t end, uint32_t sample_rate,
                    int64_t now_ns);

/*
 * The position at now_ns: extrapolated from the report while playing, the reported one while paused, never past
 * the duration. -1 if unknown.
 */
int64_t ac_progress_position_ms(const ac_progress *progress, int64_t now_ns, bool playing);

/* Playback pauses at now_ns: keeps the extrapolated position as the new report, so the pause freezes it there. */
void ac_progress_rebase(ac_progress *progress, int64_t now_ns);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_CORE_DMAP_H */
