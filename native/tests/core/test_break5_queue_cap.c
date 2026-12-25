/*
 * Moonie AirCast breaker, round 5: the bound AC_QUEUE_CAPACITY_MAX that round 4 added to ac_queue_init, and how
 * ac_create_ex derives the queue from ac_engine_options.queue_capacity (0, 1, below the reserve, the bound, one
 * past it). Each case states the expected behaviour; a failing case is a reproduction of a hole, not a description
 * of the current code. A "Pin (passes)" case records an angle that found nothing.
 */
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>

#include "ac_queue.h"
#include "check.h"
#include "fakes.h"

static ac_event ev(uint16_t type, int32_t seq) {
    ac_event e;
    memset(&e, 0, sizeof(e));
    e.type = type;
    e.version = AC_EVENT_VERSION;
    e.i1 = seq;
    return e;
}

/* ---- The queue alone -------------------------------------------------------------------------------------- */

/*
 * Pin (passes): the bound itself is accepted and works end to end: a ring of AC_QUEUE_CAPACITY_MAX +
 * AC_QUEUE_MARGIN slots, ordinary events up to limit - reserved, reserved entries up to the limit, then the margin
 * for the newest of each reserved type, and pops in push order across the whole ring.
 */
static void init_at_the_bound_works(void) {
    ac_queue q;
    CHECK(ac_queue_init(&q, AC_QUEUE_CAPACITY_MAX, AC_QUEUE_RESERVED));
    CHECK_INT(q.limit, AC_QUEUE_CAPACITY_MAX);
    CHECK_INT(q.capacity, AC_QUEUE_CAPACITY_MAX + AC_QUEUE_MARGIN);
    int32_t seq = 0;
    for (uint32_t i = 0; i < AC_QUEUE_CAPACITY_MAX - AC_QUEUE_RESERVED; i++) {
        ac_event e = ev(AC_EV_CONN_CLOSED, seq++);
        CHECK(ac_queue_push(&q, &e));
    }
    ac_event extra = ev(AC_EV_CONN_CLOSED, 999999);
    CHECK(!ac_queue_push(&q, &extra)); /* ordinary room is limit - reserved */
    for (uint32_t i = 0; i < AC_QUEUE_RESERVED; i++) {
        ac_event e = ev(AC_EV_VIDEO_STOPPED, seq++);
        CHECK(ac_queue_push(&q, &e));
    }
    CHECK_INT(ac_queue_count(&q), AC_QUEUE_CAPACITY_MAX);
    /* Full: a new reserved entry evicts the oldest ordinary event, the count stays at the limit. */
    ac_event pin = ev(AC_EV_PIN_SHOWN, seq++);
    CHECK(ac_queue_push(&q, &pin));
    CHECK_INT(ac_queue_count(&q), AC_QUEUE_CAPACITY_MAX);
    int32_t last = -1;
    uint32_t n = 0;
    while (ac_queue_count(&q) > 0) {
        ac_event out;
        CHECK(ac_queue_pop(&q, &out));
        ac_queue_done(&q);
        CHECK(out.i1 > last);
        last = out.i1;
        n++;
    }
    CHECK_INT(n, AC_QUEUE_CAPACITY_MAX);
    ac_queue_destroy(&q);
}

/*
 * Pin (passes): one past the bound, and every value up to UINT32_MAX tried here, is refused before allocating; the
 * queue is left zeroed so ac_queue_destroy is a no-op, also twice.
 */
static void init_past_the_bound_refuses_and_leaves_a_zeroed_queue(void) {
    static const uint32_t capacities[] = {AC_QUEUE_CAPACITY_MAX + 1, AC_QUEUE_CAPACITY_MAX + AC_QUEUE_MARGIN,
                                          UINT32_MAX / 2, UINT32_MAX - AC_QUEUE_MARGIN, UINT32_MAX};
    for (size_t i = 0; i < sizeof(capacities) / sizeof(capacities[0]); i++) {
        ac_queue q;
        memset(&q, 0xA5, sizeof(q));
        CHECK(!ac_queue_init(&q, capacities[i], 1));
        CHECK(q.items == NULL);
        CHECK_INT(q.limit, 0);
        ac_queue_destroy(&q);
        ac_queue_destroy(&q);
    }
}

/*
 * Pin (passes): the other bounds of ac_queue_init: reserved 0, capacity equal to or below the reserve, the smallest
 * valid queue (2, 1) and the largest reserve the bound allows (MAX, MAX - 1, one ordinary slot).
 */
static void init_reserve_bounds(void) {
    ac_queue q;
    CHECK(!ac_queue_init(&q, 0, 0));
    CHECK(!ac_queue_init(&q, 1, 0));
    CHECK(!ac_queue_init(&q, 1, 1));
    CHECK(!ac_queue_init(&q, 16, 16));
    CHECK(!ac_queue_init(&q, 16, 17));
    CHECK(!ac_queue_init(&q, AC_QUEUE_CAPACITY_MAX, AC_QUEUE_CAPACITY_MAX));
    CHECK(!ac_queue_init(&q, AC_QUEUE_CAPACITY_MAX + 1, AC_QUEUE_CAPACITY_MAX));
    CHECK(ac_queue_init(&q, 2, 1));
    ac_queue_destroy(&q);
    CHECK(ac_queue_init(&q, AC_QUEUE_CAPACITY_MAX, AC_QUEUE_CAPACITY_MAX - 1));
    ac_event a = ev(AC_EV_CONN_CLOSED, 1), b = ev(AC_EV_CONN_CLOSED, 2);
    CHECK(ac_queue_push(&q, &a));
    CHECK(!ac_queue_push(&q, &b));
    ac_queue_destroy(&q);
}

/* ---- Through the engine ----------------------------------------------------------------------------------- */

static ac_engine *create_with_capacity(world *w, uint32_t capacity) {
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.backend = &w->backend;
    o.clock = &w->clock;
    o.rng = &w->rng;
    o.ns_clock = &w->ns_clock;
    o.no_ticker = true;
    o.queue_capacity = capacity;
    return ac_create_ex(&w->config, &w->ports, &o);
}

/*
 * Pin (passes): ac_create_ex with queue_capacity 0 (the default), 2 (the smallest), 16 and 17 (around the point
 * where the reserve leaves 1), 255, 256, 4095 and the bound give a working engine: it starts, its mDNS result
 * reaches the sink, and it stops and is destroyed cleanly (ASan and TSan builds check the leaks and the threads).
 */
static void engine_accepts_every_capacity_up_to_the_bound(void) {
    static const uint32_t capacities[] = {0, 2, 3, 16, 17, 32, 255, 256, 4095, AC_QUEUE_CAPACITY_MAX};
    for (size_t i = 0; i < sizeof(capacities) / sizeof(capacities[0]); i++) {
        world w;
        world_init(&w);
        ac_engine *e = create_with_capacity(&w, capacities[i]);
        if (!e) {
            fprintf(stderr, "queue_capacity %u: ac_create_ex returned NULL\n", capacities[i]);
        }
        CHECK(e != NULL);
        ac_raop_fill_callbacks(&w.cb, e);
        CHECK_INT(ac_start(e), AC_OK);
        ac_engine_flush_events(e);
        CHECK_INT(ac_engine_dropped_events(e), 0);
        world_done(&w, e);
    }
}

/*
 * Pin (passes): queue_capacity 1 (no room above the reserve of 1), one past the bound and UINT32_MAX make
 * ac_create_ex return NULL instead of falling back to the default or building a wrapped ring, with nothing leaked
 * (ASan build) and no thread left running.
 */
static void engine_refuses_a_capacity_outside_the_bounds(void) {
    static const uint32_t capacities[] = {1, AC_QUEUE_CAPACITY_MAX + 1, AC_QUEUE_CAPACITY_MAX + AC_QUEUE_MARGIN,
                                          UINT32_MAX - AC_QUEUE_MARGIN, UINT32_MAX};
    for (size_t i = 0; i < sizeof(capacities) / sizeof(capacities[0]); i++) {
        world w;
        world_init(&w);
        ac_engine *e = create_with_capacity(&w, capacities[i]);
        if (e) {
            fprintf(stderr, "queue_capacity %u: ac_create_ex gave an engine\n", capacities[i]);
        }
        CHECK(e == NULL);
        world_done(&w, NULL);
    }
}

static bool file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

/*
 * Expected: an ac_create_ex that fails changes nothing on disk, as any other refused argument does (an invalid
 * config is refused before the store is touched). Observed: ac_create_ex opens the built-in store before it builds
 * the queue, and ac_file_store_open sets an unreadable store file aside (renames it to <path>.corrupt and writes a
 * fresh empty one). A queue_capacity the round 4 bound now refuses (AC_QUEUE_CAPACITY_MAX + 1, or 1) then makes
 * ac_create_ex return NULL: the original file is gone from its path, a .corrupt copy and an empty store take its
 * place, and the AC_EV_ERROR that tells the UI the store was set aside is never emitted since no engine exists.
 * The next successful create sees a valid, empty store and reports nothing: the paired clients are silently lost
 * to the user (the .corrupt file is kept, but nothing points to it). The fix should validate the queue size (and
 * anything else that can fail without I/O) before opening the store, or build the queue first. Low severity:
 * queue_capacity is a test-only option (ac_engine_options); in production the same order applies only to an
 * out-of-memory failure of ac_queue_init or of pthread_create, which leaves the same silent set-aside.
 */
static void failed_create_leaves_an_unreadable_store_untouched(void) {
    static const uint32_t capacities[] = {1, AC_QUEUE_CAPACITY_MAX + 1};
    for (size_t i = 0; i < sizeof(capacities) / sizeof(capacities[0]); i++) {
        world w;
        world_init(&w);
        FILE *f = fopen(w.store_path, "wb");
        CHECK(f != NULL);
        fputs("garbage\nid\tkey\tname\t1\t0\t0\n", f);
        fclose(f);
        char aside[600];
        snprintf(aside, sizeof(aside), "%s.corrupt", w.store_path);

        ac_engine *e = create_with_capacity(&w, capacities[i]);
        CHECK(e == NULL);
        bool aside_made = file_exists(aside);
        if (aside_made) {
            fprintf(stderr, "queue_capacity %u: the failed create set the store aside to %s\n", capacities[i],
                    aside);
        }
        world_done(&w, NULL);
        CHECK(!aside_made);
    }
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"init_at_the_bound_works", init_at_the_bound_works},
        {"init_past_the_bound_refuses_and_leaves_a_zeroed_queue",
         init_past_the_bound_refuses_and_leaves_a_zeroed_queue},
        {"init_reserve_bounds", init_reserve_bounds},
        {"engine_accepts_every_capacity_up_to_the_bound", engine_accepts_every_capacity_up_to_the_bound},
        {"engine_refuses_a_capacity_outside_the_bounds", engine_refuses_a_capacity_outside_the_bounds},
        {"failed_create_leaves_an_unreadable_store_untouched", failed_create_leaves_an_unreadable_store_untouched},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
