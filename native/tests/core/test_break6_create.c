/*
 * Moonie AirCast breaker, round 6: the round 5 order of ac_create_ex (option checks, queue, locks, dispatcher,
 * then the file store, then the ticker) and the code a local Cancel leaves behind. Thread creation fails on demand
 * through the linker's --wrap=pthread_create (set for this test only in tests/core/CMakeLists.txt). Each case
 * states the expected behaviour; a failing case is a reproduction of a hole, not a description of the current
 * code. A "Pin (passes)" case records an angle that found nothing.
 */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/stat.h>

#include "check.h"
#include "fakes.h"

/* ---- pthread_create on demand ------------------------------------------------------------------------- */

int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*fn)(void *), void *arg);
int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*fn)(void *), void *arg);

static int g_calls;     /* pthread_create calls since arm_thread_failure */
static int g_fail_call; /* the call that fails (1 = the first), 0 = none */

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*fn)(void *), void *arg) {
    int n = __atomic_add_fetch(&g_calls, 1, __ATOMIC_SEQ_CST);
    if (n == __atomic_load_n(&g_fail_call, __ATOMIC_SEQ_CST)) {
        return EAGAIN;
    }
    return __real_pthread_create(thread, attr, fn, arg);
}

/* The nth pthread_create from now on fails with EAGAIN; 0 disarms. */
static void arm_thread_failure(int nth) {
    __atomic_store_n(&g_calls, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_fail_call, nth, __ATOMIC_SEQ_CST);
}

/* ---- Helpers ------------------------------------------------------------------------------------------ */

/* Thread 1 of ac_create_ex is the dispatcher, thread 2 the ticker (when not disabled). */
static ac_engine *create(world *w, bool ticker) {
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.backend = &w->backend;
    o.clock = &w->clock;
    o.rng = &w->rng;
    o.ns_clock = &w->ns_clock;
    o.no_ticker = !ticker;
    return ac_create_ex(&w->config, &w->ports, &o);
}

static void write_junk_store(const world *w) {
    FILE *f = fopen(w->store_path, "wb");
    CHECK(f);
    fputs("junk\n", f);
    fclose(f);
}

/* Whether the store file still holds the junk written by write_junk_store, and nothing was set aside. */
static bool junk_store_untouched(const world *w) {
    char aside[600];
    snprintf(aside, sizeof(aside), "%s.corrupt", w->store_path);
    struct stat st;
    if (stat(aside, &st) == 0) {
        return false;
    }
    FILE *f = fopen(w->store_path, "rb");
    if (!f) {
        return false;
    }
    char line[32] = {0};
    bool same = fgets(line, sizeof(line), f) != NULL && strcmp(line, "junk\n") == 0;
    fclose(f);
    return same;
}

/* Events recorded by the sink, read without the engine (it may be gone). */
static int recorded(world *w, uint16_t type) {
    pthread_mutex_lock(&w->mu);
    int n = 0;
    for (int i = 0; i < w->event_count; i++) {
        if (w->events[i].type == type) {
            n++;
        }
    }
    pthread_mutex_unlock(&w->mu);
    return n;
}

/* ---- ac_create_ex failure at each step --------------------------------------------------------------- */

/*
 * Pin (passes): the dispatcher cannot start. ac_create_ex returns NULL, the unreadable store is not set aside
 * (it is opened after the dispatcher), nothing leaks (ASan build) and no thread is left behind.
 */
static void dispatcher_failure_leaves_the_store_in_place(void) {
    world w;
    world_init(&w);
    write_junk_store(&w);
    arm_thread_failure(1);
    ac_engine *e = create(&w, true);
    arm_thread_failure(0);
    CHECK(e == NULL);
    CHECK(junk_store_untouched(&w));
    CHECK_INT(recorded(&w, AC_EV_ERROR), 0);
    remove_tree(w.dir);
}

/*
 * HOLE (low). The ticker cannot start. ac_create_ex ignores it and hands out an engine without its ticker, and
 * says nothing: no AC_EV_ERROR, no NULL. That engine never runs ac_engine_tick on its own, so a PIN on screen
 * never expires (no PIN_CLEARED: since round 5 the app keeps a code until PIN_CLEARED, so the prompt stays on the
 * TV at 0 s and the lib accepts the code for as long as the engine runs), and the stream watchdog and the audio
 * housekeeping never run either. Expected: a create that cannot start the ticker fails (NULL) or reports
 * it (AC_EV_ERROR). Round 5's comment says every step that can fail comes before the store is opened; the ticker
 * comes after it, so a NULL here must also leave an unreadable store in place (second half).
 */
static void ticker_failure_is_not_silent(void) {
    world w;
    world_init(&w);
    arm_thread_failure(2);
    ac_engine *e = create(&w, true);
    arm_thread_failure(0);
    if (e) {
        ac_engine_flush_events(e);
    }
    int errors = recorded(&w, AC_EV_ERROR);
    if (e && errors == 0) {
        fprintf(stderr, "ticker could not start: ac_create_ex returned an engine and reported nothing\n");
    }
    CHECK(e == NULL || errors >= 1);
    ac_destroy(e);
    remove_tree(w.dir);

    world_init(&w);
    write_junk_store(&w);
    arm_thread_failure(2);
    e = create(&w, true);
    arm_thread_failure(0);
    if (!e) {
        CHECK(junk_store_untouched(&w)); /* a refused create never sets the store aside */
    }
    ac_destroy(e);
    remove_tree(w.dir);
}

/*
 * Pin (passes): destroy right after create, with an unreadable store and the ticker running: the AC_EV_ERROR that
 * reports the store set aside reaches the sink exactly once before ac_destroy returns.
 */
static void destroy_right_after_create_delivers_the_error_once(void) {
    for (int round = 0; round < 50; round++) {
        world w;
        world_init(&w);
        write_junk_store(&w);
        ac_engine *e = create(&w, true);
        CHECK(e != NULL);
        ac_destroy(e);
        CHECK_INT(recorded(&w, AC_EV_ERROR), 1);
        remove_tree(w.dir);
    }
}

/*
 * Pin (passes): destroy right after create, nothing else: no event, no leak, every thread joined (TSan build).
 */
static void destroy_right_after_create_is_clean(void) {
    for (int round = 0; round < 50; round++) {
        world w;
        world_init(&w);
        ac_engine *e = create(&w, round % 2 == 0);
        CHECK(e != NULL);
        ac_destroy(e);
        pthread_mutex_lock(&w.mu);
        CHECK_INT(w.event_count, 0);
        pthread_mutex_unlock(&w.mu);
        remove_tree(w.dir);
    }
}

/* ---- A code the user cancelled ------------------------------------------------------------------------ */

/*
 * HOLE (medium, security). The user presses Cancel on a PIN prompt and no client streams: the app ends the prompt
 * and calls ac_disconnect (RealEngine.disconnect). The native engine drops the connections but keeps the code:
 * pin.shown stays true and the lib keeps the code (backend set_pin is not called), so for the rest of its
 * lifetime (up to AC_PIN_LIFETIME_MS) the code the user cancelled, which anyone in the room may have read on the
 * TV, still pairs a new device, while the screen says nothing is pending. There is no other native call that
 * clears a code (ac_engine has no PIN-clear entry point), so Cancel cannot do it any other way. A Mac closing its
 * own connection keeps the code (pin_flow_through_the_engine), but a local disconnect is the user's refusal.
 * Expected: ac_disconnect with a code shown clears it (PIN_CLEARED, the lib holds no code).
 */
static void cancel_clears_the_code(void) {
    world w;
    world_init(&w);
    ac_engine *e = world_engine(&w, false);
    CHECK_INT(ac_start(e), AC_OK);
    world_connect(&w);
    w.cb.display_pin(w.cb.cls, "x");
    CHECK_INT(world_count(&w, e, AC_EV_PIN_SHOWN), 1);
    int32_t shown = world_last(&w, e, AC_EV_PIN_SHOWN)->i0;
    CHECK_INT(w.pin_code, shown);
    world_disconnect(&w); /* the Mac hangs up before its prompt, as it does */
    CHECK_INT(w.pin_code, shown);

    CHECK_INT(ac_disconnect(e, AC_SESSION_NONE), AC_OK); /* the user's Cancel */
    if (w.pin_code == shown) {
        fprintf(stderr, "after Cancel the lib still accepts the code %d\n", shown);
    }
    CHECK_INT(w.pin_code, -1);
    CHECK_INT(world_count(&w, e, AC_EV_PIN_CLEARED), 1);
    world_done(&w, e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"dispatcher_failure_leaves_the_store_in_place", dispatcher_failure_leaves_the_store_in_place},
        {"ticker_failure_is_not_silent", ticker_failure_is_not_silent},
        {"destroy_right_after_create_delivers_the_error_once", destroy_right_after_create_delivers_the_error_once},
        {"destroy_right_after_create_is_clean", destroy_right_after_create_is_clean},
        {"cancel_clears_the_code", cancel_clears_the_code},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
