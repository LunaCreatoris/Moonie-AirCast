/*
 * Moonie AirCast: a full on-screen PIN pairing against the real UxPlay lib/ (with native/patches applied).
 *
 * The client side (pair_client.c) is written with OpenSSL, independently of lib/srp.c, the way an Apple sender
 * does it:
 *   POST /pair-pin-start                   the receiver shows a 4-digit PIN (display_pin);
 *   POST /pair-setup-pin {method, user}    the receiver answers with its SRP salt and public key B;
 *   POST /pair-setup-pin {pk, proof}       the client sends A and its proof M (20 bytes, SRP-6a with SHA-1 over
 *                                          the RFC 5054 2048-bit group), the receiver answers with its proof;
 *   POST /pair-setup-pin {epk, authTag}    the client sends its Ed25519 key sealed with AES-128-GCM under keys
 *                                          derived from the SRP session key; the receiver answers with its own
 *                                          key, sealed the same way, which must be the "pk" of GET /info.
 * Apple's variant of SRP: the session key K is SHA1(S | 00000000) | SHA1(S | 00000001) (40 bytes), and M and
 * the server proof hash all of K. The three pair-setup-pin steps share one connection (lib/ keeps one pairing
 * session per connection).
 *
 * Checked: the right PIN pairs and both proofs verify; a wrong PIN is refused (470) and reported
 * (pin_entry_failed); pair-setup-pin without pair-pin-start is refused (403); a PIN allows one entry, also one the
 * engine gives (above 9999); a salt whose first byte is zero (forced through a test RNG) still pairs.
 */
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "pair_client.h"
#include "uxplay_harness.h"

static const char client_user[] = "AA:BB:CC:DD:EE:01";

/* ---- A test RNG that can force the next 16-byte draw (the SRP salt) to start with a zero byte ------------- */

static pthread_mutex_t rng_lock = PTHREAD_MUTEX_INITIALIZER;
static bool rng_force_zero_salt;
static int rng_forced;

/*
 * Draws straight from OpenSSL's public DRBG: RAND_OpenSSL()'s own methods call RAND_bytes again, which would
 * come back here once this method is installed.
 */
static int rng_bytes(unsigned char *buf, int num) {
    if (num < 0 || EVP_RAND_generate(RAND_get0_public(NULL), buf, (size_t)num, 0, 0, NULL, 0) != 1) {
        return 0;
    }
    pthread_mutex_lock(&rng_lock);
    /* lib/srp.c draws the 128-bit salt with BN_rand, as one 16-byte request. */
    if (rng_force_zero_salt && num == 16) {
        buf[0] = 0;
        buf[1] |= 0x80; /* exactly one leading zero byte: a 15-byte salt */
        rng_force_zero_salt = false;
        rng_forced++;
    }
    pthread_mutex_unlock(&rng_lock);
    return 1;
}

/* Seeding is left to the DRBG, which seeds itself from the system. */
static int rng_seed(const void *buf, int num) {
    (void)buf;
    (void)num;
    return 1;
}

static int rng_add(const void *buf, int num, double entropy) {
    (void)buf;
    (void)num;
    (void)entropy;
    return 1;
}

static int rng_status(void) {
    return 1;
}

static RAND_METHOD rng_method;

static void rng_install(void) {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    rng_method.seed = rng_seed;
    rng_method.bytes = rng_bytes;
    rng_method.add = rng_add;
    rng_method.pseudorand = rng_bytes;
    rng_method.status = rng_status;
    RAND_set_rand_method(&rng_method);
#pragma GCC diagnostic pop
}

static void rng_uninstall(void) {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    RAND_set_rand_method(NULL);
#pragma GCC diagnostic pop
}

/* The receiver's Ed25519 key, read once before any pairing: lib/ turns new connections away while one pairs. */
static unsigned char receiver_pk[32];

/* ---- One pairing ------------------------------------------------------------------------------------------ */

typedef struct pairing_result {
    int start_status; /* /pair-pin-start */
    int salt_status;  /* step 1 */
    size_t salt_len;
    int proof_status; /* step 2 */
    bool server_proof_ok;
    int key_status;     /* step 3 */
    bool server_key_ok; /* the sealed key opens and is the receiver's /info pk */
} pairing_result;

/*
 * Pairs with the PIN the receiver shows, changed by pin_delta (0: the right PIN). start: send /pair-pin-start
 * first. Each step runs only if the previous one succeeded.
 */
static pairing_result pair(uxplay_harness *harness, bool start, int pin_delta) {
    pairing_result result;
    memset(&result, 0, sizeof(result));
    char pin[8] = "0000";
    if (start) {
        int shown;
        pthread_mutex_lock(&harness->lock);
        shown = harness->pins_shown;
        pthread_mutex_unlock(&harness->lock);
        result.start_status = pair_client_post_empty(harness->port, "/pair-pin-start");
        if (result.start_status != 200 || !uxplay_harness_wait_pins(harness, shown + 1, 10000)) {
            return result;
        }
        pthread_mutex_lock(&harness->lock);
        snprintf(pin, sizeof(pin), "%04d", (atoi(harness->pin) + pin_delta) % 10000);
        pthread_mutex_unlock(&harness->lock);
    }

    int fd = uxplay_harness_connect(harness->port);
    if (fd < 0) {
        return result;
    }
    EVP_PKEY *client_key = pair_client_new_key();
    pair_client_setup r = pair_client_setup_pin(fd, client_user, pin, client_key, receiver_pk);
    EVP_PKEY_free(client_key);
    close(fd);
    result.salt_status = r.salt_status;
    result.salt_len = r.salt_len;
    result.proof_status = r.proof_status;
    result.server_proof_ok = r.server_proof_ok;
    result.key_status = r.key_status;
    result.server_key_ok = r.server_key_ok;
    return result;
}

/* ---- Tests ------------------------------------------------------------------------------------------------ */

static void test_setup_without_pin_start_is_refused(uxplay_harness *harness) {
    pairing_result r = pair(harness, false, 0);
    CHECK_INT(r.salt_status, 403);
}

static void test_right_pin_pairs(uxplay_harness *harness) {
    pairing_result r = pair(harness, true, 0);
    CHECK_INT(r.start_status, 200);
    CHECK_INT(r.salt_status, 200);
    CHECK(r.salt_len > 0 && r.salt_len <= 16);
    CHECK_INT(r.proof_status, 200);
    CHECK(r.server_proof_ok);
    CHECK_INT(r.key_status, 200);
    CHECK(r.server_key_ok);
}

static void test_wrong_pin_is_refused(uxplay_harness *harness) {
    pthread_mutex_lock(&harness->lock);
    int failures = harness->pin_failures;
    pthread_mutex_unlock(&harness->lock);
    pairing_result r = pair(harness, true, 1);
    CHECK_INT(r.salt_status, 200);
    CHECK_INT(r.proof_status, 470);
    CHECK(!r.server_proof_ok);
    CHECK_INT(r.key_status, 0); /* never reached */
    pthread_mutex_lock(&harness->lock);
    CHECK_INT(harness->pin_failures, failures + 1);
    pthread_mutex_unlock(&harness->lock);
}

/* A PIN given by the engine (10000 + code) allows one pair-setup-pin, like one lib/ draws itself. */
static void test_given_pin_allows_one_entry(uxplay_harness *harness) {
    raop_set_plist(harness->raop, "pin", 10000 + 1234);
    pairing_result r = pair(harness, false, 0); /* "0000": a wrong code */
    CHECK_INT(r.salt_status, 200);
    CHECK_INT(r.proof_status, 470);
    r = pair(harness, false, 0);
    CHECK_INT(r.salt_status, 403); /* used up: a new pair-pin-start is needed */
}

static void test_salt_with_a_leading_zero_pairs(uxplay_harness *harness) {
    pthread_mutex_lock(&rng_lock);
    rng_force_zero_salt = true;
    rng_forced = 0;
    pthread_mutex_unlock(&rng_lock);
    pairing_result r = pair(harness, true, 0);
    pthread_mutex_lock(&rng_lock);
    int forced = rng_forced;
    rng_force_zero_salt = false;
    pthread_mutex_unlock(&rng_lock);
    CHECK_INT(forced, 1);
    CHECK_INT(r.salt_status, 200);
    CHECK_INT(r.salt_len, 15); /* the salt without its leading zero byte, as BN_bn2bin writes it */
    CHECK_INT(r.proof_status, 200);
    CHECK(r.server_proof_ok);
    CHECK_INT(r.key_status, 200);
    CHECK(r.server_key_ok);
}

int main(void) {
    rng_install();
    unlink("pin-pairing-key.pem");
    uxplay_harness harness;
    if (uxplay_harness_start(&harness, 1, "pin-pairing-key.pem") != 0) {
        uxplay_harness_stop(&harness);
        rng_uninstall();
        return 1;
    }
    CHECK(pair_client_server_key(harness.port, receiver_pk));
    test_setup_without_pin_start_is_refused(&harness);
    test_right_pin_pairs(&harness);
    test_wrong_pin_is_refused(&harness);
    test_given_pin_allows_one_entry(&harness);
    test_salt_with_a_leading_zero_pairs(&harness);
    test_right_pin_pairs(&harness); /* a second pairing after a refusal still works */
    uxplay_harness_stop(&harness);
    unlink("pin-pairing-key.pem");
    rng_uninstall();
    CHECK_DONE();
}
