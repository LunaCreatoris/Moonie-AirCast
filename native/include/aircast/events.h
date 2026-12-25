/*
 * Moonie AirCast: events the native engine sends to the platform layer.
 *
 * This header is a frozen contract. The Kotlin side mirrors every value below (a test checks that both lists
 * match). A new event type is appended with the next number.
 *
 * Events are delivered through ac_event_sink.emit (see aircast.h) from a single dispatcher thread, in order.
 * The queue feeding that thread is bounded: on overflow an event is dropped and counted, except that slots are
 * reserved so that AC_EV_PIN_SHOWN and AC_EV_VIDEO_STOPPED are never lost.
 */
#ifndef AIRCAST_EVENTS_H
#define AIRCAST_EVENTS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Version of the ac_event layout; carried in every event. */
#define AC_EVENT_VERSION 1

/* Size of each text field, terminating NUL included. Text is UTF-8 and is cut on a character boundary. */
#define AC_EVENT_TEXT_MAX 128

/* Session value of an event that belongs to no client session. */
#define AC_SESSION_NONE (-1)

/*
 * Event types. For each one, the meaning of i0, i1, s0 and s1 is given; unused fields are zero or empty.
 */
typedef enum ac_event_type {
    /* The engine is listening. i0: HTTP port in use. */
    AC_EV_STARTED = 1,
    /* An mDNS service was published. s0: service type (for example "_airplay._tcp"), s1: instance name. */
    AC_EV_MDNS_REGISTERED = 2,
    /* An mDNS service could not be published. i0: error code (AC_ERR_*), s0: service type. */
    AC_EV_MDNS_FAILED = 3,
    /* A client opened a connection. s0: client name, s1: client model. */
    AC_EV_CLIENT_CONNECTED = 4,
    /* Access mode ASK: a client waits for a decision (ac_decide). i0: request id, i1: timeout in ms,
     * s0: client name, s1: device id. */
    AC_EV_ADMIT_REQUEST = 5,
    /* A PIN must be shown on screen. i0: the 4-digit PIN, i1: wrong tries so far, s0: client name. */
    AC_EV_PIN_SHOWN = 6,
    /* The PIN is no longer needed (paired, cancelled or expired). */
    AC_EV_PIN_CLEARED = 7,
    /* A client was paired and stored. s0: client name, s1: device id. */
    AC_EV_CLIENT_PAIRED = 8,
    /* A client was refused. i0: reason (ac_reject_reason), i1: for AC_REJECT_WRONG_PIN, 1 when pairing is now
     * braked (no code is shown until the brake ends), 0 for one wrong code (the next request shows a new code);
     * 0 for every other reason. s0: client name, s1: device id. */
    AC_EV_CLIENT_REJECTED = 9,
    /* The video decoder was configured. i0: codec (ac_codec), i1: width << 16 | height. */
    AC_EV_VIDEO_CONFIGURED = 10,
    /* The first frame was shown. */
    AC_EV_VIDEO_STARTED = 11,
    /* Video stopped and the screen was cleared. i0: reason (ac_stop_reason). */
    AC_EV_VIDEO_STOPPED = 12,
    /* A client connection closed. */
    AC_EV_CONN_CLOSED = 13,
    /* An error the platform should show or log. i0: error code (AC_ERR_*), s0: short English message. */
    AC_EV_ERROR = 14,
    /* The track changed. i0: generation (read the full text with ac_audio_metadata), s0: title, s1: artist
     * (previews, cut to AC_EVENT_TEXT_MAX). */
    AC_EV_AUDIO_METADATA = 15,
    /* The cover image changed. i0: size in bytes (0: no image any more), i1: generation (read the image with
     * ac_cover_art). */
    AC_EV_COVER_ART = 16,
    /* Audio started. i0: codec (ac_audio_codec), i1: 1 when it plays beside mirroring, 0 when audio only. */
    AC_EV_AUDIO_STARTED = 17,
    /* Audio stopped and its output was released. i0: reason (ac_stop_reason). */
    AC_EV_AUDIO_STOPPED = 18,
    /* Audio-only playback position. i0: position in ms, i1: track duration in ms (0 when unknown). */
    AC_EV_AUDIO_PROGRESS = 19,
    /* Audio-only playback paused or resumed. i0: 1 paused, 0 resumed. */
    AC_EV_AUDIO_PAUSED = 20
} ac_event_type;

/* Why a client was refused (AC_EV_CLIENT_REJECTED.i0). */
typedef enum ac_reject_reason {
    AC_REJECT_WRONG_PIN = 1,
    AC_REJECT_BLOCKED = 2,
    AC_REJECT_DENIED = 3,
    AC_REJECT_TIMEOUT = 4,
    AC_REJECT_BUSY = 5,
    AC_REJECT_EXPIRED = 6
} ac_reject_reason;

/* Why video stopped (AC_EV_VIDEO_STOPPED.i0 and ac_video_sink.stop_and_clear). */
typedef enum ac_stop_reason {
    AC_STOP_VIDEO_RESET = 1,
    AC_STOP_CONN_DESTROY = 2,
    AC_STOP_CONN_RESET = 3,
    AC_STOP_MIRROR_STOPPED = 4,
    AC_STOP_WATCHDOG = 5,
    AC_STOP_LOCAL_DISCONNECT = 6,
    AC_STOP_TAKEOVER = 7,
    AC_STOP_ENGINE_STOPPED = 8,
    /* Also used by AC_EV_AUDIO_STOPPED.i0. */
    AC_STOP_AUDIO_DECODER = 9 /* the audio decoder or output failed */
} ac_stop_reason;

/* One event. Plain data, copied by value: the sink must not keep a pointer to it after emit returns. */
typedef struct ac_event {
    uint16_t type;    /* ac_event_type */
    uint16_t version; /* AC_EVENT_VERSION */
    int32_t session;  /* client session, or AC_SESSION_NONE */
    int32_t i0;
    int32_t i1;
    char s0[AC_EVENT_TEXT_MAX];
    char s1[AC_EVENT_TEXT_MAX];
} ac_event;

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_EVENTS_H */
