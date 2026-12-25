/*
 * Moonie AirCast breaker, round 7: the user's Cancel (ac_pin_cancel) against a pairing already in flight, over the
 * real UxPlay lib/ on 127.0.0.1 with the OpenSSL client of tests/lib/pair_client.c. Each case states the expected
 * behaviour; a failing case is a reproduction of a hole, not a description of the current code. A "Pin (passes)"
 * case records an angle that found nothing.
 */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <unistd.h>

#include "ac_pin.h"
#include "check.h"
#include "fakes.h"
#include "pair_client.h"
#include "uxplay_harness.h"

static world g_w;
static ac_engine *g_e;
static uint16_t g_port;

static const ac_event *wait_event(uint16_t type, int count) {
    for (int i = 0; i < 300; i++) {
        if (world_count(&g_w, g_e, type) >= count) {
            return world_last(&g_w, g_e, type);
        }
        usleep(10000);
    }
    return NULL;
}

static void start_pin_engine(void) {
    signal(SIGPIPE, SIG_IGN);
    world_init(&g_w);
    memset(g_w.config.ports, 0, sizeof(g_w.config.ports)); /* system-chosen: tests run in parallel */
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.clock = &g_w.clock; /* default backend: UxPlay */
    o.rng = &g_w.rng;
    o.no_ticker = true;
    g_e = ac_create_ex(&g_w.config, &g_w.ports, &o);
    CHECK(g_e);
    CHECK_INT(ac_start(g_e), AC_OK);
    const ac_event *started = world_last(&g_w, g_e, AC_EV_STARTED);
    CHECK(started && started->i0 > 0);
    g_port = (uint16_t) started->i0;
}

/*
 * HOLE (medium, security). The lib checks the typed code at pair-setup-pin, but the engine only records the
 * pairing at SETUP (ac_core_register_client), a few round trips later (pair-verify, then SETUP), and the code stays
 * on screen in between (test_pin_e2e: "on screen until the pairing is complete"). A user who presses Cancel in that
 * window (ac_pin_cancel: "the code stops pairing at once") does not stop it: SETUP still stores the device as
 * paired and emits CLIENT_PAIRED, with the code the user refused. ac_core_register_client never asks whether the
 * code that the lib checked is still the one on screen (after the Cancel, pin.shown is false and ac_pin_paired
 * returns AC_PIN_NONE). The same window exists for a code that expires (ac_pin_tick) between proof and SETUP.
 * Expected: a pairing whose code was cancelled before the engine recorded it is not stored (no CLIENT_PAIRED, the
 * key is not known on the next pair-verify).
 */
static void cancel_after_the_proof_does_not_pair(void) {
    start_pin_engine();
    unsigned char receiver_pk[32];
    CHECK(pair_client_server_key(g_port, receiver_pk));
    EVP_PKEY *key = pair_client_new_key();

    CHECK_INT(pair_client_post_empty(g_port, "/pair-pin-start"), 200);
    const ac_event *shown = wait_event(AC_EV_PIN_SHOWN, 1);
    CHECK(shown);
    char pin[8];
    snprintf(pin, sizeof(pin), "%04d", (int) shown->i0);
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    pair_client_setup s = pair_client_setup_pin(fd, "AA:BB:CC:DD:EE:07", pin, key, receiver_pk);
    CHECK_INT(s.proof_status, 200);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 0); /* the code is still on screen */

    CHECK_INT(ac_pin_cancel(g_e), AC_OK); /* the user refuses the code while the client finishes */
    CHECK(wait_event(AC_EV_PIN_CLEARED, 1));

    pair_client_verify v = pair_client_verify_key(fd, key);
    (void) pair_client_verified(&v);
    (void) pair_client_setup_session(fd, "AA:BB:CC:DD:EE:07", "Ann's Mac");
    close(fd);
    ac_engine_flush_events(g_e);
    int paired = world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED);
    if (paired > 0) {
        fprintf(stderr, "the code the user cancelled still paired the device\n");
    }
    CHECK_INT(paired, 0);

    /* and the key is not known afterwards */
    fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    v = pair_client_verify_key(fd, key);
    CHECK(!pair_client_verified(&v));
    close(fd);
    EVP_PKEY_free(key);
    world_done(&g_w, g_e);
}

/*
 * Proves the shown code on a new connection; returns the connection, with the key in *key. The code is still on
 * screen afterwards (the engine learns of the pairing only at SETUP).
 */
static int prove_shown_code(const char *device_id, EVP_PKEY **key) {
    unsigned char receiver_pk[32];
    CHECK(pair_client_server_key(g_port, receiver_pk));
    *key = pair_client_new_key();
    CHECK_INT(pair_client_post_empty(g_port, "/pair-pin-start"), 200);
    const ac_event *shown = wait_event(AC_EV_PIN_SHOWN, 1);
    CHECK(shown);
    char pin[8];
    snprintf(pin, sizeof(pin), "%04d", (int) shown->i0);
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    pair_client_setup s = pair_client_setup_pin(fd, device_id, pin, *key, receiver_pk);
    CHECK_INT(s.proof_status, 200);
    return fd;
}

/* Finishes the pairing on fd (pair-verify, then SETUP) and returns how many CLIENT_PAIRED were emitted. */
static int finish_pairing(int fd, EVP_PKEY *key, const char *device_id) {
    pair_client_verify v = pair_client_verify_key(fd, key);
    (void) pair_client_verified(&v);
    (void) pair_client_setup_session(fd, device_id, "Ann's Mac");
    close(fd);
    ac_engine_flush_events(g_e);
    return world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED);
}

static bool key_is_paired(EVP_PKEY *key) {
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    pair_client_verify v = pair_client_verify_key(fd, key);
    bool ok = pair_client_verified(&v);
    close(fd);
    return ok;
}

/*
 * The expiry variant of the hole above: the code is proved, then expires (ac_pin_tick) and the grace for a proof
 * in flight runs out before SETUP comes. Expected: no pairing stored, no CLIENT_PAIRED.
 */
static void expiry_after_the_proof_does_not_pair(void) {
    start_pin_engine();
    EVP_PKEY *key = NULL;
    int fd = prove_shown_code("AA:BB:CC:DD:EE:09", &key);
    world_advance_ms(&g_w, AC_PIN_LIFETIME_MS);
    ac_engine_tick(g_e);
    CHECK(wait_event(AC_EV_PIN_CLEARED, 1));
    world_advance_ms(&g_w, AC_PIN_PROOF_GRACE_MS);
    ac_engine_tick(g_e);
    CHECK_INT(finish_pairing(fd, key, "AA:BB:CC:DD:EE:09"), 0);
    CHECK(!key_is_paired(key));
    EVP_PKEY_free(key);
    world_done(&g_w, g_e);
}

/*
 * A right code entered just before it expires still pairs when SETUP follows promptly: the lib checked it while it
 * was on screen, and the client's last round trips land within AC_PIN_PROOF_GRACE_MS of the expiry.
 */
static void proof_just_before_expiry_pairs_within_the_grace(void) {
    start_pin_engine();
    EVP_PKEY *key = NULL;
    int fd = prove_shown_code("AA:BB:CC:DD:EE:0A", &key);
    world_advance_ms(&g_w, AC_PIN_LIFETIME_MS);
    ac_engine_tick(g_e);
    CHECK(wait_event(AC_EV_PIN_CLEARED, 1));
    world_advance_ms(&g_w, AC_PIN_PROOF_GRACE_MS - 1);
    ac_engine_tick(g_e);
    CHECK_INT(finish_pairing(fd, key, "AA:BB:CC:DD:EE:0A"), 1);
    CHECK(key_is_paired(key));
    EVP_PKEY_free(key);
    world_done(&g_w, g_e);
}

/* The normal path: right code, then SETUP, pairs once and the key is known afterwards. */
static void proof_then_setup_pairs(void) {
    start_pin_engine();
    EVP_PKEY *key = NULL;
    int fd = prove_shown_code("AA:BB:CC:DD:EE:0B", &key);
    CHECK_INT(finish_pairing(fd, key, "AA:BB:CC:DD:EE:0B"), 1);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 1);
    CHECK(key_is_paired(key));
    EVP_PKEY_free(key);
    world_done(&g_w, g_e);
}

/* A Cancel after the code expired (within the grace) voids the proof in flight too: the user refused it. */
static void cancel_within_the_grace_does_not_pair(void) {
    start_pin_engine();
    EVP_PKEY *key = NULL;
    int fd = prove_shown_code("AA:BB:CC:DD:EE:0C", &key);
    world_advance_ms(&g_w, AC_PIN_LIFETIME_MS);
    ac_engine_tick(g_e);
    CHECK(wait_event(AC_EV_PIN_CLEARED, 1));
    CHECK_INT(ac_pin_cancel(g_e), AC_OK);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 1); /* nothing on screen: no second clear */
    CHECK_INT(finish_pairing(fd, key, "AA:BB:CC:DD:EE:0C"), 0);
    CHECK(!key_is_paired(key));
    EVP_PKEY_free(key);
    world_done(&g_w, g_e);
}

/*
 * Pin (passes): a Cancel before the client sends its pair-setup-pin. The lib holds no code any more, so neither the
 * cancelled code nor the new code drawn by the Cancel (not shown, not given to the lib) pairs.
 */
static void cancel_before_the_proof_refuses_both_codes(void) {
    start_pin_engine();
    unsigned char receiver_pk[32];
    CHECK(pair_client_server_key(g_port, receiver_pk));
    EVP_PKEY *key = pair_client_new_key();

    CHECK_INT(pair_client_post_empty(g_port, "/pair-pin-start"), 200);
    const ac_event *shown = wait_event(AC_EV_PIN_SHOWN, 1);
    CHECK(shown);
    char pin[8];
    snprintf(pin, sizeof(pin), "%04d", (int) shown->i0);
    CHECK_INT(ac_pin_cancel(g_e), AC_OK);
    CHECK_INT(ac_pin_cancel(g_e), AC_OK); /* twice */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 1);

    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    pair_client_setup s = pair_client_setup_pin(fd, "AA:BB:CC:DD:EE:08", pin, key, receiver_pk);
    CHECK(s.proof_status != 200);
    close(fd);

    for (int code = 0; code < 10000; code += 1111) { /* any code: the lib holds none */
        snprintf(pin, sizeof(pin), "%04d", code);
        fd = uxplay_harness_connect(g_port);
        CHECK(fd >= 0);
        s = pair_client_setup_pin(fd, "AA:BB:CC:DD:EE:08", pin, key, receiver_pk);
        CHECK(s.proof_status != 200);
        close(fd);
    }
    ac_engine_flush_events(g_e);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 0);
    EVP_PKEY_free(key);
    world_done(&g_w, g_e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"cancel_after_the_proof_does_not_pair", cancel_after_the_proof_does_not_pair},
        {"cancel_before_the_proof_refuses_both_codes", cancel_before_the_proof_refuses_both_codes},
        {"expiry_after_the_proof_does_not_pair", expiry_after_the_proof_does_not_pair},
        {"proof_just_before_expiry_pairs_within_the_grace", proof_just_before_expiry_pairs_within_the_grace},
        {"proof_then_setup_pairs", proof_then_setup_pairs},
        {"cancel_within_the_grace_does_not_pair", cancel_within_the_grace_does_not_pair},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
