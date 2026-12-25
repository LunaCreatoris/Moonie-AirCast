/*
 * The Android video sink: an ac_video_sink (aircast.h) that decodes Annex B access units with AMediaCodec
 * straight into an ANativeWindow (the app's Surface).
 *
 * - configure creates the decoder (H.264 "video/avc" or H.265 "video/hevc") on the current window. With no
 *   window yet, the configuration waits and the decoder starts when a window is attached.
 * - submit never drops a compressed unit for a short decoder stall: one lost P slice breaks every picture after it
 *   until the next random access picture, which the client sends once per stream. With no free input buffer it
 *   waits in input_timeout_us (10 ms) steps, up to input_budget_us (250 ms) in all, on the caller's thread (the
 *   UxPlay mirror thread; the TCP stream backs up meanwhile). Policy chosen over a queue drained by a feeder thread:
 *   the wait is short and bounded, the decoder's own input buffers are the queue, and submit keeps its synchronous
 *   result. Between two steps the lock goes to any waiting control call (window, configure, clear, destroy), so a
 *   detach never waits for the stall, and the unit is checked again against the decoder as it then is. Only past
 *   the budget is the unit dropped, as a last resort: counted as a timeout and logged as a warning. A unit that does
 *   not start with a start code (UxPlay sets its first byte to 1 when it could not decrypt it) is dropped and
 *   counted, never fed to the decoder. Every 2 s a debug log line counts the drops per reason, the longest input
 *   wait (inwait_max) and the submits that waited more than one step (stall).
 *   An AirPlay client sends one random access picture (IDR / IRAP) per stream, then only P slices. After a
 *   decoder start, the last parameter sets seen (SPS/PPS, VPS) are injected in front of the next unit
 *   when it does not carry them itself, and that unit is decoded even when it is a P slice: the picture comes back
 *   as the client refreshes it, instead of freezing until an IDR that never comes. Only a decoder with no
 *   parameter sets known for its codec drops units until a random access picture. A watchdog clear keeps the
 *   parameter sets (the session goes on); any other clear forgets them.
 * - A drain thread dequeues decoded frames and hands each one to AMediaCodec_releaseOutputBufferAtTime, on a
 *   timeline anchored at the first frame. A negative A/V offset delays the picture by that much; a positive one
 *   cannot show the picture early and leaves it on time (the audio side is to wait instead). The timeline caps how
 *   far ahead a frame is planned: one due more than 60 ms after now plus the A/V delay re-anchors the timeline and
 *   shows at once (counted as reanchor early). An output buffer released for a later time stays with the window
 *   until then; held for long, the decoder runs out of output buffers and stops taking input. A frame more than
 *   100 ms late re-anchors too (reanchor late); one less late shows at once.
 * - submit_timed takes the same path as submit, so a compressed unit is never dropped for a short stall;
 *   only the render time differs. A unit with a present time (CLOCK_MONOTONIC ns, the A/V offset already in it)
 *   is released for that time: a late one shows at once and is counted as late, one more than 1 s ahead is
 *   not trusted and shows at once. present_ns 0 falls back to the timeline above. AC_UNIT_DISCONTINUITY forgets
 *   the timeline's anchor first; AC_UNIT_KEYFRAME marks a random access picture the scan may not see.
 * - flush only resets the render timeline: the decoder and its reference pictures stay. UxPlay calls it whenever
 *   any connection closes, also another client's short one while a mirror runs; a real end comes as stop_and_clear.
 * - stop_and_clear deletes the decoder first (which disconnects it from the window), then locks the window,
 *   fills it with opaque black and posts it. It is safe with no window and with no decoder.
 * - The window may be attached, replaced or detached (NULL) at any time, also mid-stream. A replacement moves the
 *   decoder with AMediaCodec_setOutputSurface. A detach moves the running decoder onto a placeholder window (an
 *   AImageReader's) before returning, so the caller may destroy the Surface right after; the decoder keeps decoding
 *   there without rendering, and the next window takes it over with its reference pictures intact. When the
 *   placeholder or a move fails, the decoder is deleted instead and a new one starts on the next window. The
 *   renderer holds its own window reference (acquire / release).
 *
 * submit returns AC_OK when the unit was queued or deliberately dropped (no window yet, waiting for a random
 * access picture), AC_ERR_TIMEOUT when no input buffer came within the budget, or the decoder failed (dropped), AC_ERR_STATE when nothing is
 * configured (dropped), AC_ERR_INVALID for an empty unit. Every dropped unit is counted in frames_dropped.
 * All functions are thread-safe.
 */
#ifndef AIRCAST_ANDROID_VIDEO_MEDIACODEC_H
#define AIRCAST_ANDROID_VIDEO_MEDIACODEC_H

#include <stdbool.h>
#include <stdint.h>

#include <android/native_window.h>

#include "aircast/aircast.h"

typedef struct ac_mc_video ac_mc_video;

typedef struct ac_mc_options {
    uint32_t size;                      /* sizeof(ac_mc_options) */
    int64_t (*now_ns)(void *clock_ctx); /* monotonic clock (System.nanoTime base); NULL: CLOCK_MONOTONIC */
    void *clock_ctx;
    bool manual_drain;                  /* no drain thread: the caller drives ac_mc_video_drain_once (tests) */
    int64_t input_timeout_us;           /* one input buffer wait; 0: 10000 */
    int64_t input_budget_us;            /* total input buffer wait before a last-resort drop; 0: 250000 */
} ac_mc_options;

/* Creates a renderer; options may be NULL. Returns NULL when memory runs out. */
ac_mc_video *ac_mc_video_create(const ac_mc_options *options);

/* Stops the decoder, releases the window and frees the renderer. NULL is accepted. */
void ac_mc_video_destroy(ac_mc_video *video);

/* The ac_video_sink to give to ac_create. Valid until ac_mc_video_destroy. */
const ac_video_sink *ac_mc_video_sink(ac_mc_video *video);

/* Attaches a window (the renderer acquires its own reference), replaces it, or detaches it (NULL). */
void ac_mc_video_set_window(ac_mc_video *video, ANativeWindow *window);

/* Sets the A/V offset in ms, clamped to -500..500. Negative: the picture is shown that much later. */
void ac_mc_video_set_av_offset_ms(ac_mc_video *video, int32_t offset_ms);

/* Dequeues and releases at most one decoded frame. Returns 1 when a frame was handled, 0 otherwise. */
int ac_mc_video_drain_once(ac_mc_video *video, int64_t timeout_us);

#endif
