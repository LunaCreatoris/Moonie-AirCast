/*
 * Moonie AirCast native core: the audio functions of aircast.h.
 *
 * Each function checks its arguments here, then reads the engine's audio state (ac_engine.c, under its audio
 * lock).
 */
#include "ac_internal.h"

int32_t ac_audio_metadata(ac_engine *engine, char *title, char *artist, char *album, size_t cap) {
    if (!engine || (cap == 0 && (title || artist || album))) {
        return AC_ERR_INVALID;
    }
    return ac_core_audio_copy_metadata(engine, title, artist, album, cap);
}

int32_t ac_cover_art(ac_engine *engine, uint8_t *out, size_t cap, size_t *len) {
    if (!engine || !len || (cap > 0 && !out)) {
        return AC_ERR_INVALID;
    }
    return ac_core_audio_copy_cover(engine, out, cap, len);
}

int ac_audio_stats_get(ac_engine *engine, ac_audio_stats *out) {
    if (!engine || !out || out->size < sizeof(ac_audio_stats)) {
        return AC_ERR_INVALID;
    }
    return ac_core_audio_stats(engine, out);
}
