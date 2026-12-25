/*
 * Moonie AirCast native core: the one media clock shared by audio and video, so neither stream is the master of
 * the other.
 *
 * The protocol stamps every audio packet and video frame with two times, both in nanoseconds:
 *   remote_ns  the sender's own clock (UxPlay ntp_time_remote),
 *   local_ns   that same instant converted to this machine's CLOCK_REALTIME by the NTP exchange
 *              (UxPlay ntp_time_local), or 0 when the conversion is not known yet.
 * The platform sinks want CLOCK_MONOTONIC times. This module turns a remote time into the monotonic instant at
 * which the unit must be seen or heard. Neither audio nor video is the master: both are slaved to these instants.
 *
 * How:
 *   1. Remote to monotonic offset (as UxPlay's renderer, uxplay.cpp audio_process, but kept in monotonic time):
 *      mono = remote + session. Each unit measures session = local_ns - remote_ns - (real - mono); the tracked
 *      value starts at the first measurement and then slews toward each new one by at most
 *      AC_MEDIA_SLEW_NS_PER_S, which follows a sender clock off by +-100 ppm and filters the NTP jitter. A gap of
 *      more than AC_MEDIA_STEP_NS rebases at once and raises a discontinuity for both sinks.
 *   2. Realtime to monotonic map (real - mono), measured on every call from AC_MEDIA_MAP_SAMPLES bracketed
 *      readings (the one with the smallest gap wins). When the wall clock steps by more than AC_MEDIA_STEP_NS,
 *      local_ns keeps the old base until UxPlay's next NTP exchange: the measurements keep using the old map
 *      until local_ns catches up (or AC_MEDIA_WALL_STEP_WAIT_NS passes), so the monotonic target does not move.
 *   3. base_ns = remote + session + budget. The budget is AC_MEDIA_BUDGET_MIRROR_MS while mirroring (once audio
 *      has started) and AC_MEDIA_BUDGET_AUDIO_ONLY_MS for audio alone.
 *   4. present_ns = base_ns + max(offset, 0) for audio, + max(-offset, 0) for video, where offset is the user's
 *      audio to video offset (AC_MEDIA_OFFSET_MIN_MS..AC_MEDIA_OFFSET_MAX_MS), changed live.
 *
 * Before ac_media_clock_start (and after ac_media_clock_stop) every time returned is 0: "not known", the sinks
 * fall back to their own timing.
 *
 * Threads: every function may be called from any thread. present and base take a short internal mutex (they are
 * called from the protocol's audio and video threads, never from a real-time thread). ac_media_clock_offset_ns
 * and ac_media_clock_offset_ms are lock-free and safe on the PCM output's real-time thread.
 */
#ifndef AIRCAST_CORE_MEDIA_CLOCK_H
#define AIRCAST_CORE_MEDIA_CLOCK_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A nanosecond time source, injected so that the tests run on a virtual clock. */
typedef struct ac_ns_clock {
    void *ctx;
    int64_t (*mono_ns)(void *ctx); /* CLOCK_MONOTONIC, ns */
    int64_t (*real_ns)(void *ctx); /* CLOCK_REALTIME, ns since the Unix epoch */
} ac_ns_clock;

/* The system's clocks. */
const ac_ns_clock *ac_ns_clock_system(void);

#define AC_MEDIA_BUDGET_MIRROR_MS 200     /* mirroring: UxPlay's DELAY_AAC */
#define AC_MEDIA_BUDGET_AUDIO_ONLY_MS 250 /* audio only: the Audio-Latency the receiver advertises */
#define AC_MEDIA_OFFSET_MIN_MS (-500)
#define AC_MEDIA_OFFSET_MAX_MS 500
#define AC_MEDIA_SLEW_NS_PER_S 500000  /* 0.5 ms per second (500 ppm) */
#define AC_MEDIA_STEP_NS 100000000     /* 100 ms: beyond, rebase at once */
#define AC_MEDIA_MAP_SAMPLES 3
#define AC_MEDIA_WALL_STEP_WAIT_NS 10000000000LL /* 10 s for local_ns to follow a wall clock step */
/* A unit whose own instant (local_ns on the monotonic clock) is further than this from now is not trusted. */
#define AC_MEDIA_TRUST_NS 60000000000LL

/* Which sink a time is for. */
typedef enum ac_media_kind {
    AC_MEDIA_AUDIO = 0,
    AC_MEDIA_VIDEO = 1
} ac_media_kind;

/* Set in *flags by base/present: the timing restarts here (the clock rebased); same value as AC_UNIT_DISCONTINUITY. */
#define AC_MEDIA_DISCONTINUITY (1u << 0)

typedef struct ac_media_clock {
    const ac_ns_clock *time;
    pthread_mutex_t mu;
    atomic_int offset_ms; /* the user's audio to video offset */
    /* Under mu. */
    bool running;
    int64_t budget_ns;
    bool have_session;
    int64_t session_ns; /* mono - remote */
    int64_t session_mono_ns;
    bool have_map;
    int64_t map_ns;           /* real - mono, last measured */
    int64_t pending_shift_ns; /* wall clock steps local_ns has not followed yet */
    int64_t pending_mono_ns;
    uint32_t generation;          /* bumped on every rebase */
    uint32_t seen_generation[2];  /* per ac_media_kind: the last generation reported */
    uint64_t steps;               /* rebases so far */
} ac_media_clock;

/* time NULL: the system clocks. Stopped, offset 0. */
void ac_media_clock_init(ac_media_clock *clock, const ac_ns_clock *time);
void ac_media_clock_destroy(ac_media_clock *clock);

/* Starts a session with this budget (ms, >= 0): the next unit sets the session offset afresh. */
void ac_media_clock_start(ac_media_clock *clock, int32_t budget_ms);
/* Changes the budget of the running session (for instance audio only -> mirroring) without a rebase. */
void ac_media_clock_set_budget_ms(ac_media_clock *clock, int32_t budget_ms);
/* Ends the session: times are 0 again until the next start. The offset is kept. */
void ac_media_clock_stop(ac_media_clock *clock);
bool ac_media_clock_running(ac_media_clock *clock);

/* The user's offset, clamped to AC_MEDIA_OFFSET_MIN_MS..AC_MEDIA_OFFSET_MAX_MS. Live: lock-free. */
void ac_media_clock_set_offset_ms(ac_media_clock *clock, int32_t offset_ms);
int32_t ac_media_clock_offset_ms(const ac_media_clock *clock);
/* The offset's share for kind, in ns: max(offset, 0) for audio, max(-offset, 0) for video. Lock-free. */
int64_t ac_media_clock_offset_ns(const ac_media_clock *clock, ac_media_kind kind);

/*
 * The monotonic instant for remote_ns without the user's offset: mono(remote + session) + budget. local_ns 0:
 * this machine's realtime clock now stands in (as UxPlay's renderer does). flags (may be NULL) gets
 * AC_MEDIA_DISCONTINUITY the first time kind sees a rebase. Returns 0 when the clock is stopped, and when the
 * sender's stamps are not trusted: the session or the result outside int64, or the unit's own instant more than
 * AC_MEDIA_TRUST_NS from now (crafted or broken times; the session is kept).
 */
int64_t ac_media_clock_base_ns(ac_media_clock *clock, ac_media_kind kind, int64_t remote_ns, int64_t local_ns,
                               uint32_t *flags);

/* base_ns + ac_media_clock_offset_ns(kind): what ac_media_unit.present_ns carries. 0 when base_ns is, or beyond
 * int64. */
int64_t ac_media_clock_present_ns(ac_media_clock *clock, ac_media_kind kind, int64_t remote_ns, int64_t local_ns,
                                  uint32_t *flags);

/* Rebases so far (tests, statistics). */
uint64_t ac_media_clock_steps(ac_media_clock *clock);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_CORE_MEDIA_CLOCK_H */
