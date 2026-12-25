/*
 * Moonie AirCast: a minimal UxPlay server for the lib/ tests, standing in for the engine core.
 *
 * It wires UxPlay's lib/ the way the core will: the dns_sd shim bound to a fake mDNS port, raop callbacks that
 * record what lib/ reports (fake sinks), the HTTP server on a port chosen by the system, and both services
 * registered. Only the callbacks lib/ requires or that the tests look at are set.
 */
#ifndef AIRCAST_TESTS_LIB_UXPLAY_HARNESS_H
#define AIRCAST_TESTS_LIB_UXPLAY_HARNESS_H

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "dnssd.h"
#include "fake_mdns.h"
#include "raop.h"

typedef struct uxplay_harness {
    fake_mdns mdns;
    dnssd_t *dnssd;
    raop_t *raop;
    unsigned short port; /* the HTTP (RTSP) port in use */

    pthread_mutex_t lock;
    pthread_cond_t changed;
    char pin[8];         /* last PIN given to display_pin, "" before */
    int pins_shown;
    int conn_inits;
    int conn_destroys;
    int video_flushes;   /* video_flush calls */
    char last_error[256]; /* last message lib/ logged at error level, "" before */

    /* Pairing, as the engine sees it. The test sets known_key (base64, "" none) before the pair-verify. */
    char known_key[64];      /* the one key check_register knows */
    int check_register_calls;
    int client_requests;     /* report_client_request calls */
    bool last_request_proved; /* the admit value lib/ gave report_client_request: a paired key was proved */
    char last_request_key[64]; /* the key lib/ gave report_client_request (proved by pair-verify), "" none */
    char last_request_device[32]; /* the device id the last SETUP claimed */
    int registrations;       /* register_client calls */
    int pin_failures;        /* pin_entry_failed calls: wrong PIN proofs */
    char registered_key[64]; /* the key of the last register_client */
} uxplay_harness;

/*
 * Starts the server: pin_pw 0 (open) or 1 (on-screen PIN: lib/ in PIN mode, no PIN until a pair-pin-start draws
 * one), keyfile the receiver's key file ("" for a key derived from the device id). report_client_request admits
 * every client. Returns 0, or -1 with a message on stderr.
 */
int uxplay_harness_start(uxplay_harness *harness, int pin_pw, const char *keyfile);

/* Stops the server and frees everything. */
void uxplay_harness_stop(uxplay_harness *harness);

/* Waits until display_pin was called count times; false after timeout_ms. */
bool uxplay_harness_wait_pins(uxplay_harness *harness, int count, int timeout_ms);

/* Waits until video_flush was called count times; false after timeout_ms. */
bool uxplay_harness_wait_flushes(uxplay_harness *harness, int count, int timeout_ms);

/*
 * Sends one request to 127.0.0.1:port and reads the response. body may be NULL. The response body (malloc'd,
 * caller frees) and its length are returned through body_out; status gets the status code. Returns 0 or -1.
 */
int uxplay_harness_request(unsigned short port, const char *request_head, const void *body, size_t body_len,
                           int *status, char **body_out, size_t *body_out_len, char *content_type,
                           size_t content_type_size);

/* Opens a connection to 127.0.0.1:port (10 s receive timeout). Returns the socket, or -1. */
int uxplay_harness_connect(unsigned short port);

/*
 * Whether a local socket can be bound to the IPv4 address source (port chosen by the system). The tests that stand
 * for another host connect from 127.0.0.2: Linux routes all of 127.0.0.0/8 to the loopback interface, macOS and
 * Windows only 127.0.0.1 unless an alias is added, so those tests skip, with that reason, where this is false.
 */
bool uxplay_harness_source_available(const char *source);

/*
 * Sends one request on an open connection and reads its response, as uxplay_harness_request does. lib/ keeps a
 * pairing session per connection, so the steps of one pairing are sent on the same connection.
 */
int uxplay_harness_exchange(int fd, const char *request_head, const void *body, size_t body_len, int *status,
                            char **body_out, size_t *body_out_len, char *content_type, size_t content_type_size);

#endif /* AIRCAST_TESTS_LIB_UXPLAY_HARNESS_H */
