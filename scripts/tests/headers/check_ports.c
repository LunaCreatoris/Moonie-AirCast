/* Compile-time checks of the frozen native contract (native/include/aircast). */
#include <stdalign.h>
#include <stddef.h>
#include <stdio.h>

#include "aircast/aircast.h"

/* Every port starts with uint32_t size, then void *ctx right after it (with the platform's padding). */
#define CTX_OFFSET ((sizeof(uint32_t) + alignof(void *) - 1) / alignof(void *) * alignof(void *))
#define CHECK_PORT(type)                                                                              \
    _Static_assert(offsetof(type, size) == 0, #type " must start with size");                        \
    _Static_assert(offsetof(type, ctx) == CTX_OFFSET, #type " must have ctx right after size");       \
    _Static_assert(sizeof(((type *)0)->size) == sizeof(uint32_t), #type ".size must be uint32_t")

CHECK_PORT(ac_event_sink);
CHECK_PORT(ac_mdns_port);
CHECK_PORT(ac_video_sink);
CHECK_PORT(ac_policy);
CHECK_PORT(ac_store);
CHECK_PORT(ac_audio_decoder);
CHECK_PORT(ac_pcm_output);

/* Plain data structs that grow start with uint32_t size too. */
#define CHECK_SIZED(type)                                                                             \
    _Static_assert(offsetof(type, size) == 0, #type " must start with size");                        \
    _Static_assert(sizeof(((type *)0)->size) == sizeof(uint32_t), #type ".size must be uint32_t")

CHECK_SIZED(ac_ports);
CHECK_SIZED(ac_video_stats);
CHECK_SIZED(ac_audio_stats);
CHECK_SIZED(ac_media_unit);
CHECK_SIZED(ac_pcm_stats);

/* The event layout the Kotlin decoder reads. */
_Static_assert(offsetof(ac_event, type) == 0, "ac_event.type first");
_Static_assert(sizeof(((ac_event *)0)->s0) == AC_EVENT_TEXT_MAX, "ac_event.s0 size");
_Static_assert(sizeof(((ac_event *)0)->s1) == AC_EVENT_TEXT_MAX, "ac_event.s1 size");

/* Access modes, numbered as the plan freezes them. */
_Static_assert(AC_ACCESS_PIN == 0 && AC_ACCESS_ASK == 1 && AC_ACCESS_OPEN == 2, "access mode values");
_Static_assert(AC_PORT_COUNT == 6, "six network ports");
_Static_assert(AC_EV_STARTED == 1 && AC_EV_ERROR == 14 && AC_EV_AUDIO_METADATA == 15 && AC_EV_COVER_ART == 16,
               "event numbering");
_Static_assert(AC_EV_AUDIO_STARTED == 17 && AC_EV_AUDIO_STOPPED == 18 && AC_EV_AUDIO_PROGRESS == 19 &&
                   AC_EV_AUDIO_PAUSED == 20,
               "audio event numbering");
_Static_assert(AC_STOP_ENGINE_STOPPED == 8 && AC_STOP_AUDIO_DECODER == 9, "stop reason numbering");
_Static_assert(AC_AUDIO_ALAC == 1 && AC_AUDIO_AAC_LC == 2 && AC_AUDIO_AAC_ELD == 3, "audio codec values");

int main(void) {
    /* Each capability is a distinct bit. */
    const uint32_t caps[] = {AC_CAP_ASK,      AC_CAP_TAKEOVER,  AC_CAP_DISCONNECT, AC_CAP_AUDIO,
                             AC_CAP_AV_SYNC,  AC_CAP_MUTE,      AC_CAP_COVER_ART,  AC_CAP_NERD_VIDEO,
                             AC_CAP_NERD_AUDIO, AC_CAP_SHOW_ON_CONNECT};
    uint32_t seen = 0;
    for (size_t i = 0; i < sizeof caps / sizeof caps[0]; i++) {
        if (caps[i] != (1u << i) || (seen & caps[i]) != 0) {
            fprintf(stderr, "capability %zu is not bit %zu\n", i, i);
            return 1;
        }
        seen |= caps[i];
    }
    return 0;
}
