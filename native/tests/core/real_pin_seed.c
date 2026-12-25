/* Moonie AirCast native core tests: a PIN pairing over the real lib/. See real_pin_seed.h. */
#define _GNU_SOURCE
#include "real_pin_seed.h"

#include <stdio.h>
#include <unistd.h>

#include "check.h"
#include "pair_client.h"
#include "uxplay_harness.h"

/* The last event of type delivered after index from, waiting up to 3 s; NULL when none came. */
static const ac_event *wait_after(world *w, ac_engine *e, int from, uint16_t type) {
    for (int i = 0; i < 300; i++) {
        ac_engine_flush_events(e);
        const ac_event *found = NULL;
        pthread_mutex_lock(&w->mu);
        for (int k = w->event_count - 1; k >= from && !found; k--) {
            if (w->events[k].type == type) {
                found = &w->events[k];
            }
        }
        pthread_mutex_unlock(&w->mu);
        if (found) {
            return found;
        }
        usleep(10000);
    }
    return NULL;
}

void real_pin_seed(world *w, ac_engine *e, uint16_t port, const char *device_id, EVP_PKEY *key, const char *name) {
    ac_engine_flush_events(e);
    pthread_mutex_lock(&w->mu);
    int before = w->event_count;
    pthread_mutex_unlock(&w->mu);

    unsigned char receiver_pk[32];
    CHECK(pair_client_server_key(port, receiver_pk));
    CHECK_INT(pair_client_post_empty(port, "/pair-pin-start"), 200);
    const ac_event *shown = wait_after(w, e, before, AC_EV_PIN_SHOWN);
    CHECK(shown);
    char pin[8];
    snprintf(pin, sizeof(pin), "%04d", (int) shown->i0);
    int fd = uxplay_harness_connect(port);
    CHECK(fd >= 0);
    pair_client_setup s = pair_client_setup_pin(fd, device_id, pin, key, receiver_pk);
    CHECK_INT(s.key_status, 200);
    pair_client_verify v = pair_client_verify_key(fd, key);
    CHECK(pair_client_verified(&v));
    int setup = pair_client_setup_session(fd, device_id, name);
    CHECK(setup != 401 && setup != 409);
    CHECK(wait_after(w, e, before, AC_EV_CLIENT_PAIRED));
    close(fd);
    CHECK(wait_after(w, e, before, AC_EV_CONN_CLOSED)); /* the last connection: its session ended */

    ac_engine_flush_events(e);
    pthread_mutex_lock(&w->mu);
    w->event_count = before; /* the seed's own events are dropped, the test's earlier ones kept */
    pthread_mutex_unlock(&w->mu);
}
