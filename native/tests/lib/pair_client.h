/*
 * Moonie AirCast tests: the client side of AirPlay pairing, written with OpenSSL independently of lib/, the way an
 * Apple sender does it. Used by the lib/ tests and by the engine tests over the real lib/.
 *
 *   pair-setup-pin   SRP-6a with SHA-1 over the RFC 5054 2048-bit group, Apple's variant (session key
 *                    K = SHA1(S | 00000000) | SHA1(S | 00000001), proofs over all of K), then the client's
 *                    Ed25519 key sealed with AES-128-GCM under keys derived from K;
 *   pair-verify      X25519 key exchange, then the client's Ed25519 signature of both X25519 keys, sealed with
 *                    AES-128-CTR under keys derived from the shared secret;
 *   SETUP            the first SETUP of a mirroring session (device id, name, ekey and eiv).
 *
 * Every call works on one open connection (uxplay_harness_connect): lib/ keeps one pairing session per connection.
 */
#ifndef AIRCAST_TESTS_LIB_PAIR_CLIENT_H
#define AIRCAST_TESTS_LIB_PAIR_CLIENT_H

#include <openssl/evp.h>
#include <stdbool.h>
#include <stddef.h>

/* What one pair-setup-pin gave. A status is 0 when its step was not reached. */
typedef struct pair_client_setup {
    int salt_status; /* step 1 */
    size_t salt_len;
    int proof_status; /* step 2 */
    bool server_proof_ok;
    int key_status;     /* step 3 */
    bool server_key_ok; /* the sealed key opens and is receiver_pk */
} pair_client_setup;

/*
 * Runs pair-setup-pin on fd as user with pin, pairing client_key (an Ed25519 key). receiver_pk is the receiver's
 * key (pair_client_server_key), checked against the one step 3 returns. Each step runs only if the one before
 * succeeded.
 */
pair_client_setup pair_client_setup_pin(int fd, const char *user, const char *pin, EVP_PKEY *client_key,
                                        const unsigned char receiver_pk[32]);

/* The pair-setup of the modes without a PIN: the client's Ed25519 key (32 bytes); returns the status, or -1. */
int pair_client_setup_transient(int fd, EVP_PKEY *client_key);

/* What one pair-verify gave. A status is 0 when its step was not reached. */
typedef struct pair_client_verify {
    int step1_status;
    size_t step1_len; /* 96 when the receiver answered with its X25519 key and its sealed signature */
    int step2_status;
} pair_client_verify;

/* Runs pair-verify on fd with client_key. Step 2 runs only if step 1 answered the receiver's keys. */
pair_client_verify pair_client_verify_key(int fd, EVP_PKEY *client_key);

/* True when pair_client_verify_key went through both steps. */
bool pair_client_verified(const pair_client_verify *v);

/* Sends the first SETUP of a session on fd (device_id, model, name, a 72-byte ekey and a 16-byte eiv). Returns
 * the status, or -1. */
int pair_client_setup_session(int fd, const char *device_id, const char *name);

/* The same SETUP with an ekey of ekey_len and an eiv of eiv_len bytes (at most 128 each; a valid one is 72 and
 * 16). Returns the status, or -1. */
int pair_client_setup_session_sized(int fd, const char *device_id, const char *name, size_t ekey_len,
                                    size_t eiv_len);

/* The first SETUP of a session, as pair_client_setup_session, with a timingPort: the receiver's timing (NTP) thread
 * then asks 127.0.0.1:timing_port for the time. Returns the status, or -1. */
int pair_client_setup_session_timing(int fd, const char *device_id, const char *name, uint16_t timing_port);

/* The receiver's Ed25519 key, from GET /info on 127.0.0.1:port. */
bool pair_client_server_key(unsigned short port, unsigned char out[32]);

/* POST url with no body on a new connection to 127.0.0.1:port. Returns the status, or -1. */
int pair_client_post_empty(unsigned short port, const char *url);

/* A new Ed25519 key (EVP_PKEY_free it). */
EVP_PKEY *pair_client_new_key(void);

#endif /* AIRCAST_TESTS_LIB_PAIR_CLIENT_H */
