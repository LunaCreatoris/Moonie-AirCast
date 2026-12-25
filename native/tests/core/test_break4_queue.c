/*
 * Moonie AirCast breaker, round 4: the event queue after the round 3 rewrite of make_room (ac_queue.c), which keeps
 * AC_QUEUE_MARGIN slots past the capacity given to ac_queue_init. Each case states the expected behaviour; a
 * failing case is a reproduction of a hole, not a description of the current code. A "Pin (passes)" case records
 * an angle that found nothing.
 */
#include <stdint.h>

#include "ac_queue.h"
#include "check.h"

static ac_event ev(uint16_t type, int32_t seq) {
    ac_event e;
    memset(&e, 0, sizeof(e));
    e.type = type;
    e.version = AC_EVENT_VERSION;
    e.i1 = seq; /* push order, to check FIFO order */
    return e;
}

/* The entry at logical index i (0 = oldest), read in place: the tests are single-threaded. */
static const ac_event *at(ac_queue *q, uint32_t i) {
    return &q->items[(q->head + i) % q->capacity];
}

/*
 * Expected (ac_queue.h: "capacity > reserved >= 1. Returns false when memory runs out"): ac_queue_init either
 * refuses a capacity or gives a ring buffer of at least that many slots. Observed: ac_queue_init allocates
 * capacity + AC_QUEUE_MARGIN slots in uint32_t arithmetic, which wraps for a capacity within AC_QUEUE_MARGIN of
 * UINT32_MAX. With UINT32_MAX - 7 the ring has 0 slots (calloc(0) succeeds) while limit says 4294967288: the first
 * push computes `% q->capacity` with a capacity of 0 (a division by zero). With UINT32_MAX - 3 the ring has 4
 * slots, and a fifth ordinary event overwrites the oldest one (the queue hands out the same slot twice). Both
 * returned true. The fix should refuse such a capacity before allocating (a 4 G-slot calloc would abort under
 * ASan). Low severity: the engine takes the capacity from ac_engine_options.queue_capacity (tests only;
 * the default is 256), but the queue is a unit with its own contract and the margin added the wrap in round 3.
 */
static void init_refuses_a_capacity_the_margin_wraps(void) {
    static const uint32_t capacities[] = {UINT32_MAX - (AC_QUEUE_MARGIN - 1), UINT32_MAX - 3, UINT32_MAX};
    for (size_t i = 0; i < sizeof(capacities) / sizeof(capacities[0]); i++) {
        ac_queue q;
        if (ac_queue_init(&q, capacities[i], 1)) {
            fprintf(stderr, "capacity %u: limit %u, ring of %u slots\n", capacities[i], q.limit, q.capacity);
            bool fits = (uint64_t) q.capacity >= (uint64_t) q.limit + AC_QUEUE_MARGIN;
            ac_queue_destroy(&q); /* destroy before failing: the ring may be 0 slots */
            CHECK(fits);
        }
    }
}

/* ---- Randomized property test: bounds of the margin ------------------------------------------------------- */

static uint32_t g_rng;

static uint32_t rnd(uint32_t n) {
    g_rng = g_rng * 1103515245u + 12345u;
    return (g_rng >> 8) % n;
}

/* Ordinary events and the five reserved events, as many reserved types as the margin was sized for. */
static const uint16_t k_types[] = {
    AC_EV_CONN_CLOSED, AC_EV_AUDIO_PROGRESS, AC_EV_AUDIO_METADATA, AC_EV_CLIENT_CONNECTED,
    AC_EV_PIN_SHOWN,   AC_EV_PIN_CLEARED,    AC_EV_CLIENT_PAIRED,  AC_EV_VIDEO_STOPPED,  AC_EV_AUDIO_STOPPED,
};
#define N_TYPES (sizeof(k_types) / sizeof(k_types[0]))

/*
 * Pin (passes): over random histories with those types only (limit 2 to 40, any reserve, pops between
 * pushes, bursts of one type), the margin never fills (the "oldest goes" fallback is unreachable: at most
 * AC_QUEUE_MARGIN reserved types), the queue never holds more than max(limit, AC_QUEUE_MARGIN) entries (memory
 * stays bounded), a pushed reserved entry is always queued, a pushed ordinary event never lands past
 * limit - reserved, FIFO order holds across margin use and wrap-around, and pop after margin use returns the
 * entries in push order with the drop counter accounting for every one.
 */
static void margin_bounds_hold_over_random_histories(void) {
    for (uint32_t seed = 1; seed <= 3000; seed++) {
        g_rng = seed;
        uint32_t limit = 2 + rnd(39);
        uint32_t reserved = 1 + rnd(limit - 1);
        ac_queue q;
        CHECK(ac_queue_init(&q, limit, reserved));
        CHECK_INT(q.capacity, limit + AC_QUEUE_MARGIN);
        uint32_t bound = limit > AC_QUEUE_MARGIN ? limit : AC_QUEUE_MARGIN;
        uint64_t pushed = 0, popped = 0;
        int32_t last_popped = -1;
        for (int step = 0; step < 600; step++) {
            uint32_t r = rnd(8);
            if (r == 0 && q.count > 0) {
                uint32_t n = 1 + rnd(q.count);
                for (uint32_t k = 0; k < n; k++) {
                    ac_event out;
                    CHECK(ac_queue_pop(&q, &out));
                    ac_queue_done(&q);
                    CHECK(out.i1 > last_popped);
                    last_popped = out.i1;
                    popped++;
                }
            } else {
                uint16_t type = k_types[rnd(N_TYPES)];
                uint32_t burst = r == 1 ? 1 + rnd(20) : 1;
                for (uint32_t k = 0; k < burst; k++) {
                    uint32_t before = q.count;
                    ac_event e = ev(type, step * 32 + (int32_t) k);
                    bool queued = ac_queue_push(&q, &e);
                    pushed++;
                    if (ac_event_is_reserved(type)) {
                        CHECK(queued);
                    }
                    if (!ac_event_is_reserved(type) && queued) {
                        CHECK(before < limit - reserved);
                    }
                    CHECK(q.count < q.capacity); /* the margin never fills with those types */
                    CHECK(q.count <= bound);
                }
            }
            for (uint32_t i = 1; i < q.count; i++) {
                CHECK(at(&q, i)->i1 > at(&q, i - 1)->i1);
            }
            CHECK(pushed == popped + q.count + q.dropped);
        }
        /* Drain: every survivor comes out in order, then the queue is empty. */
        while (q.count > 0) {
            ac_event out;
            CHECK(ac_queue_pop(&q, &out));
            ac_queue_done(&q);
            CHECK(out.i1 > last_popped);
            last_popped = out.i1;
        }
        ac_queue_destroy(&q);
    }
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"init_refuses_a_capacity_the_margin_wraps", init_refuses_a_capacity_the_margin_wraps},
        {"margin_bounds_hold_over_random_histories", margin_bounds_hold_over_random_histories},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
