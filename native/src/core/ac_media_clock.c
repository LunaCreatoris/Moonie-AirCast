/* Moonie AirCast native core: the one media clock shared by audio and video. See ac_media_clock.h. */
#include "ac_media_clock.h"

#include "ac_sat.h"

#include <string.h>
#include <time.h>

static int64_t read_clock(clockid_t id) {
    struct timespec ts;
    clock_gettime(id, &ts);
    return (int64_t) ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static int64_t system_mono_ns(void *ctx) {
    (void) ctx;
    return read_clock(CLOCK_MONOTONIC);
}

static int64_t system_real_ns(void *ctx) {
    (void) ctx;
    return read_clock(CLOCK_REALTIME);
}

static const ac_ns_clock k_system_ns_clock = {NULL, system_mono_ns, system_real_ns};

const ac_ns_clock *ac_ns_clock_system(void) {
    return &k_system_ns_clock;
}

static int32_t clamp_offset(int32_t ms) {
    if (ms < AC_MEDIA_OFFSET_MIN_MS) {
        return AC_MEDIA_OFFSET_MIN_MS;
    }
    if (ms > AC_MEDIA_OFFSET_MAX_MS) {
        return AC_MEDIA_OFFSET_MAX_MS;
    }
    return ms;
}

void ac_media_clock_init(ac_media_clock *clock, const ac_ns_clock *time) {
    memset(clock, 0, sizeof(*clock));
    clock->time = time ? time : ac_ns_clock_system();
    pthread_mutex_init(&clock->mu, NULL);
    atomic_init(&clock->offset_ms, 0);
}

void ac_media_clock_destroy(ac_media_clock *clock) {
    pthread_mutex_destroy(&clock->mu);
}

void ac_media_clock_start(ac_media_clock *clock, int32_t budget_ms) {
    pthread_mutex_lock(&clock->mu);
    clock->running = true;
    clock->budget_ns = (int64_t) (budget_ms > 0 ? budget_ms : 0) * 1000000;
    clock->have_session = false;
    /* A new session is a new timeline: each sink sees one discontinuity on its first timed unit. */
    clock->generation++;
    pthread_mutex_unlock(&clock->mu);
}

void ac_media_clock_set_budget_ms(ac_media_clock *clock, int32_t budget_ms) {
    pthread_mutex_lock(&clock->mu);
    clock->budget_ns = (int64_t) (budget_ms > 0 ? budget_ms : 0) * 1000000;
    pthread_mutex_unlock(&clock->mu);
}

void ac_media_clock_stop(ac_media_clock *clock) {
    pthread_mutex_lock(&clock->mu);
    clock->running = false;
    clock->have_session = false;
    pthread_mutex_unlock(&clock->mu);
}

bool ac_media_clock_running(ac_media_clock *clock) {
    pthread_mutex_lock(&clock->mu);
    bool running = clock->running;
    pthread_mutex_unlock(&clock->mu);
    return running;
}

void ac_media_clock_set_offset_ms(ac_media_clock *clock, int32_t offset_ms) {
    atomic_store_explicit(&clock->offset_ms, clamp_offset(offset_ms), memory_order_relaxed);
}

int32_t ac_media_clock_offset_ms(const ac_media_clock *clock) {
    return atomic_load_explicit(&((ac_media_clock *) clock)->offset_ms, memory_order_relaxed);
}

int64_t ac_media_clock_offset_ns(const ac_media_clock *clock, ac_media_kind kind) {
    int64_t ms = ac_media_clock_offset_ms(clock);
    if (kind == AC_MEDIA_VIDEO) {
        ms = -ms;
    }
    return ms > 0 ? ms * 1000000 : 0;
}

/*
 * Moves current toward measured by at most AC_MEDIA_SLEW_NS_PER_S per second of elapsed_ns; a gap larger than
 * AC_MEDIA_STEP_NS is taken at once and reported in *stepped.
 */
static int64_t slew_toward(int64_t current, int64_t measured, int64_t elapsed_ns, bool *stepped) {
    /* Saturated, a hostile gap is still far beyond a step. */
    int64_t delta = ac_sat_sub64(measured, current);
    if (delta > AC_MEDIA_STEP_NS || delta < -AC_MEDIA_STEP_NS) {
        *stepped = true;
        return measured;
    }
    if (elapsed_ns < 0) {
        elapsed_ns = 0;
    }
    /* elapsed_ns is at most a few hours in practice; cap it so the product cannot overflow. */
    if (elapsed_ns > 1000000000000LL) {
        elapsed_ns = 1000000000000LL;
    }
    int64_t allowed = elapsed_ns * AC_MEDIA_SLEW_NS_PER_S / 1000000000;
    if (delta > allowed) {
        delta = allowed;
    } else if (delta < -allowed) {
        delta = -allowed;
    }
    return current + delta;
}

/* Measures real - mono from bracketed readings; *mono_now gets the matching monotonic time. Under mu. */
static int64_t measure_map(ac_media_clock *clock, int64_t *mono_now) {
    int64_t best_gap = INT64_MAX, best_map = 0, best_mono = 0;
    for (int i = 0; i < AC_MEDIA_MAP_SAMPLES; i++) {
        int64_t m1 = clock->time->mono_ns(clock->time->ctx);
        int64_t r = clock->time->real_ns(clock->time->ctx);
        int64_t m2 = clock->time->mono_ns(clock->time->ctx);
        int64_t gap = m2 - m1;
        if (gap < best_gap) {
            int64_t mid = m1 + gap / 2;
            best_gap = gap;
            best_map = r - mid;
            best_mono = mid;
        }
    }
    *mono_now = best_mono;
    return best_map;
}

static int64_t abs64(int64_t v) {
    return ac_sat_abs64(v);
}

/*
 * The session offset one unit measures (mono - remote), or false when the sender's stamps put it outside int64:
 * such a unit is not trusted and changes nothing. Under mu.
 */
static bool measure_session(ac_media_clock *clock, int64_t remote_ns, int64_t local_ns, int64_t mono_now, int64_t map,
                            int64_t *out) {
    if (local_ns == 0) {
        /* No NTP conversion yet: this machine's clock now stands in for the remote instant (as UxPlay does). */
        return ac_sub64_checked(mono_now, remote_ns, out);
    }
    int64_t measured;
    if (!ac_sub64_checked(local_ns, remote_ns, &measured) ||
        !ac_sub64_checked(measured, ac_sat_sub64(map, clock->pending_shift_ns), &measured)) {
        return false;
    }
    if (clock->pending_shift_ns != 0 && clock->have_session) {
        int64_t delta = ac_sat_sub64(measured, clock->session_ns);
        if (abs64(clock->pending_shift_ns) > AC_MEDIA_STEP_NS &&
            abs64(ac_sat_sub64(delta, clock->pending_shift_ns)) <= AC_MEDIA_STEP_NS) {
            /* local_ns caught up with the step: measure against the current map again. */
            if (!ac_sub64_checked(measured, clock->pending_shift_ns, &measured)) {
                return false;
            }
            clock->pending_shift_ns = 0;
        }
    }
    *out = measured;
    return true;
}

int64_t ac_media_clock_base_ns(ac_media_clock *clock, ac_media_kind kind, int64_t remote_ns, int64_t local_ns,
                               uint32_t *flags) {
    if (flags) {
        *flags = 0;
    }
    pthread_mutex_lock(&clock->mu);
    if (!clock->running) {
        pthread_mutex_unlock(&clock->mu);
        return 0;
    }
    int64_t mono_now = 0;
    int64_t map = measure_map(clock, &mono_now);
    if (clock->have_map && abs64(ac_sat_sub64(map, clock->map_ns)) > AC_MEDIA_STEP_NS) {
        /* The wall clock stepped: local_ns follows only at the protocol's next NTP exchange. */
        clock->pending_shift_ns = ac_sat_add64(clock->pending_shift_ns, ac_sat_sub64(map, clock->map_ns));
        clock->pending_mono_ns = mono_now;
    }
    clock->have_map = true;
    clock->map_ns = map;
    if (clock->pending_shift_ns != 0 && mono_now - clock->pending_mono_ns > AC_MEDIA_WALL_STEP_WAIT_NS) {
        clock->pending_shift_ns = 0;
    }

    int64_t measured;
    int64_t instant; /* the unit's own instant on the monotonic clock */
    if (!measure_session(clock, remote_ns, local_ns, mono_now, map, &measured) ||
        !ac_add64_checked(remote_ns, measured, &instant) ||
        abs64(ac_sat_sub64(instant, mono_now)) > AC_MEDIA_TRUST_NS) {
        pthread_mutex_unlock(&clock->mu);
        return 0;
    }

    bool stepped = false;
    if (!clock->have_session) {
        clock->have_session = true;
        clock->session_ns = measured;
    } else {
        clock->session_ns =
            slew_toward(clock->session_ns, measured, ac_sat_sub64(mono_now, clock->session_mono_ns), &stepped);
    }
    clock->session_mono_ns = mono_now;

    if (stepped) {
        clock->generation++;
        clock->steps++;
    }
    int k = kind == AC_MEDIA_VIDEO ? 1 : 0;
    if (clock->seen_generation[k] != clock->generation) {
        clock->seen_generation[k] = clock->generation;
        if (flags) {
            *flags = AC_MEDIA_DISCONTINUITY;
        }
    }
    int64_t base;
    bool fits = ac_add64_checked(remote_ns, clock->session_ns, &base) && ac_add64_checked(base, clock->budget_ns, &base);
    pthread_mutex_unlock(&clock->mu);
    if (!fits) {
        return 0; /* a sender instant beyond int64 on this machine's clock: not known */
    }
    /* 0 means "not known" to the sinks: never return it for a real instant. */
    return base != 0 ? base : 1;
}

int64_t ac_media_clock_present_ns(ac_media_clock *clock, ac_media_kind kind, int64_t remote_ns, int64_t local_ns,
                                  uint32_t *flags) {
    int64_t base = ac_media_clock_base_ns(clock, kind, remote_ns, local_ns, flags);
    if (base == 0) {
        return 0;
    }
    int64_t present;
    if (!ac_add64_checked(base, ac_media_clock_offset_ns(clock, kind), &present)) {
        return 0; /* beyond int64: not known */
    }
    return present != 0 ? present : 1;
}

uint64_t ac_media_clock_steps(ac_media_clock *clock) {
    pthread_mutex_lock(&clock->mu);
    uint64_t steps = clock->steps;
    pthread_mutex_unlock(&clock->mu);
    return steps;
}
