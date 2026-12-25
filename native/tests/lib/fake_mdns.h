/*
 * Moonie AirCast: a fake ac_mdns_port that records what it is asked to publish, for the lib/ tests.
 */
#ifndef AIRCAST_TESTS_LIB_FAKE_MDNS_H
#define AIRCAST_TESTS_LIB_FAKE_MDNS_H

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include "aircast/aircast.h"

#define FAKE_MDNS_MAX 16

typedef struct fake_mdns_service {
    uint32_t token;
    char name[256];
    char regtype[64];
    uint16_t port;
    uint8_t txt[2048];
    size_t txt_len;
    int unregistered;
} fake_mdns_service;

typedef struct fake_mdns {
    ac_mdns_port port;
    pthread_mutex_t lock;
    fake_mdns_service services[FAKE_MDNS_MAX];
    size_t count;
    int fail_with;            /* returned by register_service when not AC_OK */
    uint32_t unregistered[FAKE_MDNS_MAX];
    size_t unregistered_count;
} fake_mdns;

/* Sets up the fake; its port member is ready to bind. */
void fake_mdns_init(fake_mdns *fake);

void fake_mdns_destroy(fake_mdns *fake);

/* The service registered with that regtype, most recent first; NULL when there is none. */
const fake_mdns_service *fake_mdns_find(fake_mdns *fake, const char *regtype);

#endif /* AIRCAST_TESTS_LIB_FAKE_MDNS_H */
