/*
 * Moonie AirCast native core: internal interfaces.
 *
 * Not part of the frozen API (native/include/aircast). Used by the core's own files, the UxPlay backend, the
 * dns_sd shim and the tests. Everything here may change without notice to the platform layer.
 */
#ifndef AIRCAST_CORE_INTERNAL_H
#define AIRCAST_CORE_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aircast/aircast.h"
#include "ac_media_clock.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Time and randomness (injected so that tests run on a virtual clock and fixed seeds) ---------------- */

typedef struct ac_clock {
    void *ctx;
    int64_t (*mono_ms)(void *ctx); /* monotonic milliseconds, for timeouts */
    int64_t (*wall_s)(void *ctx);  /* seconds since the Unix epoch, for pairing dates */
} ac_clock;

typedef struct ac_rng {
    void *ctx;
    uint32_t (*next)(void *ctx); /* uniform 32-bit values */
} ac_rng;

const ac_clock *ac_clock_system(void);
const ac_rng *ac_rng_system(void);

/* Uniform value in [0, bound) without modulo bias. bound > 0. */
uint32_t ac_rng_below(const ac_rng *rng, uint32_t bound);

/* ---- Text --------------------------------------------------------------------------------------------- */

/* Copies src (NULL = empty) into dst of cap bytes, NUL-terminated, cut on a UTF-8 character boundary. */
void ac_text_copy(char *dst, size_t cap, const char *src);

/* ---- The AirPlay protocol backend (UxPlay lib/ in the product, a fake in the tests) --------------------- */

/*
 * What the engine asks the backend to start with. pin_code: access mode PIN when >= 0 (the code drawn, 0..9999),
 * -1 for none. In PIN mode the backend starts with no code: the engine gives it one only while it is on screen.
 */
typedef struct ac_backend_params {
    const ac_config *config;
    int32_t pin_code;
} ac_backend_params;

typedef struct ac_backend {
    void *ctx;
    /* Listens, publishes the services (through ac_core_mdns_port) and returns the HTTP port in use. */
    int (*start)(void *ctx, ac_engine *engine, const ac_backend_params *params, void **handle, uint16_t *http_port);
    /* Disconnects everyone, unpublishes and frees the handle. May call the engine's hooks while it runs. */
    void (*stop)(void *ctx, void *handle);
    /* The PIN the next pairing must use (0..9999), or AC_BACKEND_NO_PIN: no pairing until a new code. Safe to
     * call from inside a backend callback. */
    void (*set_pin)(void *ctx, void *handle, uint16_t code);
    /* Drops every client connection; the server keeps listening. Never called from a backend callback. */
    void (*disconnect)(void *ctx, void *handle);
    /* Publishes the services again under a new name. */
    int (*republish)(void *ctx, void *handle, const char *name);
} ac_backend;

/* ac_backend.set_pin: take the code away (pair-setup-pin is refused until the next code). */
#define AC_BACKEND_NO_PIN 0xFFFFu

/* The backend built into this library: UxPlay's lib/ (ac_backend_uxplay.c). */
const ac_backend *ac_backend_default(void);

/* ---- Engine options (tests) --------------------------------------------------------------------------- */

typedef struct ac_engine_options {
    const ac_backend *backend; /* NULL: ac_backend_default() */
    const ac_clock *clock;     /* NULL: system clock */
    const ac_rng *rng;         /* NULL: system randomness */
    bool no_ticker;            /* do not start the housekeeping thread: the caller runs ac_engine_tick */
    uint32_t queue_capacity;   /* 0: AC_QUEUE_CAPACITY */
    uint32_t ask_timeout_ms;   /* 0: AC_ASK_TIMEOUT_MS (real time: the wait for ac_decide) */
    int32_t last_session;      /* <= 0: the first client session is 1; tests start near INT32_MAX */
    const ac_ns_clock *ns_clock; /* NULL: ac_ns_clock_system() (the media clock and the audio pipeline) */
} ac_engine_options;

#define AC_QUEUE_CAPACITY 256u
#define AC_QUEUE_RESERVED 16u
#define AC_ASK_TIMEOUT_MS 30000u
#define AC_TICK_MS 200

ac_engine *ac_create_ex(const ac_config *config, const ac_ports *ports, const ac_engine_options *options);

/* Housekeeping: no-frame watchdog, PIN expiry, deferred disconnects. The ticker thread runs it every AC_TICK_MS. */
void ac_engine_tick(ac_engine *engine);

/* Waits until every queued event has been delivered to the sink. */
void ac_engine_flush_events(ac_engine *engine);

/* Events dropped (or merged) because the queue was full. */
uint64_t ac_engine_dropped_events(ac_engine *engine);

/* Stored values: mute and A/V offset. */
bool ac_engine_muted(ac_engine *engine);
int32_t ac_engine_av_offset_ms(ac_engine *engine);

/* ---- Sized ports ---------------------------------------------------------------------------------------- */

/* True when the struct at ptr (with a uint32_t size first) is large enough to hold member. */
#define AC_COVERS(ptr, type, member) \
    ((ptr) != NULL && (size_t)(ptr)->size >= offsetof(type, member) + sizeof(((type *)0)->member))

/*
 * Copies a port of src_size bytes into dst (dst_size bytes, the engine's own copy): what src_size does not cover
 * is zeroed (a NULL src gives an all-NULL port). dst->size becomes dst_size.
 */
void ac_port_copy(void *dst, size_t dst_size, const void *src, uint32_t src_size);

/* The optional port members the engine may call, for ac_engine_has. */
typedef enum ac_optional {
    AC_OPT_VIDEO_SUBMIT_TIMED = 0,
    AC_OPT_AUDIO_DECODER = 1, /* a complete ac_audio_decoder */
    AC_OPT_PCM = 2,           /* a complete ac_pcm_output */
    AC_OPT_PCM_STATS = 3
} ac_optional;

/* Whether the engine's ports offer this member: given and not NULL. */
bool ac_engine_has(ac_engine *engine, ac_optional which);

/* ---- Hooks called by the backend (from any of its threads) -------------------------------------------- */

void ac_core_conn_init(ac_engine *engine);
void ac_core_conn_destroy(ac_engine *engine);
void ac_core_conn_reset(ac_engine *engine, int reason);
void ac_core_conn_feedback(ac_engine *engine); /* the client's periodic POST /feedback: the session is alive */
/*
 * The ways UxPlay resets video (reset_type_t), mapped one by one, so a new type is never handled by accident:
 *   NOHOLD        another client takes over: everything clears (TAKEOVER)
 *   RTP_SHUTDOWN  the mirror stream ended: video and audio clear (VIDEO_RESET); so does RTP_TO_HLS_TEARDOWN, the
 *                 mirror ending for a video the client would send (this receiver takes none)
 *   NONE          ON_VIDEO_PLAY, HLS_EOS and HLS_SHUTDOWN: those belong to the videos a client sends, which lib/
 *                 ignores here (raop_set_plist "hls" 0), so they touch nothing
 * Mirroring and audio-only streams end through their own callbacks.
 */
typedef enum ac_reset_kind {
    AC_RESET_NONE = 0,
    AC_RESET_NOHOLD = 1,
    AC_RESET_RTP_SHUTDOWN = 2
} ac_reset_kind;
void ac_core_reset(ac_engine *engine, ac_reset_kind kind);
void ac_core_mirror_running(ac_engine *engine, bool running);
int ac_core_video_codec(ac_engine *engine, int32_t codec);
void ac_core_video_size(ac_engine *engine, uint32_t width, uint32_t height);
void ac_core_video_frame(ac_engine *engine, const uint8_t *annexb, size_t len, int64_t pts_ns);
/*
 * A frame with the sender's timing (see ac_media_clock.h): remote_ns the sender's clock, local_ns its local
 * conversion (0 unknown). While the media clock runs (an audio session is open) and the sink offers
 * submit_timed, the frame carries the present time of the shared clock; otherwise it goes through submit's timing.
 */
void ac_core_video_frame_timed(ac_engine *engine, const uint8_t *annexb, size_t len, int64_t pts_ns,
                               int64_t remote_ns, int64_t local_ns);
void ac_core_video_pause(ac_engine *engine);
void ac_core_video_resume(ac_engine *engine);
void ac_core_video_flush(ac_engine *engine);
void ac_core_display_pin(ac_engine *engine);
void ac_core_pin_entry_failed(ac_engine *engine); /* the lib checked a pair-setup-pin proof: a wrong code */
/*
 * A client asks for a session (SETUP). pubkey_b64: the key the backend saw the client prove on this very
 * connection (pair-verify signature checked), NULL when none. proved: that key is a paired one (the key a PIN
 * pairing on this connection delivered, or a stored key). The device id, model and name are only what the client
 * claims: a paired client is the one whose proved key is stored with the device id it claims. Returns whether the
 * client is admitted.
 */
bool ac_core_client_request(ac_engine *engine, const char *device_id, const char *model, const char *name,
                            const char *pubkey_b64, bool proved);
void ac_core_register_client(ac_engine *engine, const char *device_id, const char *pubkey_b64, const char *name);
bool ac_core_check_register(ac_engine *engine, const char *pubkey_b64);
/*
 * ---- Audio hooks, called by the backend. The protocol calls audio_packet, audio_flush, the volume, the
 * metadata, the cover and the progress from its audio thread; audio_format from a connection thread (SETUP).
 *
 * The audio session opens on the first packet of a stream whose format is known: the decoder (ALAC in the core,
 * AAC through ac_ports.audio_decoder), the pipeline, the PCM output and the media clock. Every way the session
 * ends (resets, losses, the audio watchdog, a failing decoder, the engine stopping) goes through one clear that
 * emits AC_EV_AUDIO_STOPPED exactly once per session.
 */
#define AC_AUDIO_RATE 44100u
#define AC_AUDIO_CHANNELS 2u
#define AC_AUDIO_DECODER_MAX_ERRORS 50u /* consecutive packets the decoder fails before the session stops */
/* Consecutive packets that time out with no PCM out (a wedged decoder) before the session stops: ten times the
 * failure bound, some 5 s of AAC-ELD, so a decoder only busy for a while is not stopped. */
#define AC_AUDIO_DECODER_MAX_TIMEOUTS (10u * AC_AUDIO_DECODER_MAX_ERRORS)
#define AC_AUDIO_PAUSE_MS 500           /* audio only: a flush with no packet after it this long is a pause */
#define AC_AUDIO_PROGRESS_MS 1000       /* audio only: AC_EV_AUDIO_PROGRESS while playing, at most this often */

/* The client set up an audio stream. codec: ac_audio_codec, 0 when the lib's type is unknown. mirroring: the
 * stream plays beside the screen (usingScreen). A different format than the open session's ends that session. */
void ac_core_audio_format(ac_engine *engine, int32_t codec, bool mirroring);
/* One compressed audio unit. codec: the unit's own type (used when no format was given). */
void ac_core_audio_packet(ac_engine *engine, int32_t codec, const uint8_t *data, size_t len, int64_t remote_ns,
                          int64_t local_ns);
/* The sender flushed (pause, skip, seek): queued audio is forgotten. */
void ac_core_audio_flush(ac_engine *engine);
/* The sender's volume, AirPlay dB (-30..0, -144 mute); anything else is ignored. */
void ac_core_audio_volume(ac_engine *engine, float airplay_db);
/* The volume the receiver reports to the client: the last AirPlay level set during this run (0.0 at first). */
double ac_core_audio_client_volume(ac_engine *engine);
/* DMAP track metadata, a cover image (len 0: none), the track progress (RTP frames). */
void ac_core_audio_metadata(ac_engine *engine, const uint8_t *dmap, size_t len);
void ac_core_audio_cover(ac_engine *engine, const uint8_t *image, size_t len);
void ac_core_audio_progress(ac_engine *engine, uint32_t start, uint32_t current, uint32_t end);
/* The client tore the audio stream down (TEARDOWN of the audio stream): AC_STOP_MIRROR_STOPPED. */
void ac_core_audio_stop(ac_engine *engine);

/* The pull side of aircast.h's audio functions (ac_media_api.c checks the arguments first). */
int32_t ac_core_audio_copy_metadata(ac_engine *engine, char *title, char *artist, char *album, size_t cap);
int32_t ac_core_audio_copy_cover(ac_engine *engine, uint8_t *out, size_t cap, size_t *len);
int ac_core_audio_stats(ac_engine *engine, ac_audio_stats *out);

/* Hands one backend log line (level: ac_log_level) to the process-wide log handler, if one is set. */
void ac_core_log(ac_engine *engine, int level, const char *message);
int64_t ac_core_mono_ms(ac_engine *engine);

/* ---- Log handler (process-wide) ------------------------------------------------------------------ */

/*
 * Receives the backend's log lines (UxPlay's logger, already filtered by ac_config.log_level). Called from any
 * backend thread; it must be thread-safe and return quickly. NULL (the default) drops every line. The platform
 * layer sets it once (the JNI bridge sends the lines to logcat).
 */
typedef void (*ac_core_log_handler)(int32_t level, const char *message);
void ac_core_set_log_handler(ac_core_log_handler handler);

/* ---- mDNS, for the backend ------------------------------------------------------------------------- */

/*
 * The engine's own ac_mdns_port, to bind to the dns_sd shim (ac_dns_sd_bind). It wraps the platform's port and
 * remembers each token's service type and name, so that ac_mdns_result becomes AC_EV_MDNS_REGISTERED or
 * AC_EV_MDNS_FAILED. Valid until ac_destroy.
 */
const ac_mdns_port *ac_core_mdns_port(ac_engine *engine);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_CORE_INTERNAL_H */
