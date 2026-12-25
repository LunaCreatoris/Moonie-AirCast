/*
 * Moonie AirCast: PIN pairing only in PIN mode, and the key SETUP is tied to (native/patches 0009), against the
 * real UxPlay lib/.
 *
 * Outside PIN mode (access modes ASK and OPEN) pair-pin-start and pair-setup-pin answer 403: lib/ would otherwise
 * draw a PIN of its own that nobody sees and nothing brakes. SETUP hands report_client_request the key pair-verify
 * proved on that connection (NULL when none), and a key paired with the PIN on a connection may only set up a
 * session as the device id of that pairing. Each case runs its own server.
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
static const char other_user[] = "AA:BB:CC:DD:EE:02";
static unsigned char receiver_pk[32];

static bool start_mode(uxplay_harness *h, int pin_pw) {
    unlink("pairing-identity-key.pem");
    if (uxplay_harness_start(h, pin_pw, "pairing-identity-key.pem") != 0) {
        uxplay_harness_stop(h);
        return false;
    }
    return pair_client_server_key(h->port, receiver_pk);
}

static void stop(uxplay_harness *h) {
    uxplay_harness_stop(h);
    unlink("pairing-identity-key.pem");
}

static void base64_of(EVP_PKEY *key, char out[64]) {
    unsigned char pk[32];
    size_t len = sizeof(pk);
    EVP_PKEY_get_raw_public_key(key, pk, &len);
    EVP_EncodeBlock((unsigned char *)out, pk, 32);
}

/* PIN mode: pair-pin-start, then the PIN shown, as a string. */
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

/*
 * Without a PIN, neither endpoint of PIN pairing runs: no PIN is drawn or shown, and no pair-setup-pin step is
 * answered, whatever PIN the client tries.
 */
static void pin_pairing_is_refused_outside_pin_mode(void) {
    uxplay_harness h;
    CHECK(start_mode(&h, 0));
    CHECK_INT(pair_client_post_empty(h.port, "/pair-pin-start"), 403);
    CHECK_INT(h.pins_shown, 0);
    EVP_PKEY *key = pair_client_new_key();
    const char *guesses[] = {"0000", "1234", "9999"};
    for (int i = 0; i < 3; i++) {
        int fd = uxplay_harness_connect(h.port);
        CHECK(fd >= 0);
        pair_client_setup s = pair_client_setup_pin(fd, user, guesses[i], key, receiver_pk);
        CHECK_INT(s.salt_status, 403);
        CHECK_INT(s.proof_status, 0);
        close(fd);
    }
    CHECK_INT(h.pins_shown, 0);
    CHECK_INT(h.registrations, 0);
    EVP_PKEY_free(key);
    stop(&h);
}

/* Without a PIN, SETUP reports the key pair-verify proved, paired or not, and no key without a pair-verify. */
static void setup_reports_the_verified_key(void) {
    uxplay_harness h;
    CHECK(start_mode(&h, 0));
    EVP_PKEY *known = pair_client_new_key();
    base64_of(known, h.known_key);
    EVP_PKEY *other = pair_client_new_key();
    char other64[64];
    base64_of(other, other64);

    int fd = uxplay_harness_connect(h.port);
    CHECK_INT(pair_client_setup_transient(fd, known), 200);
    pair_client_verify v = pair_client_verify_key(fd, known);
    CHECK(pair_client_verified(&v));
    CHECK(pair_client_setup_session(fd, user, "Ann's phone") != 401);
    close(fd);
    CHECK_INT(h.client_requests, 1);
    CHECK(h.last_request_proved);
    CHECK_STR(h.last_request_key, h.known_key);
    CHECK_STR(h.last_request_device, user);

    fd = uxplay_harness_connect(h.port);
    CHECK_INT(pair_client_setup_transient(fd, other), 200);
    v = pair_client_verify_key(fd, other);
    CHECK(pair_client_verified(&v));
    CHECK(pair_client_setup_session(fd, user, "Ann's phone") != 401); /* the paired id, another key */
    close(fd);
    CHECK_INT(h.client_requests, 2);
    CHECK(!h.last_request_proved);
    CHECK_STR(h.last_request_key, other64);

    fd = uxplay_harness_connect(h.port); /* no pair-verify: no key */
    CHECK(pair_client_setup_session(fd, user, "Ann's phone") != 401);
    close(fd);
    CHECK_INT(h.client_requests, 3);
    CHECK_STR(h.last_request_key, "");
    EVP_PKEY_free(other);
    EVP_PKEY_free(known);
    stop(&h);
}

/* PIN mode: a key paired with the PIN reaches the engine with SETUP, as the device id it was paired under. */
static void pin_paired_key_is_reported(void) {
    uxplay_harness h;
    CHECK(start_mode(&h, 1));
    char pin[8];
    CHECK(show_pin(&h, pin));
    EVP_PKEY *key = pair_client_new_key();
    char key64[64];
    base64_of(key, key64);
    int fd = uxplay_harness_connect(h.port);
    pair_client_setup s = pair_client_setup_pin(fd, user, pin, key, receiver_pk);
    CHECK_INT(s.key_status, 200);
    pair_client_verify v = pair_client_verify_key(fd, key);
    CHECK(pair_client_verified(&v));
    CHECK(pair_client_setup_session(fd, user, "Ann's Mac") != 401);
    close(fd);
    CHECK_INT(h.client_requests, 1);
    CHECK(h.last_request_proved);
    CHECK_STR(h.last_request_key, key64);
    CHECK_INT(h.registrations, 1);
    EVP_PKEY_free(key);
    stop(&h);
}

/*
 * PIN mode: a key paired with the PIN under one device id cannot set up a session as another one (that would
 * take over another device's pairing): 401, the engine is not asked and nothing is stored.
 */
static void pin_paired_key_cannot_claim_another_device_id(void) {
    uxplay_harness h;
    CHECK(start_mode(&h, 1));
    char pin[8];
    CHECK(show_pin(&h, pin));
    EVP_PKEY *key = pair_client_new_key();
    int fd = uxplay_harness_connect(h.port);
    pair_client_setup s = pair_client_setup_pin(fd, user, pin, key, receiver_pk);
    CHECK_INT(s.key_status, 200);
    pair_client_verify v = pair_client_verify_key(fd, key);
    CHECK(pair_client_verified(&v));
    CHECK_INT(pair_client_setup_session(fd, other_user, "Bob's phone"), 401);
    close(fd);
    CHECK_INT(h.client_requests, 0);
    CHECK_INT(h.registrations, 0);
    EVP_PKEY_free(key);
    stop(&h);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    pin_pairing_is_refused_outside_pin_mode();
    setup_reports_the_verified_key();
    pin_paired_key_is_reported();
    pin_paired_key_cannot_claim_another_device_id();
    CHECK_DONE();
}
