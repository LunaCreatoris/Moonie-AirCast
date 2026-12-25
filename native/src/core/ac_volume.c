/* Moonie AirCast native core: AirPlay volume mapping and the PCM gain stage. See ac_volume.h. */
#include "ac_volume.h"

#include <math.h>
#include <string.h>

#include "aircast/aircast.h"

int ac_volume_from_airplay(float airplay_db, float db_low, float db_high, float *gain, int32_t *db_x100) {
    if (isnan(airplay_db) || isnan(db_low) || isnan(db_high) || !(db_low < db_high)) {
        return AC_ERR_INVALID;
    }
    float g;
    if (airplay_db == AC_VOLUME_AIRPLAY_MUTE || airplay_db == AC_VOLUME_AIRPLAY_MIN) {
        g = 0.0f;
    } else if (airplay_db < AC_VOLUME_AIRPLAY_MIN || airplay_db > AC_VOLUME_AIRPLAY_MAX) {
        return AC_ERR_INVALID;
    } else {
        double frac = (30.0 + (double) airplay_db) / 30.0;
        double db = (double) db_low + ((double) db_high - (double) db_low) * frac;
        g = (float) pow(10.0, db / 20.0);
        if (g > 1.0f) {
            g = 1.0f;
        }
    }
    if (gain) {
        *gain = g;
    }
    if (db_x100) {
        *db_x100 = ac_volume_gain_to_db_x100(g);
    }
    return AC_OK;
}

int32_t ac_volume_gain_to_db_x100(float gain) {
    if (!(gain > 0.0f)) {
        return AC_VOLUME_MUTE_DB_X100;
    }
    double db = 20.0 * log10((double) gain);
    if (db < -144.0) {
        return AC_VOLUME_MUTE_DB_X100;
    }
    return (int32_t) lround(db * 100.0);
}

static unsigned float_bits(float f) {
    uint32_t bits;
    memcpy(&bits, &f, sizeof(bits));
    return bits;
}

static float bits_float(unsigned bits) {
    uint32_t b = (uint32_t) bits;
    float f;
    memcpy(&f, &b, sizeof(f));
    return f;
}

void ac_gain_init(ac_gain *gain) {
    atomic_init(&gain->target_bits, float_bits(1.0f));
    atomic_init(&gain->muted, false);
    gain->current = 1.0f;
}

void ac_gain_set(ac_gain *gain, float value) {
    if (isnan(value) || value < 0.0f) {
        value = 0.0f;
    } else if (value > 1.0f) {
        value = 1.0f;
    }
    atomic_store_explicit(&gain->target_bits, float_bits(value), memory_order_relaxed);
}

float ac_gain_get(const ac_gain *gain) {
    return bits_float(atomic_load_explicit(&((ac_gain *) gain)->target_bits, memory_order_relaxed));
}

void ac_gain_set_muted(ac_gain *gain, bool muted) {
    atomic_store_explicit(&gain->muted, muted, memory_order_relaxed);
}

bool ac_gain_muted(const ac_gain *gain) {
    return atomic_load_explicit(&((ac_gain *) gain)->muted, memory_order_relaxed);
}

static float effective_target(const ac_gain *gain) {
    return ac_gain_muted(gain) ? 0.0f : ac_gain_get(gain);
}

void ac_gain_settle(ac_gain *gain) {
    gain->current = effective_target(gain);
}

static int16_t scale(int16_t sample, float g) {
    float v = (float) sample * g;
    if (v >= 32767.0f) {
        return 32767;
    }
    if (v <= -32768.0f) {
        return -32768;
    }
    return (int16_t) lrintf(v);
}

void ac_gain_apply(ac_gain *gain, int16_t *pcm, size_t frames, uint32_t channels, uint32_t sample_rate) {
    if (frames == 0 || channels == 0) {
        return;
    }
    float target = effective_target(gain);
    float step = 1.0f / ((float) (sample_rate ? sample_rate : 44100) * (float) AC_GAIN_RAMP_MS / 1000.0f);
    size_t f = 0;
    float g = gain->current;
    while (f < frames && g != target) {
        if (g < target) {
            g = (g + step > target) ? target : g + step;
        } else {
            g = (g - step < target) ? target : g - step;
        }
        for (uint32_t c = 0; c < channels; c++) {
            pcm[f * channels + c] = scale(pcm[f * channels + c], g);
        }
        f++;
    }
    gain->current = g;
    if (f == frames) {
        return;
    }
    if (g == 0.0f) {
        memset(pcm + f * channels, 0, (frames - f) * channels * sizeof(int16_t));
    } else if (g != 1.0f) {
        for (size_t i = f * channels; i < frames * channels; i++) {
            pcm[i] = scale(pcm[i], g);
        }
    }
}
