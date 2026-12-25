/*
 * Moonie AirCast native core tests: a device paired earlier, for the engine tests over the real lib/ in PIN mode.
 *
 * In PIN mode the engine stores only the pairing whose SETUP took the code on screen (one claim, used once), so
 * register_client alone cannot seed a pairing, as it cannot happen with the real lib/. real_pin_seed runs a whole
 * PIN pairing instead, the way a phone did it earlier: pair-pin-start, the code shown, pair-setup-pin with it,
 * pair-verify and SETUP on its own connection, then that connection closed.
 */
#ifndef AIRCAST_TESTS_CORE_REAL_PIN_SEED_H
#define AIRCAST_TESTS_CORE_REAL_PIN_SEED_H

#include <openssl/evp.h>
#include <stdint.h>

#include "fakes.h"

/*
 * Pairs device_id with key on the engine e (PIN mode, real lib/ listening on 127.0.0.1:port; w is its event
 * sink). Returns once the seed's connection is closed and its session ended. The seed's own events are dropped
 * (the test's earlier ones are kept); its other traces stay: the code was used, one session number was taken.
 */
void real_pin_seed(world *w, ac_engine *e, uint16_t port, const char *device_id, EVP_PKEY *key, const char *name);

#endif /* AIRCAST_TESTS_CORE_REAL_PIN_SEED_H */
