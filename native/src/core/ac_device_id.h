/*
 * Moonie AirCast native core: the receiver's device id, a random locally administered unicast MAC address
 * ("aa:bb:cc:dd:ee:ff", lower case) kept in one file under the app's files folder so that clients see the same
 * receiver after a restart. Called by the platform layer before ac_create (ac_config.device_id).
 */
#ifndef AIRCAST_CORE_DEVICE_ID_H
#define AIRCAST_CORE_DEVICE_ID_H

#include <stdbool.h>
#include <stddef.h>

#include "ac_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Length of "aa:bb:cc:dd:ee:ff" with its NUL. */
#define AC_DEVICE_ID_LEN 18

/* True for "xx:xx:xx:xx:xx:xx" in hex (either case) with the locally administered bit set and the group bit clear. */
bool ac_device_id_valid(const char *id);

/*
 * Reads the id kept at path; when the file is missing or does not hold a valid id, makes a new one with rng
 * (NULL: system randomness) and writes it atomically (path.tmp then rename). out receives the id (cap >= 18).
 * Returns AC_OK, AC_ERR_IO when the new id could not be saved (out still holds it), AC_ERR_INVALID on bad args.
 */
int ac_device_id_load_or_create(const char *path, const ac_rng *rng, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_CORE_DEVICE_ID_H */
