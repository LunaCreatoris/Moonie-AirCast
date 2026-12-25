/*
 * Access mode PIN end to end: the engine over the real UxPlay lib/ (with native/patches) on 127.0.0.1, and a
 * client written with OpenSSL (tests/lib/pair_client.c) that pairs the way a Mac does:
 *   pair-pin-start (the engine shows its code), pair-setup-pin with that code on a new connection, pair-verify
 *   with the key it just paired, SETUP: admitted, paired and stored, the code taken off the screen;
 *   later, on a new connection, pair-verify with the stored key and SETUP: admitted with no code at all;
 *   a client with a key nobody paired: pair-verify gets no answer and SETUP is refused.
 */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <unistd.h>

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

static void pairs_then_returns_without_a_pin(void) {
    start_pin_engine();
    unsigned char receiver_pk[32];
    CHECK(pair_client_server_key(g_port, receiver_pk));
    EVP_PKEY *key = pair_client_new_key();

    /* First time: the code on screen, typed on a new connection. */
    CHECK_INT(pair_client_post_empty(g_port, "/pair-pin-start"), 200);
    const ac_event *shown = wait_event(AC_EV_PIN_SHOWN, 1);
    CHECK(shown);
    char pin[8];
    snprintf(pin, sizeof(pin), "%04d", (int) shown->i0);
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    pair_client_setup s = pair_client_setup_pin(fd, "AA:BB:CC:DD:EE:01", pin, key, receiver_pk);
    CHECK_INT(s.proof_status, 200);
    CHECK_INT(s.key_status, 200);
    CHECK(s.server_key_ok);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 0); /* on screen until the pairing is complete */
    pair_client_verify v = pair_client_verify_key(fd, key);
    CHECK(pair_client_verified(&v));
    CHECK(pair_client_setup_session(fd, "AA:BB:CC:DD:EE:01", "Ann's Mac") != 401);
    CHECK(wait_event(AC_EV_CLIENT_CONNECTED, 1));
    const ac_event *paired = wait_event(AC_EV_CLIENT_PAIRED, 1);
    CHECK(paired);
    CHECK_STR(paired->s1, "AA:BB:CC:DD:EE:01");
    CHECK(wait_event(AC_EV_PIN_CLEARED, 1));
    close(fd);

    /* Later: the stored key is enough, no code. */
    fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    v = pair_client_verify_key(fd, key);
    CHECK(pair_client_verified(&v));
    CHECK(pair_client_setup_session(fd, "AA:BB:CC:DD:EE:01", "Ann's Mac") != 401);
    CHECK(wait_event(AC_EV_CLIENT_CONNECTED, 2));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_SHOWN), 1);
    close(fd);

    /* A key nobody paired, claiming the paired device id: no session. */
    EVP_PKEY *other = pair_client_new_key();
    fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    v = pair_client_verify_key(fd, other);
    CHECK(!pair_client_verified(&v));
    CHECK_INT(pair_client_setup_session(fd, "AA:BB:CC:DD:EE:01", "Ann's Mac"), 401);
    close(fd);
    ac_engine_flush_events(g_e);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 2);
    EVP_PKEY_free(other);
    EVP_PKEY_free(key);
    world_done(&g_w, g_e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"pairs_then_returns_without_a_pin", pairs_then_returns_without_a_pin},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
