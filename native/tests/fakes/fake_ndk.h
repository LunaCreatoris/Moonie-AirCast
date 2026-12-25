/*
 * Control side of the fake NDK (fake_ndk.c). The fake records every NDK call as one line of text in a call log,
 * so a test can check what was called and in which order, and exposes knobs to make calls fail or time out.
 *
 * Call log lines (the first word is the call):
 *   create <mime> | create-fail <mime> | format <key>=<value> | configure surface=<window id or 0> |
 *   start | stop | flush | delete | dequeue-input <timeout us> -> <index> | queue-input <index> size=<n> pts=<us> |
 *   release-at <index> ts=<ns> | release <index> render=<0|1> | set-surface <window id or 0> |
 *   win-acquire <id> | win-release <id> | win-geometry <id> <w>x<h> fmt=<f> | win-lock <id> ok|busy |
 *   win-post <id> | win-connect <id> <api> [refused cur=<api>] | win-disconnect <id> <api> | reader-new <window id> <w>x<h> fmt=<f> usage=<u> max=<n> | reader-fail <w>x<h> |
 *   reader-delete <window id> | egl-initialize | egl-surface <id> ok|busy | egl-context | egl-current <id or 0> |
 *   gl-clear <r>,<g>,<b>,<a> | egl-swap <id> | egl-surface-destroy <id> | egl-surface-free <id> |
 *   egl-context-destroy | egl-context-free | egl-release-thread | <egl call> failed | log <prio> <text>
 * An image reader's window gets the id FAKE_READER_ID_BASE, then the next ones.
 * Every function is thread-safe: the renderer's drain thread calls the fake too.
 */
#ifndef FAKE_NDK_H
#define FAKE_NDK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "android/native_window.h"

#define FAKE_LOG_MAX 4096
#define FAKE_LINE_MAX 320
#define FAKE_READER_ID_BASE 900

/* Producer APIs of a window, numbered as NATIVE_WINDOW_API_* in the platform's window.h. */
#define FAKE_API_NONE 0
#define FAKE_API_EGL 1
#define FAKE_API_CPU 2
#define FAKE_API_MEDIA 3

/* Sets a system property read by __system_property_get (cleared by fake_reset). */
void fake_set_property(const char *name, const char *value);

/* Forgets every call and every knob. Windows created before must be freed first. */
void fake_reset(void);

/* Number of lines in the call log, and line i (a copy, valid until the next fake_line call on this thread). */
int fake_count(void);
const char *fake_line(int i);

/* Index of the first line at or after from that starts with prefix, or -1. */
int fake_find(const char *prefix, int from);

/* Number of lines that start with prefix. */
int fake_count_prefix(const char *prefix);

/* Prints the call log to stderr (on a test failure). */
void fake_dump(void);

/* Knobs. */
void fake_fail_create(bool fail);           /* AMediaCodec_createDecoderByType returns NULL */
void fake_input_timeouts(int count);        /* the next count dequeueInputBuffer calls time out */
void fake_input_buffer_size(size_t size);   /* size of every input buffer (default 1 MiB) */
void fake_auto_output(bool on);             /* every queued input yields one output buffer (default on) */
/* Like some hardware decoders: no output until a random access picture (IDR, IRAP) went in since the start or
 * the last flush, which drops the references. Off by default. */
void fake_needs_reference(bool on);
/*
 * Decoder back-pressure, like a hardware decoder whose output buffers stay with the window until they are shown:
 * a queued input waits in one of input_slots slots until an output buffer is free (output_buffers of them), and an
 * output released with releaseOutputBufferAtTime is held until clock_ns reaches its render time. With no free
 * input slot, dequeueInputBuffer calls the input wait hook, then looks again. input_slots 0 turns the model off
 * (the default: every queued input yields an output at once).
 */
void fake_backpressure(int input_slots, int output_buffers, int64_t (*clock_ns)(void));
/* Called (without the fake's lock) each time dequeueInputBuffer waits for its timeout: a test moves its clock on. */
void fake_set_input_wait(void (*wait)(int64_t timeout_us));
/* Output buffers the window still holds (back-pressure model). */
int fake_held_outputs(void);
void fake_fail_set_surface(bool fail);      /* AMediaCodec_setOutputSurface fails */
void fake_fail_image_reader(bool fail);     /* AImageReader_newWithUsage fails */
/* The named EGL call (eglGetDisplay, eglInitialize, eglChooseConfig, eglCreateWindowSurface, eglCreateContext,
 * eglMakeCurrent, eglSwapBuffers) fails from now on; NULL or "" for none. */
void fake_fail_egl(const char *call);

/* EGL surfaces and contexts not freed yet (destroyed and released count as freed). */
int fake_egl_live(void);

/* Image readers alive (created and not deleted yet). */
int fake_image_readers(void);

/* Bytes of the last queued input buffer (a copy), and its length. */
size_t fake_last_input(uint8_t *out, size_t capacity);

/* Output buffers waiting to be dequeued. */
int fake_pending_outputs(void);

/*
 * The next dequeueOutputBuffer answers AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED (before any output buffer), and
 * getOutputFormat then gives width x height and, when has_crop, the inclusive crop rectangle (left, top, right,
 * bottom) under the "crop" key, as a decoder does for a picture whose coded size is padded.
 */
void fake_output_format(int32_t width, int32_t height, bool has_crop, int32_t left, int32_t top, int32_t right,
                        int32_t bottom);

/*
 * A fake window: width x height pixels, a stride wider than the width (to catch stride bugs). Like a BufferQueue,
 * it takes one producer API at a time: a codec configured on it connects the media API and a CPU lock then fails,
 * and a CPU lock connects the CPU API for good, so a codec configured afterwards fails, like on a device.
 */
ANativeWindow *fake_window_new(int id, int32_t width, int32_t height);
void fake_window_free(ANativeWindow *window);
int fake_window_refs(const ANativeWindow *window);      /* references held besides the test's own */
bool fake_window_connected(const ANativeWindow *window); /* a codec renders into it */
int fake_window_api(const ANativeWindow *window);        /* the connected producer API (FAKE_API_*) */
int fake_window_posts(const ANativeWindow *window);      /* buffers posted: unlockAndPost, eglSwapBuffers */
/* True when every visible pixel of the last posted buffer is opaque black (RGBA 0,0,0,255). */
bool fake_window_black(const ANativeWindow *window);

#endif
