/*
 * Moonie AirCast native core: the stream volume, applied to the PCM in the core.
 *
 * The sender's volume never touches the platform's own volume (AudioManager): it scales the samples. Two parts:
 *   - ac_volume_from_airplay maps the AirPlay volume (dB, -30..0, -144 for mute) to a gain, as UxPlay does
 *     (uxplay.cpp audio_set_volume, flat mapping, default range -30..0 dB);
 *   - ac_gain applies the gain and the user's mute to the PCM, with a AC_GAIN_RAMP_MS linear ramp on every change
 *     so that no change clicks.
 */
#ifndef AIRCAST_CORE_VOLUME_H
#define AIRCAST_CORE_VOLUME_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AC_VOLUME_AIRPLAY_MUTE (-144.0f) /* the sender's "mute" value */
#define AC_VOLUME_AIRPLAY_MIN (-30.0f)
#define AC_VOLUME_AIRPLAY_MAX 0.0f
#define AC_VOLUME_DB_LOW (-30.0f)  /* the gain at the slider's bottom step */
#define AC_VOLUME_DB_HIGH 0.0f     /* the gain at full volume */
#define AC_VOLUME_MUTE_DB_X100 (-14400) /* volume_db_x100 reported for a silent gain */
#define AC_GAIN_RAMP_MS 20

/*
 * Maps an AirPlay volume to a linear gain (0..1) and its level in dB x 100 (either may be NULL).
 * -144 and -30 give gain 0 (AC_VOLUME_MUTE_DB_X100); v in (-30, 0] gives
 * dB = db_low + (db_high - db_low) * (30 + v) / 30, gain = 10^(dB / 20). db_low < db_high, both <= 0.
 * Returns AC_OK, or AC_ERR_INVALID for NaN or a value outside -30..0 that is not -144 (the caller keeps the
 * previous gain).
 */
int ac_volume_from_airplay(float airplay_db, float db_low, float db_high, float *gain, int32_t *db_x100);

/* A gain in dB x 100 (AC_VOLUME_MUTE_DB_X100 for 0). */
int32_t ac_volume_gain_to_db_x100(float gain);

/*
 * The gain stage. set_gain and set_muted may be called from any thread (lock-free); apply runs on the PCM
 * output's real-time thread only. The ramp: the applied gain moves linearly toward the target (0 while muted) at
 * full scale per AC_GAIN_RAMP_MS.
 */
typedef struct ac_gain {
    atomic_uint target_bits; /* the target gain, as float bits */
    atomic_bool muted;
    float current;           /* the applied gain (real-time thread only) */
} ac_gain;

/* Gain 1, not muted, no ramp pending. */
void ac_gain_init(ac_gain *gain);
void ac_gain_set(ac_gain *gain, float value); /* clamped to 0..1 */
float ac_gain_get(const ac_gain *gain);       /* the target, not the ramped value */
void ac_gain_set_muted(ac_gain *gain, bool muted);
bool ac_gain_muted(const ac_gain *gain);
/* Jumps to the target at once (a fresh stream starts at its level, no ramp from the previous one). */
void ac_gain_settle(ac_gain *gain);

/* Scales frames frames of interleaved PCM in place, ramping as needed, with saturation. */
void ac_gain_apply(ac_gain *gain, int16_t *pcm, size_t frames, uint32_t channels, uint32_t sample_rate);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_CORE_VOLUME_H */
