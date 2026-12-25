/* Moonie AirCast native core: version string and build capabilities. The values come from CMake. */
#include "aircast/aircast.h"

#ifndef AIRCAST_VERSION
#define AIRCAST_VERSION "0.0.0"
#endif
#ifndef AIRCAST_UXPLAY_TAG
#define AIRCAST_UXPLAY_TAG "unknown"
#endif
#ifndef AIRCAST_OPENSSL_VERSION
#define AIRCAST_OPENSSL_VERSION "unknown"
#endif
#ifndef AIRCAST_LIBPLIST_VERSION
#define AIRCAST_LIBPLIST_VERSION "unknown"
#endif
#ifndef AIRCAST_ABI
#define AIRCAST_ABI "unknown"
#endif

const char *ac_version_string(void) {
    return "aircast " AIRCAST_VERSION "; UxPlay " AIRCAST_UXPLAY_TAG "; OpenSSL " AIRCAST_OPENSSL_VERSION
           "; libplist " AIRCAST_LIBPLIST_VERSION "; " AIRCAST_ABI;
}

/*
 * Access mode ASK (report_client_request admits or refuses), takeover (UxPlay nohold), local disconnect
 * (raop_remove_known_connections), the decoder's video statistics and showing the receiver on connect; audio
 * (ALAC in the core, AAC through the platform's ac_audio_decoder, played on its ac_pcm_output), A/V sync on one
 * media clock, mute in the core's gain stage, the track's cover art and the audio statistics.
 */
uint32_t ac_capabilities(void) {
    return AC_CAP_ASK | AC_CAP_TAKEOVER | AC_CAP_DISCONNECT | AC_CAP_AUDIO | AC_CAP_AV_SYNC | AC_CAP_MUTE |
           AC_CAP_COVER_ART | AC_CAP_NERD_VIDEO | AC_CAP_NERD_AUDIO | AC_CAP_SHOW_ON_CONNECT;
}
