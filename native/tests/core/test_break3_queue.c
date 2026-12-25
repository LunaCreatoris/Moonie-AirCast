/*
 * Moonie AirCast breaker, round 3: the full event queue after the round 2 fix of make_room (ac_queue.c). Each case
 * states the expected behaviour; a failing case is a reproduction of a hole, not a description of the current code.
 *
 * The invariant under attack is the one ac_queue.h gives for the reserved entries: "the newest of each of those
 * types always stays", so the platform ends in the right state, plus FIFO order and a drop counter that accounts
 * for every entry pushed.
 */
#include "ac_queue.h"
#include "check.h"

static ac_event ev(uint16_t type, int32_t seq) {
    ac_event e;
    memset(&e, 0, sizeof(e));
    e.type = type;
    e.version = AC_EVENT_VERSION;
    e.i1 = seq; /* push order, to check FIFO order and who was evicted */
    return e;
}

static void push(ac_queue *q, uint16_t type, int32_t seq) {
    ac_event e = ev(type, seq);
    (void) ac_queue_push(q, &e);
}

/* The entry at logical index i (0 = oldest), read in place: the tests are single-threaded. */
static const ac_event *at(ac_queue *q, uint32_t i) {
    return &q->items[(q->head + i) % q->capacity];
}

static bool holds(ac_queue *q, uint16_t type) {
    for (uint32_t i = 0; i < q->count; i++) {
        if (at(q, i)->type == type) {
            return true;
        }
    }
    return false;
}

/*
 * Expected (ac_queue.h): the newest STOPPED event always stays. Observed: a reserved entry pushed into a queue that
 * holds only other reserved types, none of its own type and no PIN_SHOWN to replace, falls through to "the oldest
 * entry" (make_room, `return 0`) and evicts it even when it is the only one of its type. Here the only
 * AUDIO_STOPPED goes for a PIN_SHOWN: the platform never learns that the audio ended and keeps showing it: an audio
 * session ends while the event sink is slow, other reserved events fill the queue, then an unpaired client asks
 * for a PIN.
 */
static void only_stopped_of_its_type_survives_a_pin(void) {
    ac_queue q;
    CHECK(ac_queue_init(&q, 4, 1));
    push(&q, AC_EV_AUDIO_STOPPED, 0);
    push(&q, AC_EV_PIN_CLEARED, 1);
    push(&q, AC_EV_CLIENT_PAIRED, 2);
    push(&q, AC_EV_VIDEO_STOPPED, 3);
    CHECK_INT(ac_queue_count(&q), 4);
    push(&q, AC_EV_PIN_SHOWN, 4);
    CHECK(holds(&q, AC_EV_AUDIO_STOPPED));
    ac_queue_destroy(&q);
}

/* ---- Randomized property test -------------------------------------------------------------------------- */

static uint32_t g_rng;

static uint32_t rnd(uint32_t n) {
    g_rng = g_rng * 1103515245u + 12345u;
    return (g_rng >> 8) % n;
}

static const uint16_t k_types[] = {
    AC_EV_CONN_CLOSED, AC_EV_AUDIO_PROGRESS, AC_EV_AUDIO_METADATA, AC_EV_CLIENT_CONNECTED, /* ordinary */
    AC_EV_PIN_SHOWN,   AC_EV_PIN_CLEARED,    AC_EV_CLIENT_PAIRED,  AC_EV_VIDEO_STOPPED,  AC_EV_AUDIO_STOPPED,
};
#define N_TYPES (sizeof(k_types) / sizeof(k_types[0]))

/* The newest pushed entry of a STOPPED or pairing type must still be queued (or already popped). */
static bool must_stay(uint16_t type) {
    return type == AC_EV_PIN_CLEARED || type == AC_EV_CLIENT_PAIRED || type == AC_EV_VIDEO_STOPPED ||
           type == AC_EV_AUDIO_STOPPED;
}

/* Runs one random history; returns the first step where an invariant broke, or -1. */
static int run_history(uint32_t seed, int steps, const char **broken) {
    g_rng = seed;
    uint32_t capacity = 3 + rnd(8);
    uint32_t reserved = 1 + rnd(capacity - 1);
    ac_queue q;
    CHECK(ac_queue_init(&q, capacity, reserved));
    int32_t newest[N_TYPES];
    for (size_t t = 0; t < N_TYPES; t++) {
        newest[t] = -1;
    }
    uint64_t pushed = 0, popped = 0;
    int32_t last_popped = -1;
    int failed = -1;
    for (int step = 0; step < steps && failed < 0; step++) {
        if (rnd(4) == 0 && q.count > 0) {
            ac_event out;
            CHECK(ac_queue_pop(&q, &out));
            ac_queue_done(&q);
            CHECK(out.i1 > last_popped);
            last_popped = out.i1;
            popped++;
        } else {
            size_t t = rnd(N_TYPES);
            push(&q, k_types[t], step);
            newest[t] = step;
            pushed++;
        }
        /* FIFO: the survivors are in push order. */
        for (uint32_t i = 1; i < q.count; i++) {
            if (at(&q, i)->i1 <= at(&q, i - 1)->i1) {
                failed = step;
                *broken = "order";
            }
        }
        /* Every entry pushed is queued, popped or counted as dropped, exactly once. */
        if (pushed != popped + q.count + q.dropped) {
            failed = step;
            *broken = "count";
        }
        /* The newest entry of each must-stay type is still there once pushed and not yet popped. */
        for (size_t t = 0; t < N_TYPES; t++) {
            if (!must_stay(k_types[t]) || newest[t] <= last_popped) {
                continue;
            }
            bool found = false;
            for (uint32_t i = 0; i < q.count; i++) {
                found = found || at(&q, i)->i1 == newest[t];
            }
            if (!found) {
                failed = step;
                *broken = "newest STOPPED or pairing lost";
            }
        }
    }
    ac_queue_destroy(&q);
    return failed;
}

/*
 * Expected: over random histories (capacity 3 to 10, any reserve, every entry kind, pops between pushes), FIFO
 * order holds, the drop counter accounts for every entry, and the newest STOPPED, PIN_CLEARED and CLIENT_PAIRED
 * are never lost. Observed: the "newest ... lost" invariant breaks (the fallback of make_room, see
 * only_stopped_of_its_type_survives_a_pin); the first failing seed is printed.
 */
static void random_histories_keep_the_invariants(void) {
    int failures = 0, order = 0, count = 0;
    for (uint32_t seed = 1; seed <= 2000; seed++) {
        const char *broken = NULL;
        int step = run_history(seed, 300, &broken);
        if (step >= 0) {
            if (failures == 0) {
                fprintf(stderr, "seed %u: %s at step %d\n", seed, broken, step);
            }
            failures++;
            order += !strcmp(broken, "order");
            count += !strcmp(broken, "count");
        }
    }
    fprintf(stderr, "%d of 2000 histories broke an invariant (order %d, count %d)\n", failures, order, count);
    CHECK_INT(failures, 0);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"only_stopped_of_its_type_survives_a_pin", only_stopped_of_its_type_survives_a_pin},
        {"random_histories_keep_the_invariants", random_histories_keep_the_invariants},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
