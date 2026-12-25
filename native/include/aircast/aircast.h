/*
 * Moonie AirCast: the native engine API.
 *
 * This header is a frozen contract between the native core (native/src/core), the UxPlay adapter, the Android
 * adapters (native/src/android) and the JNI bridge. The engine never calls a platform API directly: everything
 * it needs from the platform goes through a port, a struct of function pointers given to ac_create.
 *
 * Every port struct starts with `uint32_t size` (set it to sizeof the struct, so the struct can grow) and
 * `void *ctx` (passed back as the first argument of every function of the port).
 *
 * Functions returning int return AC_OK (0) on success and a negative AC_ERR_* code on failure.
 * Unless stated otherwise, the engine copies every string and buffer it is given before the call returns.
 */
#ifndef AIRCAST_AIRCAST_H
#define AIRCAST_AIRCAST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aircast/events.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Version of the ac_config layout (ac_config.version). */
#define AC_CONFIG_VERSION 1

/* Error codes. */
#define AC_OK 0
#define AC_ERR_INVALID (-1)     /* bad argument or configuration */
#define AC_ERR_STATE (-2)       /* not allowed in the current engine state */
#define AC_ERR_NOMEM (-3)       /* out of memory */
#define AC_ERR_IO (-4)          /* file or storage error */
#define AC_ERR_NETWORK (-5)     /* socket or mDNS error */
#define AC_ERR_UNSUPPORTED (-6) /* not available in this build */
#define AC_ERR_NOT_FOUND (-7)   /* unknown session, device or request */
#define AC_ERR_TIMEOUT (-8)     /* a wait ran out */

/* Who may connect. */
typedef enum ac_access_mode {
    AC_ACCESS_PIN = 0,  /* unknown clients pair with a PIN shown on screen */
    AC_ACCESS_ASK = 1,  /* unknown clients wait for a yes or no on screen (ac_policy) */
    AC_ACCESS_OPEN = 2  /* anyone on the network may connect */
} ac_access_mode;

/* Video codecs. */
typedef enum ac_codec {
    AC_CODEC_H264 = 1,
    AC_CODEC_H265 = 2
} ac_codec;

/* Audio codecs (AC_EV_AUDIO_STARTED.i0, ac_audio_decoder.open). */
typedef enum ac_audio_codec {
    AC_AUDIO_ALAC = 1,    /* Apple Lossless, decoded in the core */
    AC_AUDIO_AAC_LC = 2,  /* AAC-LC, decoded by the platform (ac_audio_decoder) */
    AC_AUDIO_AAC_ELD = 3  /* AAC-ELD, decoded by the platform (ac_audio_decoder) */
} ac_audio_codec;

/* Log levels, from the quietest. */
typedef enum ac_log_level {
    AC_LOG_ERROR = 0,
    AC_LOG_WARN = 1,
    AC_LOG_INFO = 2,
    AC_LOG_DEBUG = 3
} ac_log_level;

/*
 * Network ports (ac_config.ports). The order matches UxPlay's own tcp[3] and udp[3] arrays; the value given is
 * the legacy fixed port used by default. A port set to 0 is chosen by the system.
 */
typedef enum ac_port_index {
    AC_PORT_TCP_0 = 0, /* default 7100 */
    AC_PORT_TCP_1 = 1, /* default 7000 (HTTP, published over mDNS) */
    AC_PORT_TCP_2 = 2, /* default 7001 */
    AC_PORT_UDP_0 = 3, /* default 7011 */
    AC_PORT_UDP_1 = 4, /* default 6001 */
    AC_PORT_UDP_2 = 5, /* default 6000 */
    AC_PORT_COUNT = 6
} ac_port_index;

/* Capability bits returned by ac_capabilities. Same order as the Kotlin Capability enum. */
#define AC_CAP_ASK (1u << 0)
#define AC_CAP_TAKEOVER (1u << 1)
#define AC_CAP_DISCONNECT (1u << 2)
#define AC_CAP_AUDIO (1u << 3)
#define AC_CAP_AV_SYNC (1u << 4)
#define AC_CAP_MUTE (1u << 5)
#define AC_CAP_COVER_ART (1u << 6)
#define AC_CAP_NERD_VIDEO (1u << 7)
#define AC_CAP_NERD_AUDIO (1u << 8)
#define AC_CAP_SHOW_ON_CONNECT (1u << 9)

/* Text sizes, terminating NUL included. */
#define AC_DEVICE_ID_MAX 64
#define AC_PUBKEY_B64_MAX 64
#define AC_NAME_MAX 128

/* Engine configuration. Strings are UTF-8 and copied by ac_create and ac_reconfigure. */
typedef struct ac_config {
    uint32_t version;          /* AC_CONFIG_VERSION */
    const char *name;          /* name shown to clients */
    const char *device_id;     /* "aa:bb:cc:dd:ee:ff", a locally administered MAC kept by the platform */
    int32_t access_mode;       /* ac_access_mode */
    const char *keyfile_path;  /* where the receiver's own key pair is kept */
    const char *store_path;    /* the paired client store file (used when ac_ports.store is NULL) */
    uint32_t max_w;            /* largest video size offered to clients */
    uint32_t max_h;
    uint32_t max_fps;          /* 60 or 30 */
    bool h265;                 /* offer H.265 as well as H.264 */
    uint32_t reset_timeout_s;  /* watchdog: clear the screen after this many seconds with neither a frame nor
                                  client feedback (15) */
    uint32_t pair_expiry_days; /* a pairing expires after this many days without use (30), counted from the
                                  last use; 0 = never */
    int32_t av_offset_ms;      /* audio to video offset, -500..500 */
    bool takeover;             /* a new client may replace the current one (UxPlay nohold) */
    uint16_t ports[AC_PORT_COUNT]; /* see ac_port_index; 0 = dynamic */
    int32_t log_level;         /* ac_log_level */
} ac_config;

/* ---- Ports ---------------------------------------------------------------------------------------------- */

/* Receives every event, from the engine's single dispatcher thread. */
typedef struct ac_event_sink {
    uint32_t size;
    void *ctx;
    void (*emit)(void *ctx, const ac_event *event);
} ac_event_sink;

/*
 * Publishes the receiver over mDNS (the platform's advertiser). register_service returns at once; the platform
 * reports the outcome later with ac_mdns_result, passing back the same token.
 * txt holds the TXT record in DNS wire format (length-prefixed entries), len bytes long.
 */
typedef struct ac_mdns_port {
    uint32_t size;
    void *ctx;
    int (*register_service)(void *ctx, uint32_t token, const char *name, const char *regtype, uint16_t port,
                            const uint8_t *txt, size_t len);
    void (*unregister)(void *ctx, uint32_t token);
} ac_mdns_port;

/* Video statistics, for the nerd strip. */
typedef struct ac_video_stats {
    uint32_t size;
    int32_t codec;              /* ac_codec, 0 when not configured */
    uint32_t width;
    uint32_t height;
    uint64_t frames_in;         /* access units submitted */
    uint64_t frames_out;        /* frames rendered */
    uint64_t frames_dropped;    /* dropped on input timeout or late output */
    uint32_t fps_x100;          /* rendered frames per second, times 100 */
    uint32_t bitrate_kbps;
    uint32_t decode_latency_us; /* submit to render, averaged */
} ac_video_stats;

/*
 * One compressed unit with its presentation time, for ac_video_sink.submit_timed.
 * present_ns is the CLOCK_MONOTONIC time, in ns, at which the unit must be seen or heard; 0 means "not known":
 * the sink then shows the unit as soon as it is decoded (as submit does). pts_ns is the stream's own time.
 * A compressed unit is never dropped; a late frame is still shown, and counted.
 */
#define AC_UNIT_DISCONTINUITY (1u << 0) /* the stream restarts here: forget the previous timing */
#define AC_UNIT_KEYFRAME (1u << 1)      /* the unit can be decoded on its own */

typedef struct ac_media_unit {
    uint32_t size; /* sizeof(ac_media_unit) */
    const uint8_t *data;
    size_t len;
    int64_t pts_ns;
    int64_t present_ns;
    uint32_t flags; /* AC_UNIT_* */
} ac_media_unit;

/*
 * Shows the video. submit takes one Annex B access unit and its presentation time; it may drop the unit when the
 * decoder is not ready in time. stop_and_clear releases the decoder and leaves the screen black.
 */
typedef struct ac_video_sink {
    uint32_t size;
    void *ctx;
    int (*configure)(void *ctx, int32_t codec, uint32_t width, uint32_t height);
    int (*submit)(void *ctx, const uint8_t *annexb, size_t len, int64_t pts_ns);
    void (*flush)(void *ctx);
    void (*stop_and_clear)(void *ctx, int32_t reason);
    void (*stats)(void *ctx, ac_video_stats *out);
    /* May be NULL (the engine then uses submit). See ac_media_unit above. */
    int (*submit_timed)(void *ctx, const ac_media_unit *unit);
} ac_video_sink;

/* Audio statistics, read with ac_audio_stats_get. */
typedef struct ac_audio_stats {
    uint32_t size;
    int32_t codec;
    uint32_t sample_rate;
    uint32_t channels;
    uint64_t packets_in;
    uint64_t packets_dropped;
    int32_t av_offset_ms;
    int32_t sync_error_us;  /* measured audio clock error against the sender's clock, signed */
    uint32_t latency_us;    /* output latency: from the core to the speaker */
    uint64_t underruns;     /* times the output ran dry */
    uint64_t corrections;   /* drift corrections (dropped or inserted blocks, hard resyncs) */
    int32_t volume_db_x100; /* the gain applied, in dB times 100 (0 is full volume) */
    bool muted;
} ac_audio_stats;

/*
 * Optional synchronous hook for access mode ASK, called before the user is asked (request_id 0, timeout_ms 0).
 * Returning true admits the client at once; false lets the engine ask the user (AC_EV_ADMIT_REQUEST). It must
 * not block. May be NULL.
 */
typedef struct ac_policy {
    uint32_t size;
    void *ctx;
    bool (*admit)(void *ctx, uint32_t request_id, const char *device_id, const char *name, const char *model,
                  uint32_t timeout_ms);
} ac_policy;

/* One paired client. Times are seconds since the Unix epoch; expires_at 0 means never. */
typedef struct ac_paired_device {
    uint32_t size;
    char device_id[AC_DEVICE_ID_MAX];
    char pubkey_b64[AC_PUBKEY_B64_MAX];
    char name[AC_NAME_MAX];
    int64_t paired_at;
    int64_t expires_at;
    bool blocked;
} ac_paired_device;

/*
 * The paired client store. check returns AC_OK when device_id is paired with that key, not blocked and not
 * expired at now_s; AC_ERR_NOT_FOUND otherwise. list fills at most capacity entries and sets *count to the total.
 */
typedef struct ac_store {
    uint32_t size;
    void *ctx;
    int (*check)(void *ctx, const char *device_id, const char *pubkey_b64, int64_t now_s);
    int (*add)(void *ctx, const ac_paired_device *device);
    int (*touch)(void *ctx, const char *device_id, int64_t now_s);
    int (*list)(void *ctx, ac_paired_device *out, size_t capacity, size_t *count);
    int (*remove)(void *ctx, const char *device_id);
    int (*set_blocked)(void *ctx, const char *device_id, bool blocked);
} ac_store;

/* ---- Audio ports ------------------------------------------------------------------------------------- */

/*
 * Decodes compressed audio the core cannot decode itself (AAC-LC, AAC-ELD). Called from the protocol's audio
 * thread. open: codec is an ac_audio_codec, asc the AudioSpecificConfig (asc_len bytes). decode: one access
 * unit in, at most cap frames of interleaved 16-bit PCM out (a frame holds one sample per channel); *frames
 * gets the number of frames written. flush forgets the decoder's state; close releases it.
 */
typedef struct ac_audio_decoder {
    uint32_t size;
    void *ctx;
    int (*open)(void *ctx, int32_t codec, const uint8_t *asc, size_t asc_len, uint32_t sample_rate,
                uint32_t channels);
    int (*decode)(void *ctx, const uint8_t *in, size_t len, int16_t *pcm, size_t cap, size_t *frames);
    void (*flush)(void *ctx);
    void (*close)(void *ctx);
} ac_audio_decoder;

/* Figures of the PCM output (ac_pcm_output.stats). */
typedef struct ac_pcm_stats {
    uint32_t size;          /* sizeof(ac_pcm_stats), set by the caller */
    int64_t frame_position; /* a frame index heard at time_ns, or -1 when the output has no timestamp */
    int64_t time_ns;        /* CLOCK_MONOTONIC time of frame_position */
    uint64_t frames_written; /* frames pulled since start */
    uint32_t buffer_frames;  /* frames held in the output's buffer (the fallback latency) */
    uint32_t burst_frames;   /* frames the output pulls at a time */
    uint64_t underruns;      /* times the output ran dry, as the platform counts them */
} ac_pcm_stats;

/*
 * Called by the PCM output on its own real-time thread to fill pcm with exactly frames frames of interleaved
 * 16-bit PCM (silence when there is nothing to play). first_ns is the CLOCK_MONOTONIC time at which the first
 * frame will be heard, or 0 when the output cannot tell. Returns the number of frames of real audio (the rest is
 * silence). Never blocks.
 */
typedef uint32_t (*ac_pcm_pull_fn)(void *pull_ctx, int16_t *pcm, uint32_t frames, int64_t first_ns);

/*
 * Plays PCM, pull model: once started, the output calls pull from its own thread whenever it needs audio. pull
 * must never block. open does not start playback; stop pauses the pulls; close releases the output. stats may be
 * NULL.
 */
typedef struct ac_pcm_output {
    uint32_t size;
    void *ctx;
    int (*open)(void *ctx, uint32_t sample_rate, uint32_t channels, ac_pcm_pull_fn pull, void *pull_ctx);
    int (*start)(void *ctx);
    void (*stop)(void *ctx);
    void (*close)(void *ctx);
    void (*stats)(void *ctx, ac_pcm_stats *out);
} ac_pcm_output;

/*
 * The ports given to ac_create. The engine keeps these pointers until ac_destroy: they must stay valid until then.
 * events, mdns and video are required. policy, store, audio_decoder and pcm may be NULL: no synchronous hook (ASK
 * always asks the user), the built-in file store at ac_config.store_path, no AAC decoding, no audio output.
 */
typedef struct ac_ports {
    uint32_t size;
    const ac_event_sink *events;
    const ac_mdns_port *mdns;
    const ac_video_sink *video;
    const ac_policy *policy;
    const ac_store *store;
    const ac_audio_decoder *audio_decoder;
    const ac_pcm_output *pcm;
} ac_ports;

/* ---- Engine --------------------------------------------------------------------------------------------- */

typedef struct ac_engine ac_engine;

/* Creates an engine. Returns NULL when the configuration or the ports are invalid or memory runs out. */
ac_engine *ac_create(const ac_config *config, const ac_ports *ports);

/* Starts listening and publishes the receiver. AC_OK or a negative AC_ERR_* code. */
int ac_start(ac_engine *engine);

/* Disconnects every client, clears the screen and stops listening. The engine may be started again. */
void ac_stop(ac_engine *engine);

/* Stops the engine if needed and frees it. NULL is accepted. */
void ac_destroy(ac_engine *engine);

/* "aircast <version>; UxPlay <tag>; OpenSSL <version>; libplist <version>; <ABI>". Static storage. */
const char *ac_version_string(void);

/* Capabilities of this build (AC_CAP_* bits). */
uint32_t ac_capabilities(void);

/* Reports the outcome of ac_mdns_port.register_service for token. */
void ac_mdns_result(ac_engine *engine, uint32_t token, bool ok);

/*
 * Answers an AC_EV_ADMIT_REQUEST. The engine blocks the client's connection thread until this answer or the
 * request's timeout (AC_EV_ADMIT_REQUEST.i1, a refusal); ac_stop refuses every waiting request.
 * AC_ERR_NOT_FOUND when the request is unknown, already answered or timed out.
 */
int ac_decide(ac_engine *engine, uint32_t request_id, bool admit);

/* Disconnects a client session (AC_SESSION_NONE: every session). */
int ac_disconnect(ac_engine *engine, int32_t session);

/* Mutes or unmutes the current session. Never persisted. */
int ac_set_muted(ac_engine *engine, bool muted);

/* Sets the audio to video offset, -500..500 ms. */
int ac_set_av_offset_ms(ac_engine *engine, int32_t offset_ms);

/*
 * Applies a new configuration. A new name republishes the mDNS services; a new size, frame rate or codec choice
 * restarts the engine; other fields apply at once.
 */
int ac_reconfigure(ac_engine *engine, const ac_config *config);

/* Lists the paired clients: fills at most capacity entries and sets *count to the total. */
int ac_store_list(ac_engine *engine, ac_paired_device *out, size_t capacity, size_t *count);

/* Forgets a paired client. */
int ac_store_remove(ac_engine *engine, const char *device_id);

/* Blocks or unblocks a paired client. A blocked client is refused without a PIN. */
int ac_store_set_blocked(ac_engine *engine, const char *device_id, bool blocked);

/* ---- Audio ---------------------------------------------------------------------------------------------- */

/*
 * Copies the current track's text (UTF-8, cut on a character boundary) into title, artist and album, each of cap
 * bytes (any may be NULL). Returns the metadata generation (>= 0, as in AC_EV_AUDIO_METADATA.i0) or AC_ERR_*.
 */
int32_t ac_audio_metadata(ac_engine *engine, char *title, char *artist, char *album, size_t cap);

/* Largest cover image the engine keeps, in bytes; a bigger one is ignored. */
#define AC_COVER_ART_MAX (4u * 1024u * 1024u)

/*
 * Copies the current cover image (as the client sent it, JPEG or PNG) into out. *len gets its size in every case.
 * Returns its generation (>= 0, as in AC_EV_COVER_ART.i1); AC_ERR_INVALID when cap is too small (nothing copied);
 * AC_ERR_NOT_FOUND when there is no image.
 */
int32_t ac_cover_art(ac_engine *engine, uint8_t *out, size_t cap, size_t *len);

/*
 * Fills the audio figures. Set out->size to sizeof(ac_audio_stats) first (a smaller size: AC_ERR_INVALID).
 * AC_ERR_NOT_FOUND when no audio plays. (Named _get: ac_audio_stats is the struct.)
 */
int ac_audio_stats_get(ac_engine *engine, ac_audio_stats *out);

/* ---- PIN ------------------------------------------------------------------------------------------------- */

/*
 * The user refused the code on screen (Cancel). The code stops pairing at once: the receiver drops it (a new code
 * is drawn for the next request) and emits AC_EV_PIN_CLEARED once. Not a wrong entry (no brake). Connections and a
 * running stream are left alone. AC_OK, also when no code is shown or the engine is stopped (nothing to clear).
 * ac_disconnect(AC_SESSION_NONE) clears a code on screen the same way.
 */
int ac_pin_cancel(ac_engine *engine);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_AIRCAST_H */
