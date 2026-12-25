/* The one media clock: present formula, budget, live offset, slew, rebase, wall clock steps (virtual clocks). */
#include "ac_media_clock.h"
#include "check.h"

#define MS 1000000LL
#define S 1000000000LL

typedef struct vtime {
    int64_t mono;
    int64_t real_offset; /* real - mono */
} vtime;

static int64_t v_mono(void *ctx) {
    return ((vtime *) ctx)->mono;
}

static int64_t v_real(void *ctx) {
    vtime *v = ctx;
    return v->mono + v->real_offset;
}

static vtime g_vt;
static const ac_ns_clock k_vclock = {&g_vt, v_mono, v_real};

static void setup(ac_media_clock *c) {
    g_vt.mono = 1000 * S;
    g_vt.real_offset = 1700000000LL * S;
    ac_media_clock_init(c, &k_vclock);
}

/* The local (realtime) stamp of a remote instant, for a sender whose clock reads remote at mono instant. */
static int64_t local_of(int64_t mono_instant) {
    return mono_instant + g_vt.real_offset;
}

static void stopped_gives_zero(void) {
    ac_media_clock c;
    setup(&c);
    uint32_t flags = 7;
    CHECK_INT(ac_media_clock_present_ns(&c, AC_MEDIA_AUDIO, 5 * S, local_of(g_vt.mono), &flags), 0);
    CHECK_INT(flags, 0);
    CHECK(!ac_media_clock_running(&c));
    ac_media_clock_start(&c, AC_MEDIA_BUDGET_AUDIO_ONLY_MS);
    CHECK(ac_media_clock_running(&c));
    CHECK(ac_media_clock_present_ns(&c, AC_MEDIA_AUDIO, 5 * S, local_of(g_vt.mono), NULL) != 0);
    ac_media_clock_stop(&c);
    CHECK_INT(ac_media_clock_base_ns(&c, AC_MEDIA_VIDEO, 5 * S, local_of(g_vt.mono), NULL), 0);
    ac_media_clock_destroy(&c);
}

static void present_formula(void) {
    ac_media_clock c;
    setup(&c);
    ac_media_clock_start(&c, AC_MEDIA_BUDGET_MIRROR_MS);
    /* The sender's instant remote = 77 s happens at mono 1000 s. */
    int64_t remote = 77 * S, instant = g_vt.mono;
    uint32_t flags = 0;
    int64_t base = ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, remote, local_of(instant), &flags);
    CHECK_INT(base, instant + 200 * MS);
    CHECK_INT(flags, AC_MEDIA_DISCONTINUITY); /* a new session: one discontinuity per kind */
    CHECK_INT(ac_media_clock_present_ns(&c, AC_MEDIA_VIDEO, remote, local_of(instant), &flags), instant + 200 * MS);
    CHECK_INT(flags, AC_MEDIA_DISCONTINUITY);
    CHECK_INT(ac_media_clock_present_ns(&c, AC_MEDIA_AUDIO, remote, local_of(instant), &flags), instant + 200 * MS);
    CHECK_INT(flags, 0);
    /* A later remote instant maps one to one. */
    CHECK_INT(ac_media_clock_present_ns(&c, AC_MEDIA_AUDIO, remote + 3 * S, local_of(instant + 3 * S), NULL),
              instant + 3 * S + 200 * MS);

    /* Positive offset delays audio only, negative delays video only; clamped to -500..500. */
    ac_media_clock_set_offset_ms(&c, 120);
    CHECK_INT(ac_media_clock_offset_ms(&c), 120);
    CHECK_INT(ac_media_clock_present_ns(&c, AC_MEDIA_AUDIO, remote, local_of(instant), NULL), instant + 320 * MS);
    CHECK_INT(ac_media_clock_present_ns(&c, AC_MEDIA_VIDEO, remote, local_of(instant), NULL), instant + 200 * MS);
    CHECK_INT(ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, remote, local_of(instant), NULL), instant + 200 * MS);
    ac_media_clock_set_offset_ms(&c, -80);
    CHECK_INT(ac_media_clock_present_ns(&c, AC_MEDIA_AUDIO, remote, local_of(instant), NULL), instant + 200 * MS);
    CHECK_INT(ac_media_clock_present_ns(&c, AC_MEDIA_VIDEO, remote, local_of(instant), NULL), instant + 280 * MS);
    CHECK_INT(ac_media_clock_offset_ns(&c, AC_MEDIA_VIDEO), 80 * MS);
    CHECK_INT(ac_media_clock_offset_ns(&c, AC_MEDIA_AUDIO), 0);
    ac_media_clock_set_offset_ms(&c, 9000);
    CHECK_INT(ac_media_clock_offset_ms(&c), AC_MEDIA_OFFSET_MAX_MS);
    ac_media_clock_set_offset_ms(&c, -9000);
    CHECK_INT(ac_media_clock_offset_ms(&c), AC_MEDIA_OFFSET_MIN_MS);
    ac_media_clock_set_offset_ms(&c, 0);

    /* The budget changes live without a rebase. */
    ac_media_clock_set_budget_ms(&c, AC_MEDIA_BUDGET_AUDIO_ONLY_MS);
    CHECK_INT(ac_media_clock_present_ns(&c, AC_MEDIA_AUDIO, remote, local_of(instant), &flags), instant + 250 * MS);
    CHECK_INT(flags, 0);
    CHECK_INT(ac_media_clock_steps(&c), 0);
    ac_media_clock_destroy(&c);
}

static void no_local_uses_now(void) {
    ac_media_clock c;
    setup(&c);
    ac_media_clock_start(&c, 0);
    /* local_ns 0: the remote instant is taken as now. */
    CHECK_INT(ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, 42 * S, 0, NULL), g_vt.mono);
    g_vt.mono += 10 * MS;
    CHECK_INT(ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, 42 * S + 10 * MS, 0, NULL), g_vt.mono);
    ac_media_clock_destroy(&c);
}

/* A sender clock off by ppm, NTP jitter of +-jitter_ns: the mapping follows within tolerance_ns. */
static void follow_drift(double ppm, int64_t jitter_ns, int64_t tolerance_ns) {
    ac_media_clock c;
    setup(&c);
    ac_media_clock_start(&c, 0);
    int64_t t0 = g_vt.mono;
    uint32_t seed = 12345;
    int64_t worst = 0;
    for (int64_t k = 0; k < 600 * 125; k++) { /* 10 minutes of 8 ms packets */
        int64_t instant = t0 + k * 8 * MS;
        g_vt.mono = instant + 5 * MS; /* the packet arrives 5 ms later */
        int64_t remote = (int64_t) ((double) (instant - t0) * (1.0 + ppm * 1e-6)) + 3 * S;
        seed = seed * 1664525u + 1013904223u;
        int64_t jitter = (int64_t) (seed >> 8) % (2 * jitter_ns + 1) - jitter_ns;
        int64_t base = ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, remote, local_of(instant) + jitter, NULL);
        int64_t err = base - instant;
        if (err < 0) {
            err = -err;
        }
        if (k > 125 && err > worst) {
            worst = err;
        }
    }
    fprintf(stderr, "ppm %.0f jitter %lld: worst %lld us\n", ppm, (long long) jitter_ns / 1000,
            (long long) worst / 1000);
    CHECK(worst < tolerance_ns);
    CHECK_INT(ac_media_clock_steps(&c), 0);
    ac_media_clock_destroy(&c);
}

static void drift_plus_100ppm(void) {
    follow_drift(100.0, 2 * MS, 3 * MS);
}

static void drift_minus_100ppm(void) {
    follow_drift(-100.0, 2 * MS, 3 * MS);
}

static void slew_is_limited(void) {
    ac_media_clock c;
    setup(&c);
    ac_media_clock_start(&c, 0);
    int64_t t0 = g_vt.mono;
    CHECK_INT(ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, 0, local_of(t0), NULL), t0);
    /* The sender's stamps now say 50 ms later (below the step): the mapping moves 0.5 ms per second. */
    g_vt.mono = t0 + 1 * S;
    int64_t base = ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, 1 * S, local_of(t0 + 1 * S) + 50 * MS, NULL);
    CHECK_INT(base - (t0 + 1 * S), AC_MEDIA_SLEW_NS_PER_S);
    g_vt.mono = t0 + 11 * S;
    base = ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, 11 * S, local_of(t0 + 11 * S) + 50 * MS, NULL);
    CHECK_INT(base - (t0 + 11 * S), 11 * AC_MEDIA_SLEW_NS_PER_S);
    ac_media_clock_destroy(&c);
}

static void remote_step_rebases(void) {
    ac_media_clock c;
    setup(&c);
    ac_media_clock_start(&c, 0);
    int64_t t0 = g_vt.mono;
    uint32_t flags = 0;
    ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, 0, local_of(t0), &flags);
    ac_media_clock_base_ns(&c, AC_MEDIA_VIDEO, 0, local_of(t0), &flags);
    /* The sender's timeline jumps 2 s ahead (a new stream on the same session): rebase at once. */
    g_vt.mono = t0 + 10 * MS;
    int64_t base = ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, 2 * S, local_of(t0 + 10 * MS), &flags);
    CHECK_INT(base, t0 + 10 * MS);
    CHECK_INT(flags, AC_MEDIA_DISCONTINUITY);
    CHECK_INT(ac_media_clock_steps(&c), 1);
    base = ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, 2 * S, local_of(t0 + 10 * MS), &flags);
    CHECK_INT(flags, 0);
    /* The video side sees the same discontinuity once. */
    ac_media_clock_base_ns(&c, AC_MEDIA_VIDEO, 2 * S, local_of(t0 + 10 * MS), &flags);
    CHECK_INT(flags, AC_MEDIA_DISCONTINUITY);
    ac_media_clock_base_ns(&c, AC_MEDIA_VIDEO, 2 * S, local_of(t0 + 10 * MS), &flags);
    CHECK_INT(flags, 0);
    ac_media_clock_destroy(&c);
}

/* The wall clock steps by step_ns; the protocol's local stamps follow it lag_ns later (its next NTP exchange). */
static void wall_step(int64_t step_ns, int64_t lag_ns, bool follows) {
    ac_media_clock c;
    setup(&c);
    ac_media_clock_start(&c, 0);
    int64_t t0 = g_vt.mono;
    int64_t ntp_offset = g_vt.real_offset; /* the realtime base the stamps use */
    int64_t worst = 0;
    uint64_t flagged = 0;
    for (int64_t k = 0; k < 30 * 125; k++) {
        int64_t instant = t0 + k * 8 * MS;
        g_vt.mono = instant;
        if (k == 10 * 125) {
            g_vt.real_offset += step_ns;
        }
        if (follows && k == 10 * 125 + lag_ns / (8 * MS)) {
            ntp_offset += step_ns;
        }
        uint32_t flags = 0;
        int64_t base = ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, k * 8 * MS, instant + ntp_offset, &flags);
        if (k > 0 && flags) {
            flagged++;
        }
        int64_t err = base - instant;
        if (err < 0) {
            err = -err;
        }
        if (err > worst) {
            worst = err;
        }
    }
    fprintf(stderr, "wall step %lld ms lag %lld ms: worst %lld us, %llu discontinuities\n",
            (long long) (step_ns / MS), (long long) (lag_ns / MS), (long long) worst / 1000,
            (unsigned long long) flagged);
    /* While local_ns lags, and after it catches up, the target does not move. */
    CHECK(worst < 1 * MS);
    CHECK_INT(flagged, 0);
    CHECK_INT(ac_media_clock_steps(&c), 0);
    ac_media_clock_destroy(&c);
}

static void wall_step_forward(void) {
    wall_step(10 * S, 3 * S, true);
}

static void wall_step_backward(void) {
    wall_step(-3600 * S, 2 * S, true);
}

static void wall_step_never_followed(void) {
    /* The stamps never follow: after AC_MEDIA_WALL_STEP_WAIT_NS the clock trusts them again and rebases once. */
    ac_media_clock c;
    setup(&c);
    ac_media_clock_start(&c, 0);
    int64_t t0 = g_vt.mono;
    int64_t ntp_offset = g_vt.real_offset;
    ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, 0, t0 + ntp_offset, NULL);
    g_vt.real_offset += 5 * S;
    for (int64_t k = 1; k <= 15 * 125; k++) {
        g_vt.mono = t0 + k * 8 * MS;
        ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, k * 8 * MS, g_vt.mono + ntp_offset, NULL);
    }
    CHECK_INT(ac_media_clock_steps(&c), 1);
    ac_media_clock_destroy(&c);
}

static void restart_clears_session(void) {
    ac_media_clock c;
    setup(&c);
    ac_media_clock_start(&c, 0);
    int64_t t0 = g_vt.mono;
    ac_media_clock_set_offset_ms(&c, 40);
    ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, 0, local_of(t0), NULL);
    ac_media_clock_stop(&c);
    ac_media_clock_start(&c, 0);
    /* A new sender timeline is taken as is, no slew from the old one; the offset is kept. */
    uint32_t flags = 0;
    CHECK_INT(ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, 500 * S, local_of(t0), &flags), t0);
    CHECK_INT(flags, AC_MEDIA_DISCONTINUITY);
    CHECK_INT(ac_media_clock_offset_ms(&c), 40);
    CHECK_INT(ac_media_clock_steps(&c), 0);
    ac_media_clock_destroy(&c);
}

static void system_clock_moves(void) {
    const ac_ns_clock *sys = ac_ns_clock_system();
    int64_t a = sys->mono_ns(sys->ctx);
    int64_t r = sys->real_ns(sys->ctx);
    int64_t b = sys->mono_ns(sys->ctx);
    CHECK(b >= a);
    CHECK(r > 1500000000LL * S); /* after 2017 */
    ac_media_clock c;
    ac_media_clock_init(&c, NULL);
    ac_media_clock_start(&c, 0);
    int64_t base = ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, 0, 0, NULL);
    CHECK(base >= b);
    ac_media_clock_destroy(&c);
}

/* Times a crafted sender may send: both ends of int64, values next to them, and a few ordinary ones. */
static const int64_t k_hostile[] = {
    INT64_MIN,     INT64_MIN + 1, INT64_MIN / 2, -1000000 * S, -1, 0, 1, 77 * S, INT64_MAX / 2, INT64_MAX - 1,
    INT64_MAX,
};
#define HOSTILE_COUNT (sizeof(k_hostile) / sizeof(k_hostile[0]))

/* A time the clock returns for a unit due now: 0 (not known) or at most a rebase away from now + budget + offset. */
static void check_sane(int64_t t, int64_t now, int64_t budget_ns, int64_t offset_ns) {
    if (t == 0) {
        return;
    }
    int64_t err = t - (now + budget_ns + offset_ns);
    if (err < -AC_MEDIA_STEP_NS - offset_ns || err > AC_MEDIA_STEP_NS + offset_ns) {
        fprintf(stderr, "absurd time %lld for now %lld\n", (long long) t, (long long) now);
    }
    CHECK(err >= -AC_MEDIA_STEP_NS - offset_ns && err <= AC_MEDIA_STEP_NS + offset_ns);
}

/*
 * Crafted remote and local stamps at the ends of int64, against a running session, for both kinds and both entry
 * points, with and without offset: no signed overflow (UBSan), every time is either "not known" or near now, and a
 * normal unit right after maps exactly again.
 */
static void hostile_times_saturate(void) {
    ac_media_clock c;
    setup(&c);
    ac_media_clock_start(&c, AC_MEDIA_BUDGET_MIRROR_MS);
    ac_media_clock_set_offset_ms(&c, AC_MEDIA_OFFSET_MAX_MS);
    const int64_t budget = AC_MEDIA_BUDGET_MIRROR_MS * MS, offset = AC_MEDIA_OFFSET_MAX_MS * MS;
    int64_t remote = 77 * S;
    for (size_t i = 0; i < HOSTILE_COUNT; i++) {
        for (size_t j = 0; j < HOSTILE_COUNT; j++) {
            g_vt.mono += 8 * MS;
            remote += 8 * MS;
            int64_t now = g_vt.mono;
            uint32_t flags = 0;
            check_sane(ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, k_hostile[i], k_hostile[j], &flags), now, budget, 0);
            check_sane(ac_media_clock_base_ns(&c, AC_MEDIA_VIDEO, k_hostile[i], k_hostile[j], &flags), now, budget, 0);
            check_sane(ac_media_clock_present_ns(&c, AC_MEDIA_AUDIO, k_hostile[i], k_hostile[j], &flags), now,
                       budget, offset);
            check_sane(ac_media_clock_present_ns(&c, AC_MEDIA_VIDEO, k_hostile[i], k_hostile[j], NULL), now, budget,
                       0);
            /* The session recovers on the next normal unit. */
            int64_t base = ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, remote, local_of(now), &flags);
            CHECK(base != 0);
            int64_t err = base - (now + budget);
            CHECK(err >= -AC_MEDIA_STEP_NS && err <= AC_MEDIA_STEP_NS);
        }
    }
    ac_media_clock_destroy(&c);
}

/* The same stamps as the very first unit of a session, and with a negative offset (video share). */
static void hostile_first_unit(void) {
    for (size_t i = 0; i < HOSTILE_COUNT; i++) {
        for (size_t j = 0; j < HOSTILE_COUNT; j++) {
            ac_media_clock c;
            setup(&c);
            ac_media_clock_start(&c, AC_MEDIA_BUDGET_AUDIO_ONLY_MS);
            ac_media_clock_set_offset_ms(&c, AC_MEDIA_OFFSET_MIN_MS);
            const int64_t budget = AC_MEDIA_BUDGET_AUDIO_ONLY_MS * MS, offset = -AC_MEDIA_OFFSET_MIN_MS * MS;
            int64_t now = g_vt.mono;
            check_sane(ac_media_clock_present_ns(&c, AC_MEDIA_VIDEO, k_hostile[i], k_hostile[j], NULL), now, budget,
                       offset);
            check_sane(ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, k_hostile[i], k_hostile[j], NULL), now, budget, 0);
            g_vt.mono += 8 * MS;
            int64_t base = ac_media_clock_base_ns(&c, AC_MEDIA_AUDIO, 5 * S, local_of(g_vt.mono), NULL);
            CHECK(base != 0);
            int64_t err = base - (g_vt.mono + budget);
            CHECK(err >= -AC_MEDIA_STEP_NS && err <= AC_MEDIA_STEP_NS);
            ac_media_clock_destroy(&c);
        }
    }
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"stopped_gives_zero", stopped_gives_zero},
        {"present_formula", present_formula},
        {"no_local_uses_now", no_local_uses_now},
        {"drift_plus_100ppm", drift_plus_100ppm},
        {"drift_minus_100ppm", drift_minus_100ppm},
        {"slew_is_limited", slew_is_limited},
        {"remote_step_rebases", remote_step_rebases},
        {"wall_step_forward", wall_step_forward},
        {"wall_step_backward", wall_step_backward},
        {"wall_step_never_followed", wall_step_never_followed},
        {"restart_clears_session", restart_clears_session},
        {"system_clock_moves", system_clock_moves},
        {"hostile_times_saturate", hostile_times_saturate},
        {"hostile_first_unit", hostile_first_unit},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
