/* Moonie AirCast: a fake ac_mdns_port for the lib/ tests. */
#include "fake_mdns.h"

#include <stdio.h>
#include <string.h>

static int fake_register(void *ctx, uint32_t token, const char *name, const char *regtype, uint16_t port,
                         const uint8_t *txt, size_t len) {
    fake_mdns *fake = ctx;
    pthread_mutex_lock(&fake->lock);
    if (fake->fail_with != AC_OK) {
        int result = fake->fail_with;
        pthread_mutex_unlock(&fake->lock);
        return result;
    }
    if (fake->count == FAKE_MDNS_MAX || len > sizeof(fake->services[0].txt)) {
        pthread_mutex_unlock(&fake->lock);
        return AC_ERR_NOMEM;
    }
    fake_mdns_service *service = &fake->services[fake->count++];
    memset(service, 0, sizeof(*service));
    service->token = token;
    snprintf(service->name, sizeof(service->name), "%s", name);
    snprintf(service->regtype, sizeof(service->regtype), "%s", regtype);
    service->port = port;
    if (len > 0) {
        memcpy(service->txt, txt, len);
    }
    service->txt_len = len;
    pthread_mutex_unlock(&fake->lock);
    return AC_OK;
}

static void fake_unregister(void *ctx, uint32_t token) {
    fake_mdns *fake = ctx;
    pthread_mutex_lock(&fake->lock);
    for (size_t i = 0; i < fake->count; i++) {
        if (fake->services[i].token == token) {
            fake->services[i].unregistered++;
        }
    }
    if (fake->unregistered_count < FAKE_MDNS_MAX) {
        fake->unregistered[fake->unregistered_count++] = token;
    }
    pthread_mutex_unlock(&fake->lock);
}

void fake_mdns_init(fake_mdns *fake) {
    memset(fake, 0, sizeof(*fake));
    pthread_mutex_init(&fake->lock, NULL);
    fake->port.size = sizeof(fake->port);
    fake->port.ctx = fake;
    fake->port.register_service = fake_register;
    fake->port.unregister = fake_unregister;
    fake->fail_with = AC_OK;
}

void fake_mdns_destroy(fake_mdns *fake) {
    pthread_mutex_destroy(&fake->lock);
}

const fake_mdns_service *fake_mdns_find(fake_mdns *fake, const char *regtype) {
    const fake_mdns_service *found = NULL;
    pthread_mutex_lock(&fake->lock);
    for (size_t i = fake->count; i > 0; i--) {
        if (strcmp(fake->services[i - 1].regtype, regtype) == 0) {
            found = &fake->services[i - 1];
            break;
        }
    }
    pthread_mutex_unlock(&fake->lock);
    return found;
}
