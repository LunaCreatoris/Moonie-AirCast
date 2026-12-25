/*
 * Moonie AirCast breaker, round 2: pairing and admission after the audit fixes (native/patches 0006-0009, the
 * key-bound identity of ac_core_client_request, the CLIENT_REJECTED rate limit).
 *
 * Each case is one hole, written as the behaviour the receiver should have, so it fails until the hole is fixed.
 * Every case runs as its own CTest test (see CMakeLists.txt): a failing case does not hide the others.
 *
 *   unadmitted_connection_does_not_hold_the_receiver
 *       Takeover off: lib/ answers 409 to every new RTSP connection while another RTSP connection exists
 *       (raop.c conn_request, httpd_count_connection_type), and a connection counts as soon as it sends one
 *       request with a CSeq header, before any pairing. A stranger who sends one OPTIONS and keeps the socket
 *       open locks the owner's paired phone out, in PIN mode too.
 *   takeover_needs_an_admitted_client
 *       Takeover on (UxPlay nohold): the first CSeq request of a new connection drops every known connection
 *       (httpd_remove_known_connections) before any pairing or admission. In PIN mode a stranger who sends one
 *       OPTIONS cuts the owner's paired, admitted session.
 *   rejection_limit_holds_past_its_table
 *       The CLIENT_REJECTED rate limit (emit_rejected) keeps MAX_REJECT_SEEN (16) keys; a client replaying 17
 *       blocked keys in turn evicts each one before it comes back, so every replay is emitted again: the event
 *       queue floods, which the limit was meant to prevent. Public keys are sent in clear by every paired
 *       device in pair-verify step 1, so replaying them needs no secret.
 *   rejection_limit_holds_far_past_its_table
 *       The same with 24 blocked keys, over two quiet windows: whatever the number of keys, at most
 *       MAX_REJECT_SEEN + 1 (17) CLIENT_REJECTED per window.
 */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "check.h"
#include "fakes.h"
#include "pair_client.h"
#include "real_pin_seed.h"
#include "uxplay_harness.h"

static world g_w;
static ac_engine *g_e;
static uint16_t g_port;

static const char dev_owner[] = "AA:BB:CC:DD:EE:01";

/* ---- Engine over the real lib/ ------------------------------------------------------------------------- */

static void start_real(int32_t mode, bool takeover) {
    signal(SIGPIPE, SIG_IGN);
    world_init(&g_w);
    g_w.config.access_mode = mode;
    g_w.config.takeover = takeover;
    memset(g_w.config.ports, 0, sizeof(g_w.config.ports)); /* system-chosen: tests run in parallel */
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.clock = &g_w.clock; /* default backend: UxPlay */
    o.rng = &g_w.rng;
    o.no_ticker = true;
    o.ask_timeout_ms = 100;
    g_e = ac_create_ex(&g_w.config, &g_w.ports, &o);
    CHECK(g_e);
    CHECK_INT(ac_start(g_e), AC_OK);
    const ac_event *started = world_last(&g_w, g_e, AC_EV_STARTED);
    CHECK(started && started->i0 > 0);
    g_port = (uint16_t) started->i0;
}

static const ac_event *wait_event(uint16_t type, int count) {
    for (int i = 0; i < 300; i++) {
        if (world_count(&g_w, g_e, type) >= count) {
            return world_last(&g_w, g_e, type);
        }
        usleep(10000);
    }
    return NULL;
}

/* The owner's phone, paired earlier with key, opens its session: pair-verify, then SETUP. Returns its socket. */
static int owner_session(EVP_PKEY *key) {
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    pair_client_verify v = pair_client_verify_key(fd, key);
    CHECK(pair_client_verified(&v));
    CHECK(pair_client_setup_session(fd, dev_owner, "Owner's phone") != 401);
    CHECK(wait_event(AC_EV_CLIENT_CONNECTED, 1));
    return fd;
}

/* A stranger's first and only request: an RTSP OPTIONS, no pairing. Returns its socket, kept open. */
static int stranger_options(int *status) {
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    char *body = NULL;
    size_t len = 0;
    char type[64];
    *status = 0;
    if (uxplay_harness_exchange(fd, "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n\r\n", NULL, 0, status, &body, &len, type,
                                sizeof(type)) != 0) {
        *status = -1;
    }
    free(body);
    return fd;
}

/* ---- Cases --------------------------------------------------------------------------------------------- */

/*
 * PIN mode, takeover off. A stranger sends one OPTIONS (no pairing) and keeps its socket open. Then the owner's
 * paired phone connects. Expected: the phone pairs-verifies and gets its session (an unadmitted connection is not
 * "the connected client"). Observed: lib/ answers 409 Conflict to the phone's first request, for as long as the
 * stranger's socket stays open.
 */
static void unadmitted_connection_does_not_hold_the_receiver(void) {
    start_real(AC_ACCESS_PIN, false);
    EVP_PKEY *key = pair_client_new_key();
    real_pin_seed(&g_w, g_e, g_port, dev_owner, key, "Owner's phone");

    int status = 0;
    int stranger = stranger_options(&status);
    CHECK_INT(status, 200);

    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    pair_client_verify v = pair_client_verify_key(fd, key);
    CHECK_INT(v.step1_status, 200);
    CHECK(pair_client_verified(&v));
    CHECK(pair_client_setup_session(fd, dev_owner, "Owner's phone") != 401);
    CHECK(wait_event(AC_EV_CLIENT_CONNECTED, 1));

    close(fd);
    close(stranger);
    EVP_PKEY_free(key);
    world_done(&g_w, g_e);
}

/*
 * PIN mode, takeover on. The owner's paired phone has its session. A stranger sends one OPTIONS (no pairing,
 * no admission). Expected: only an admitted client takes over; the owner's connection stays and answers.
 * Observed: lib/ marks every known connection for removal on the stranger's first request, so the owner's
 * connection is closed under it.
 */
static void takeover_needs_an_admitted_client(void) {
    start_real(AC_ACCESS_PIN, true);
    EVP_PKEY *key = pair_client_new_key();
    real_pin_seed(&g_w, g_e, g_port, dev_owner, key, "Owner's phone");
    int owner = owner_session(key);

    int status = 0;
    int stranger = stranger_options(&status);
    usleep(300000); /* lib/ removes the marked connections on its next loop */

    char *body = NULL;
    size_t len = 0;
    char type[64];
    int owner_status = 0;
    int rc = uxplay_harness_exchange(owner, "OPTIONS * RTSP/1.0\r\nCSeq: 9\r\n\r\n", NULL, 0, &owner_status, &body,
                                     &len, type, sizeof(type));
    free(body);
    CHECK_INT(rc, 0); /* the owner's connection is still there */
    CHECK_INT(owner_status, 200);
    ac_engine_flush_events(g_e);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CONN_CLOSED), 0);

    close(stranger);
    close(owner);
    EVP_PKEY_free(key);
    world_done(&g_w, g_e);
}

/* ---- Over the fakes ------------------------------------------------------------------------------------ */

/*
 * ASK mode, 17 blocked devices (the owner blocked them over time; their public keys went over the air in clear).
 * A client replays the 17 keys in turn at pair-verify step 1, five rounds, well inside the 30 s quiet window.
 * Expected: one CLIENT_REJECTED per key (17). Observed: the table of 16 evicts each key before it comes back, so
 * every replay is emitted (85), without bound.
 */
static void rejection_limit_holds_past_its_table(void) {
    world_init(&g_w);
    g_w.config.access_mode = AC_ACCESS_ASK;
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.backend = &g_w.backend;
    o.clock = &g_w.clock;
    o.rng = &g_w.rng;
    o.no_ticker = true;
    o.ask_timeout_ms = 100;
    g_e = ac_create_ex(&g_w.config, &g_w.ports, &o);
    CHECK(g_e);
    ac_raop_fill_callbacks(&g_w.cb, g_e);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_connect(&g_w);

    enum { KEYS = 17 };
    char ids[KEYS][32];
    char keys[KEYS][32];
    for (int i = 0; i < KEYS; i++) {
        snprintf(ids[i], sizeof(ids[i]), "AA:BB:CC:DD:EE:%02X", i + 0x10);
        snprintf(keys[i], sizeof(keys[i]), "a2V5LWJsb2NrZWQt%02d", i);
        g_w.cb.register_client(g_w.cb.cls, ids[i], keys[i], "Blocked");
        CHECK_INT(ac_store_set_blocked(g_e, ids[i], true), AC_OK);
    }
    world_clear_events(&g_w, g_e);
    for (int round = 0; round < 5; round++) {
        for (int i = 0; i < KEYS; i++) {
            CHECK(!g_w.cb.check_register(g_w.cb.cls, keys[i]));
            world_advance_ms(&g_w, 10); /* 850 ms in all: inside the quiet window */
        }
    }
    ac_engine_flush_events(g_e);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_REJECTED), KEYS);
    world_done(&g_w, g_e);
}

/*
 * ASK mode, 24 blocked devices, more than the table holds by far. A client replays the 24 keys in turn, five
 * rounds inside one quiet window, then again after it. Expected: MAX_REJECT_SEEN + 1 (17) CLIENT_REJECTED in each
 * window: the 16 keys the table holds, plus the one shared allowance for the keys it cannot hold.
 */
static void rejection_limit_holds_far_past_its_table(void) {
    world_init(&g_w);
    g_w.config.access_mode = AC_ACCESS_ASK;
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.backend = &g_w.backend;
    o.clock = &g_w.clock;
    o.rng = &g_w.rng;
    o.no_ticker = true;
    o.ask_timeout_ms = 100;
    g_e = ac_create_ex(&g_w.config, &g_w.ports, &o);
    CHECK(g_e);
    ac_raop_fill_callbacks(&g_w.cb, g_e);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_connect(&g_w);

    enum { KEYS = 24, PER_WINDOW = 17 /* MAX_REJECT_SEEN + 1 */ };
    char ids[KEYS][32];
    char keys[KEYS][32];
    for (int i = 0; i < KEYS; i++) {
        snprintf(ids[i], sizeof(ids[i]), "AA:BB:CC:DD:EE:%02X", i + 0x10);
        snprintf(keys[i], sizeof(keys[i]), "a2V5LWJsb2NrZWQt%02d", i);
        g_w.cb.register_client(g_w.cb.cls, ids[i], keys[i], "Blocked");
        CHECK_INT(ac_store_set_blocked(g_e, ids[i], true), AC_OK);
    }
    world_clear_events(&g_w, g_e);
    for (int window = 1; window <= 2; window++) {
        for (int round = 0; round < 5; round++) {
            for (int i = 0; i < KEYS; i++) {
                CHECK(!g_w.cb.check_register(g_w.cb.cls, keys[i]));
                world_advance_ms(&g_w, 10); /* 1.2 s per window in all: inside the 30 s quiet window */
            }
        }
        ac_engine_flush_events(g_e);
        CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_REJECTED), PER_WINDOW * window);
        world_advance_ms(&g_w, 30000); /* the quiet window is over */
    }
    world_done(&g_w, g_e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"unadmitted_connection_does_not_hold_the_receiver", unadmitted_connection_does_not_hold_the_receiver},
        {"takeover_needs_an_admitted_client", takeover_needs_an_admitted_client},
        {"rejection_limit_holds_past_its_table", rejection_limit_holds_past_its_table},
        {"rejection_limit_holds_far_past_its_table", rejection_limit_holds_far_past_its_table},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
