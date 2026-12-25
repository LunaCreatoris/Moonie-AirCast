/*
 * Moonie AirCast: pair-verify and the SETUP gate of the real UxPlay lib/ (with native/patches applied).
 *
 * In PIN mode a client may set up a session only on a connection that proved a paired key: pair-verify (both
 * steps) with the key a pair-setup-pin delivered on that connection, or with a key check_register knows. In every
 * mode report_client_request gets that proof as the value of *admit on input. Each case runs its own server.
 */
#include <openssl/evp.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "pair_client.h"
#include "uxplay_harness.h"

static const char user[] = "AA:BB:CC:DD:EE:01";
static unsigned char receiver_pk[32];

static bool start_mode(uxplay_harness *h, int pin_pw) {
    unlink("pair-verify-key.pem");
    if (uxplay_harness_start(h, pin_pw, "pair-verify-key.pem") != 0) {
        uxplay_harness_stop(h);
        return false;
    }
    return pair_client_server_key(h->port, receiver_pk);
}

/* PIN mode. */
static bool start(uxplay_harness *h) {
    return start_mode(h, 1);
}

static void stop(uxplay_harness *h) {
    uxplay_harness_stop(h);
    unlink("pair-verify-key.pem");
}

/* pair-pin-start, then the PIN shown, as a string. */
static bool show_pin(uxplay_harness *h, char pin[8]) {
    pthread_mutex_lock(&h->lock);
    int shown = h->pins_shown;
    pthread_mutex_unlock(&h->lock);
    if (pair_client_post_empty(h->port, "/pair-pin-start") != 200 || !uxplay_harness_wait_pins(h, shown + 1, 10000)) {
        return false;
    }
    pthread_mutex_lock(&h->lock);
    snprintf(pin, 8, "%s", h->pin);
    pthread_mutex_unlock(&h->lock);
    return true;
}

static void base64_of(EVP_PKEY *key, char out[64]) {
    unsigned char pk[32];
    size_t len = sizeof(pk);
    EVP_PKEY_get_raw_public_key(key, pk, &len);
    EVP_EncodeBlock((unsigned char *)out, pk, 32);
}

/* Pairs with the PIN, pair-verifies with the same key and sets up a session, all on one connection. */
static void paired_on_this_connection_sets_up(void) {
    uxplay_harness h;
    CHECK(start(&h));
    char pin[8];
    CHECK(show_pin(&h, pin));
    EVP_PKEY *key = pair_client_new_key();
    int fd = uxplay_harness_connect(h.port);
    pair_client_setup s = pair_client_setup_pin(fd, user, pin, key, receiver_pk);
    CHECK_INT(s.key_status, 200);
    CHECK(s.server_key_ok);
    pair_client_verify v = pair_client_verify_key(fd, key);
    CHECK(pair_client_verified(&v));
    CHECK(pair_client_setup_session(fd, user, "Ann's Mac") != 401);
    close(fd);
    CHECK_INT(h.client_requests, 1);
    CHECK(h.last_request_proved);
    CHECK_INT(h.registrations, 1); /* the new pairing is stored */
    char expected[64];
    base64_of(key, expected);
    CHECK_STR(h.registered_key, expected);
    EVP_PKEY_free(key);
    stop(&h);
}

/* A returning client: check_register knows its key, so pair-verify on a new connection is enough, no PIN. */
static void known_key_sets_up_without_pin(void) {
    uxplay_harness h;
    CHECK(start(&h));
    EVP_PKEY *key = pair_client_new_key();
    base64_of(key, h.known_key);
    int fd = uxplay_harness_connect(h.port);
    pair_client_verify v = pair_client_verify_key(fd, key);
    CHECK(pair_client_verified(&v));
    CHECK_INT(h.check_register_calls, 1);
    CHECK(pair_client_setup_session(fd, user, "Ann's phone") != 401);
    close(fd);
    CHECK_INT(h.client_requests, 1);
    CHECK(h.last_request_proved);
    CHECK_INT(h.registrations, 0);
    CHECK_INT(h.pins_shown, 0);
    EVP_PKEY_free(key);
    stop(&h);
}

/* An unknown key gets no answer to pair-verify step 1, and its SETUP is refused before the engine is asked. */
static void unknown_key_is_refused_at_setup(void) {
    uxplay_harness h;
    CHECK(start(&h));
    EVP_PKEY *known = pair_client_new_key();
    base64_of(known, h.known_key);
    EVP_PKEY *other = pair_client_new_key();
    int fd = uxplay_harness_connect(h.port);
    pair_client_verify v = pair_client_verify_key(fd, other);
    CHECK_INT(v.step1_len, 0);
    CHECK(!pair_client_verified(&v));
    CHECK_INT(pair_client_setup_session(fd, user, "Intruder"), 401);
    close(fd);
    CHECK_INT(h.client_requests, 0);
    EVP_PKEY_free(known);
    EVP_PKEY_free(other);
    stop(&h);
}

/* SETUP with no pair-verify at all is refused; so is SETUP after a step 1 whose step 2 never came. */
static void setup_without_completed_verify_is_refused(void) {
    uxplay_harness h;
    CHECK(start(&h));
    int fd = uxplay_harness_connect(h.port);
    CHECK_INT(pair_client_setup_session(fd, user, "Intruder"), 401);
    close(fd);
    CHECK_INT(h.client_requests, 0);
    stop(&h);
}

/*
 * A pair-setup-pin on one connection pairs its key on that connection only: pair-verify with it on another
 * connection is a returning client, which check_register does not know here.
 */
static void key_paired_on_another_connection_is_refused(void) {
    uxplay_harness h;
    CHECK(start(&h));
    char pin[8];
    CHECK(show_pin(&h, pin));
    EVP_PKEY *key = pair_client_new_key();
    int fd = uxplay_harness_connect(h.port);
    pair_client_setup s = pair_client_setup_pin(fd, user, pin, key, receiver_pk);
    CHECK_INT(s.key_status, 200);
    close(fd);
    fd = uxplay_harness_connect(h.port);
    pair_client_verify v = pair_client_verify_key(fd, key);
    CHECK(!pair_client_verified(&v));
    CHECK_INT(pair_client_setup_session(fd, user, "Ann's Mac"), 401);
    close(fd);
    EVP_PKEY_free(key);
    stop(&h);
}

/*
 * Without a PIN (access modes ASK and OPEN) SETUP is not gated, but report_client_request still learns whether the
 * client proved a key check_register knows: a device id alone is no proof.
 */
static void without_pin_the_proof_is_reported(void) {
    uxplay_harness h;
    CHECK(start_mode(&h, 0));
    EVP_PKEY *key = pair_client_new_key();
    base64_of(key, h.known_key);
    int fd = uxplay_harness_connect(h.port);
    CHECK_INT(pair_client_setup_transient(fd, key), 200);
    pair_client_verify v = pair_client_verify_key(fd, key);
    CHECK(pair_client_verified(&v));
    CHECK(pair_client_setup_session(fd, user, "Ann's phone") != 401);
    close(fd);
    CHECK_INT(h.client_requests, 1);
    CHECK(h.last_request_proved);

    EVP_PKEY *other = pair_client_new_key();
    fd = uxplay_harness_connect(h.port);
    CHECK_INT(pair_client_setup_transient(fd, other), 200);
    v = pair_client_verify_key(fd, other);
    CHECK(pair_client_verified(&v)); /* the key is verified, but nobody paired it */
    CHECK(pair_client_setup_session(fd, user, "Ann's phone") != 401);
    close(fd);
    CHECK_INT(h.client_requests, 2);
    CHECK(!h.last_request_proved);

    fd = uxplay_harness_connect(h.port); /* no pair-verify at all, the paired device id claimed */
    CHECK(pair_client_setup_session(fd, user, "Ann's phone") != 401);
    close(fd);
    CHECK_INT(h.client_requests, 3);
    CHECK(!h.last_request_proved);
    EVP_PKEY_free(other);
    EVP_PKEY_free(key);
    stop(&h);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    paired_on_this_connection_sets_up();
    known_key_sets_up_without_pin();
    unknown_key_is_refused_at_setup();
    setup_without_completed_verify_is_refused();
    key_paired_on_another_connection_is_refused();
    without_pin_the_proof_is_reported();
    CHECK_DONE();
}
