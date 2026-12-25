/*
 * Control side of the fake audio NDK (fake_audio_ndk.c): AMediaCodec and AMediaFormat as an AAC decoder sees them,
 * AAudio output streams, and the adapters' log (ac_android_log). It records every call as one line of text, so a
 * test can check what was called and in which order, and exposes knobs to make calls fail. The video sink has its
 * own fake (native/tests/fakes/fake_ndk.c); the two are never linked together.
 *
 * Call log lines (the first word is the call):
 *   codec-by-name <name> | codec-by-name-missing <name> | codec-by-type <mime> | codec-by-type-missing <mime> |
 *   format <key>=<value> (csd-0 in lowercase hex) | configure <name> | configure-refused <name> | start <name> |
 *   start-refused <name> | stop <name> | flush <name> | delete <name> | queue-input size=<n> pts=<us> |
 *   release-output <index> | aa-open rate=<r> ch=<c> fmt=<f> share=<s> perf=<p> usage=<u> content=<t> |
 *   aa-open-fail | aa-start | aa-stop | aa-close | aa-buffer <asked> -> <set> | log <level> <text>
 * Every function is thread-safe.
 */
#ifndef FAKE_AUDIO_NDK_H
#define FAKE_AUDIO_NDK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <aaudio/AAudio.h>

#define FAKE_AUDIO_LOG_MAX 4096
#define FAKE_AUDIO_LINE_MAX 200

/* Forgets every call, knob and stream. */
void fake_audio_reset(void);

int fake_audio_count(void);
/* Line i (a copy, valid until the next call on this thread). */
const char *fake_audio_line(int i);
/* Index of the first line at or after from that starts with prefix, or -1. */
int fake_audio_find(const char *prefix, int from);
int fake_audio_count_prefix(const char *prefix);
void fake_audio_dump(void);

/* ---- AMediaCodec ---- */

/* Comma-separated decoder names AMediaCodec_createCodecByName knows (default: none). */
void fake_audio_codec_names(const char *names);
/* Whether AMediaCodec_createDecoderByType finds a decoder (default true). */
void fake_audio_codec_by_type(bool available);
/* The decoder called name (or the type's mime) refuses the step "configure" or "start". */
void fake_audio_codec_refuse(const char *name, const char *step);
/*
 * Output model: after the first priming inputs, every queued input yields one output buffer of frames frames with
 * channels channels (default 480 frames, 2 channels, priming 0). A channel count other than the configured one is
 * announced with AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED before the first output.
 */
void fake_audio_codec_output(int frames, int channels, int priming);
/* The next count dequeueInputBuffer calls time out. */
void fake_audio_codec_input_timeouts(int count);
/* Size of every input buffer (default 8192). */
void fake_audio_codec_input_size(size_t size);
/* The next dequeueOutputBuffer call returns this error (AMEDIA_ERROR_*). */
void fake_audio_codec_output_error(int status);
/* Sample of the fake decoder's output number output (0 from the first one), frame and channel. */
int16_t fake_audio_sample(int output, int frame, int channel);
/* Bytes of the last queued input (a copy) and its length. */
size_t fake_audio_last_input(uint8_t *out, size_t cap);
/* Decoders alive (created, not deleted). */
int fake_audio_codecs_alive(void);

/* ---- AAudio ---- */

void fake_aa_fail_open(int count);        /* the next count openStream calls fail */
void fake_aa_fail_start(bool fail);       /* requestStart fails */
void fake_aa_burst(int32_t frames);       /* frames per burst of new streams (default 192) */
void fake_aa_capacity(int32_t frames);    /* buffer capacity of new streams (default 8192) */
void fake_aa_actual(int32_t rate, int32_t channels); /* what new streams open at; 0: as asked */
/* Timestamp of the current stream: ok false makes getTimestamp fail (the default). */
void fake_aa_timestamp(bool ok, int64_t position, int64_t time_ns);
void fake_aa_add_xruns(int32_t count);    /* underruns of the current stream */
/*
 * Runs the current stream's data callback for frames frames into pcm, like AAudio's thread would. Returns the
 * callback's result, or -1 when there is no started stream.
 */
int fake_aa_callback(int16_t *pcm, int32_t frames);
/* Calls the current stream's error callback (on the calling thread). Returns false with no stream. */
bool fake_aa_error(aaudio_result_t error);
int fake_aa_streams_open(void);           /* streams opened and not closed */
int32_t fake_aa_buffer(void);             /* buffer size of the current stream, or 0 */
bool fake_aa_started(void);               /* the current stream is started */

#endif
