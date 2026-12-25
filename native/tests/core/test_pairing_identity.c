/*
 * Which device a client is: the engine ties the device id a client claims at SETUP to the key it proved with
 * pair-verify (native/patches 0009), never to the id alone.
 *   - a paired client is one whose proved key is stored with the device id it claims; any other claim is a new
 *     client (asked in ASK mode, refused in PIN mode);
 *   - a blocked device stays out by its key too, whatever id it claims;
 *   - a pairing is used (its expiry moves) only once the key is proved, not when pair-verify step 1 names it;
 *   - a pairing is only replaced with another key by a PIN pairing in PIN mode;
 *   - the refusals of one key are not repeated without end (a replayed key cannot flood the event queue).
 * The last cases run the engine over the real UxPlay lib/ on 127.0.0.1 with the OpenSSL client of the lib/ tests.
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

static const char dev_a[] = "AA:BB:CC:DD:EE:01";
static const char dev_b[] = "AA:BB:CC:DD:EE:02";
static const char key_a[] = "a2V5LWE";
static const char key_b[] = "a2V5LWI";
static const char key_x[] = "a2V5LXg"; /* nobody paired it */

static void teardown(void) {
    world_done(&g_w, g_e);
}

static void make(int32_t mode, uint32_t ask_timeout_ms) {
    world_init(&g_w);
    g_w.config.access_mode = mode;
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.backend = &g_w.backend;
    o.clock = &g_w.clock;
    o.rng = &g_w.rng;
    o.no_ticker = true;
    o.ask_timeout_ms = ask_timeout_ms;
    g_e = ac_create_ex(&g_w.config, &g_w.ports, &o);
    CHECK(g_e);
    ac_raop_fill_callbacks(&g_w.cb, g_e);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_connect(&g_w);
}

/* SETUP claiming device_id, after a pair-verify that proved key (NULL: none); proved: the key is a paired one. */
static bool setup_as(const char *device_id, const char *key, bool proved) {
    bool admit = proved;
    g_w.cb.report_client_request(g_w.cb.cls, (char *) device_id, "Mac14,2", (char *) "Phone", key, &admit);
    return admit;
}

static bool stored(const char *device_id, ac_paired_device *out) {
    ac_paired_device all[8];
    size_t n = 0;
    CHECK_INT(ac_store_list(g_e, all, 8, &n), AC_OK);
    for (size_t i = 0; i < n; i++) {
        if (strcmp(all[i].device_id, device_id) == 0) {
            *out = all[i];
            return true;
        }
    }
    return false;
}

/* ---- Claimed id against proved key --------------------------------------------------------------------- */

/* ASK: D is paired with K1; a client proving K2 (paired as nobody, or by another device) and claiming D is asked. */
static void ask_claimed_id_with_another_key_is_asked(void) {
    make(AC_ACCESS_ASK, 100);
    world_seed_paired(&g_w, g_e, dev_a, key_a, "Ann's phone");
    world_seed_paired(&g_w, g_e, dev_b, key_b, "Bob's phone");
    CHECK(!setup_as(dev_a, key_x, true)); /* a key nobody paired, even reported as proved */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 1);
    CHECK(!setup_as(dev_a, key_b, true)); /* Bob's key claiming Ann's phone */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 2);
    CHECK(!setup_as(dev_a, NULL, true)); /* proved, but no key reported */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 3);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);
    CHECK(setup_as(dev_a, key_a, true)); /* Ann's own key: not asked */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 3);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 1);
    teardown();
}

/* PIN: A and B are paired; A's key claiming B is refused, and nothing is shown or opened for it. */
static void pin_paired_key_claiming_another_device_is_refused(void) {
    make(AC_ACCESS_PIN, 100);
    world_seed_paired(&g_w, g_e, dev_a, key_a, "Ann's phone");
    world_seed_paired(&g_w, g_e, dev_b, key_b, "Bob's phone");
    CHECK(!setup_as(dev_b, key_a, true));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);
    CHECK(world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED));
    CHECK(!setup_as(dev_b, NULL, true)); /* proved with no key: the backend is wrong, refused */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);
    CHECK(setup_as(dev_b, key_b, true));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 1);
    teardown();
}

/* PIN: a key just paired with the PIN on this connection is not stored yet: it sets up its session. */
static void pin_fresh_pairing_sets_up(void) {
    make(AC_ACCESS_PIN, 100);
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    CHECK(setup_as(dev_a, key_x, true));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 1);
    teardown();
}

/*
 * PIN: the code's one-use claim, left by an admitted SETUP whose register_client did not come (lib/ skips it when
 * the SETUP names no device), ends with its connection: a later register_client of that key stores nothing.
 */
static void pin_claim_ends_with_its_connection(void) {
    make(AC_ACCESS_PIN, 100);
    world_connect(&g_w); /* a second connection stays open: the claim ends with its own, not with the last one */
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    CHECK(setup_as(dev_a, key_x, true));
    world_disconnect(&g_w);
    g_w.cb.register_client(g_w.cb.cls, dev_a, key_x, "Phone");
    ac_paired_device d;
    CHECK(!stored(dev_a, &d));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 0);
    teardown();
}

/* PIN: a pairing that expired is refused by the key check; the device pairs again with the PIN, same key. */
static void pin_expired_pairing_paired_again_sets_up(void) {
    make(AC_ACCESS_PIN, 100);
    const int64_t t0 = 1800000000;
    world_seed_paired(&g_w, g_e, dev_a, key_a, "Ann's phone");
    world_set_wall(&g_w, t0 + 31 * 86400);
    CHECK(!g_w.cb.check_register(g_w.cb.cls, key_a));
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    CHECK(setup_as(dev_a, key_a, true)); /* proved by the PIN pairing on this connection */
    g_w.cb.register_client(g_w.cb.cls, dev_a, key_a, "Ann's phone");
    ac_paired_device d;
    CHECK(stored(dev_a, &d));
    CHECK_INT(d.expires_at, t0 + 61 * 86400);
    teardown();
}

/* A blocked device stays out by its key: claiming another id (unknown or paired) changes nothing, in any mode. */
static void blocked_key_is_refused_whatever_id_it_claims(void) {
    int32_t modes[] = {AC_ACCESS_PIN, AC_ACCESS_ASK, AC_ACCESS_OPEN};
    for (int i = 0; i < 3; i++) {
        make(modes[i], 100);
        world_seed_paired(&g_w, g_e, dev_a, key_a, "Ann's phone");
        world_seed_paired(&g_w, g_e, dev_b, key_b, "Bob's phone");
        CHECK_INT(ac_store_set_blocked(g_e, dev_a, true), AC_OK);
        CHECK(!g_w.cb.check_register(g_w.cb.cls, key_a)); /* pair-verify step 1: blocked, so not paired */
        CHECK(!setup_as("AA:BB:CC:DD:EE:77", key_a, false)); /* then a SETUP as a new device */
        CHECK(!setup_as(dev_b, key_a, false));               /* or as another paired one */
        const ac_event *ev = world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED);
        CHECK(ev);
        CHECK_INT(ev->i0, AC_REJECT_BLOCKED);
        CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 0);
        CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);
        teardown();
    }
}

/* ---- When a pairing counts as used --------------------------------------------------------------------- */

/* pair-verify step 1 names a key, before any signature: that alone does not move the pairing's expiry. */
static void key_check_alone_does_not_extend_the_pairing(void) {
    int32_t modes[] = {AC_ACCESS_PIN, AC_ACCESS_ASK};
    for (int i = 0; i < 2; i++) {
        make(modes[i], 100);
        const int64_t t0 = 1800000000;
        world_seed_paired(&g_w, g_e, dev_a, key_a, "Ann's phone");
        world_set_wall(&g_w, t0 + 20 * 86400);
        CHECK(g_w.cb.check_register(g_w.cb.cls, key_a));
        ac_paired_device d;
        CHECK(stored(dev_a, &d));
        CHECK_INT(d.expires_at, t0 + 30 * 86400); /* unchanged */
        CHECK(setup_as(dev_a, key_a, true)); /* proved and admitted: now it is a use */
        CHECK(stored(dev_a, &d));
        CHECK_INT(d.expires_at, t0 + 50 * 86400);
        teardown();
    }
}

/* ---- Replacing a pairing ------------------------------------------------------------------------------- */

/* Outside PIN mode a stored device id is never paired again with another key. */
static void register_never_replaces_another_key_outside_pin_mode(void) {
    int32_t modes[] = {AC_ACCESS_ASK, AC_ACCESS_OPEN};
    for (int i = 0; i < 2; i++) {
        make(modes[i], 100);
        world_seed_paired(&g_w, g_e, dev_a, key_a, "Ann's phone");
        CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 1);
        g_w.cb.register_client(g_w.cb.cls, dev_a, key_x, "Intruder");
        ac_paired_device d;
        CHECK(stored(dev_a, &d));
        CHECK_STR(d.pubkey_b64, key_a);
        CHECK_STR(d.name, "Ann's phone");
        CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 1);
        g_w.cb.register_client(g_w.cb.cls, dev_a, key_a, "Ann's new name"); /* the same key: kept up to date */
        CHECK(stored(dev_a, &d));
        CHECK_STR(d.name, "Ann's new name");
        teardown();
    }
}

/* In PIN mode, a PIN pairing (the code on screen, typed) may pair a device again with a new key. */
static void pin_pairing_replaces_the_key(void) {
    make(AC_ACCESS_PIN, 100);
    world_seed_paired(&g_w, g_e, dev_a, key_a, "Ann's phone");
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    CHECK(setup_as(dev_a, key_x, true)); /* the SETUP of the connection that paired key_x with the PIN */
    g_w.cb.register_client(g_w.cb.cls, dev_a, key_x, "Ann's phone");
    ac_paired_device d;
    CHECK(stored(dev_a, &d));
    CHECK_STR(d.pubkey_b64, key_x);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 1); /* the seeded pairing's events were cleared */
    teardown();
}

/* ---- Refusals are not repeated without end ------------------------------------------------------------- */

/* A blocked key replayed again and again: one refusal shown per key and reason, then again after a pause. */
static void rejections_of_one_key_are_rate_limited(void) {
    make(AC_ACCESS_ASK, 100);
    world_seed_paired(&g_w, g_e, dev_a, key_a, "Ann's phone");
    world_seed_paired(&g_w, g_e, dev_b, key_b, "Bob's phone");
    CHECK_INT(ac_store_set_blocked(g_e, dev_a, true), AC_OK);
    CHECK_INT(ac_store_set_blocked(g_e, dev_b, true), AC_OK);
    for (int i = 0; i < 20; i++) {
        CHECK(!g_w.cb.check_register(g_w.cb.cls, key_a));
        CHECK(!setup_as(dev_a, key_a, false));
    }
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_REJECTED), 1);
    CHECK(!g_w.cb.check_register(g_w.cb.cls, key_b)); /* another key: its own refusal */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_REJECTED), 2);
    world_advance_ms(&g_w, 60000);
    CHECK(!g_w.cb.check_register(g_w.cb.cls, key_a));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_REJECTED), 3);
    teardown();
}

/* ---- Over the real lib/ -------------------------------------------------------------------------------- */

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

static void start_real(int32_t mode) {
    signal(SIGPIPE, SIG_IGN);
    world_init(&g_w);
    g_w.config.access_mode = mode;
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

static void base64_of(EVP_PKEY *key, char out[64]) {
    unsigned char pk[32];
    size_t len = sizeof(pk);
    EVP_PKEY_get_raw_public_key(key, pk, &len);
    EVP_EncodeBlock((unsigned char *) out, pk, 32);
}

/*
 * ASK and OPEN: no PIN pairing at all. pair-pin-start and pair-setup-pin answer 403, no code is drawn or shown,
 * and no guess reaches a PIN check, so no key can be paired that way.
 */
static void real_lib_no_pin_pairing_outside_pin_mode(void) {
    int32_t modes[] = {AC_ACCESS_ASK, AC_ACCESS_OPEN};
    for (int m = 0; m < 2; m++) {
        start_real(modes[m]);
        unsigned char receiver_pk[32];
        CHECK(pair_client_server_key(g_port, receiver_pk));
        EVP_PKEY *key = pair_client_new_key();
        for (int i = 0; i < 5; i++) {
            CHECK_INT(pair_client_post_empty(g_port, "/pair-pin-start"), 403);
            int fd = uxplay_harness_connect(g_port);
            CHECK(fd >= 0);
            char pin[8];
            snprintf(pin, sizeof(pin), "%04d", i);
            pair_client_setup s = pair_client_setup_pin(fd, dev_a, pin, key, receiver_pk);
            CHECK_INT(s.salt_status, 403);
            close(fd);
        }
        ac_engine_flush_events(g_e);
        CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_SHOWN), 0);
        CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 0);
        EVP_PKEY_free(key);
        world_done(&g_w, g_e);
    }
}

/*
 * ASK: the owner's phone D is paired with K1. Another device proves its own key K2 with pair-verify and claims D
 * at SETUP: it is asked about (and refused when nobody answers), not let in as D. D with K1 is let in unasked.
 */
static void real_lib_ask_claimed_id_needs_its_key(void) {
    start_real(AC_ACCESS_ASK);
    EVP_PKEY *k1 = pair_client_new_key();
    EVP_PKEY *k2 = pair_client_new_key();
    char k1_64[64];
    base64_of(k1, k1_64);
    ac_core_register_client(g_e, dev_a, k1_64, "Owner's phone"); /* paired earlier */

    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    CHECK_INT(pair_client_setup_transient(fd, k2), 200);
    pair_client_verify v = pair_client_verify_key(fd, k2);
    CHECK(pair_client_verified(&v));
    CHECK_INT(pair_client_setup_session(fd, dev_a, "Owner's phone"), 401);
    close(fd);
    CHECK(wait_event(AC_EV_ADMIT_REQUEST, 1));
    ac_engine_flush_events(g_e);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);

    fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    CHECK_INT(pair_client_setup_transient(fd, k1), 200);
    v = pair_client_verify_key(fd, k1);
    CHECK(pair_client_verified(&v));
    CHECK(pair_client_setup_session(fd, dev_a, "Owner's phone") != 401);
    close(fd);
    CHECK(wait_event(AC_EV_CLIENT_CONNECTED, 1));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 1);
    ac_paired_device d;
    CHECK(stored(dev_a, &d));
    CHECK_STR(d.pubkey_b64, k1_64);
    EVP_PKEY_free(k2);
    EVP_PKEY_free(k1);
    world_done(&g_w, g_e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"ask_claimed_id_with_another_key_is_asked", ask_claimed_id_with_another_key_is_asked},
        {"pin_paired_key_claiming_another_device_is_refused", pin_paired_key_claiming_another_device_is_refused},
        {"pin_fresh_pairing_sets_up", pin_fresh_pairing_sets_up},
        {"pin_claim_ends_with_its_connection", pin_claim_ends_with_its_connection},
        {"pin_expired_pairing_paired_again_sets_up", pin_expired_pairing_paired_again_sets_up},
        {"blocked_key_is_refused_whatever_id_it_claims", blocked_key_is_refused_whatever_id_it_claims},
        {"key_check_alone_does_not_extend_the_pairing", key_check_alone_does_not_extend_the_pairing},
        {"register_never_replaces_another_key_outside_pin_mode", register_never_replaces_another_key_outside_pin_mode},
        {"pin_pairing_replaces_the_key", pin_pairing_replaces_the_key},
        {"rejections_of_one_key_are_rate_limited", rejections_of_one_key_are_rate_limited},
        {"real_lib_no_pin_pairing_outside_pin_mode", real_lib_no_pin_pairing_outside_pin_mode},
        {"real_lib_ask_claimed_id_needs_its_key", real_lib_ask_claimed_id_needs_its_key},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
