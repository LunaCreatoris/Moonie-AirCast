/*
 * The Android PCM output: an ac_pcm_output (aircast.h) over an AAudio stream in pull mode.
 *
 * - open builds a 16-bit output stream: low-latency performance mode, shared, usage media, content music, at the
 *   rate and channel count asked for (a stream the platform opens at another rate or channel count is refused with
 *   AC_ERR_UNSUPPORTED: there is no resampling). The buffer starts at two bursts.
 * - Once started, AAudio's data callback asks the core's ac_pcm_pull_fn for exactly the frames it needs, with the
 *   CLOCK_MONOTONIC time the first of them will be heard: from AAudioStream_getTimestamp when the stream has one
 *   (the frame it reports, extrapolated to the frames written), otherwise now plus the buffer (frames written minus
 *   the buffer are being heard now). The callback never blocks and never takes a lock.
 * - Each new underrun (AAudioStream_getXRunCount) grows the buffer by one burst, up to max_buffer_ms (100 ms) or the
 *   stream's capacity.
 * - A disconnect or any other stream error (a route change: HDMI, an AV receiver or headphones coming or going)
 *   restarts the stream: the restart thread closes it and opens a new one with the same settings, started again if
 *   it was playing. A failed reopen is tried again every 250 ms until it works or the output is closed.
 *   Frame numbers (stats, first_ns) and the underrun count go on across restarts.
 * - stats: frame_position and time_ns from the stream's timestamp (frame_position -1 when there is none),
 *   frames_written (since open), buffer_frames, burst_frames, underruns.
 * All control functions are thread-safe.
 */
#ifndef AIRCAST_ANDROID_AUDIO_AAUDIO_H
#define AIRCAST_ANDROID_AUDIO_AAUDIO_H

#include <stdbool.h>
#include <stdint.h>

#include "aircast/aircast.h"

typedef struct ac_aaudio ac_aaudio;

typedef struct ac_aaudio_options {
    uint32_t size;                      /* sizeof(ac_aaudio_options) */
    int64_t (*now_ns)(void *clock_ctx); /* monotonic clock; NULL: CLOCK_MONOTONIC */
    void *clock_ctx;
    bool manual_restart;                /* no restart thread: the caller runs ac_aaudio_service (tests) */
    uint32_t max_buffer_ms;             /* largest buffer the underruns may grow to; 0: 100 */
} ac_aaudio_options;

/* Creates an output; options may be NULL. Returns NULL when memory or the restart thread cannot be had. */
ac_aaudio *ac_aaudio_create(const ac_aaudio_options *options);

/* Closes the stream if open, stops the restart thread and frees the output. NULL is accepted. */
void ac_aaudio_destroy(ac_aaudio *out);

/* The ac_pcm_output to give to ac_create. Valid until ac_aaudio_destroy. */
const ac_pcm_output *ac_aaudio_output(ac_aaudio *out);

/* Runs a pending restart now (with manual_restart). Returns true when a new stream was opened. */
bool ac_aaudio_service(ac_aaudio *out);

/* Number of stream restarts since create. */
uint32_t ac_aaudio_restarts(ac_aaudio *out);

#endif
