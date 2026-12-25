/*
 * Moonie AirCast native core: the built-in paired client store, one text file.
 *
 * Format (UTF-8, LF): the header line "aircast-store 1", then one record per line with six fields separated by a
 * tab: device id, public key (base64), name, paired at, expires at (seconds since the Unix epoch, 0 = never),
 * blocked (0 or 1). In the text fields a backslash, tab, LF and CR are written \\, \t, \n and \r.
 * Every change rewrites the file atomically: <path>.tmp is written, synced, then renamed over <path>.
 * A file that cannot be read whole (bad header, unknown version, bad record) is renamed to <path>.corrupt; the
 * records that could be read are kept and saved again.
 * The store holds at most AC_STORE_MAX_DEVICES records. When it is full, adding a new device first drops the
 * records that are not blocked and expired at or before the new record's paired_at; it is refused (AC_ERR_NOMEM)
 * only when nothing could be dropped.
 */
#ifndef AIRCAST_CORE_STORE_FILE_H
#define AIRCAST_CORE_STORE_FILE_H

#include "aircast/aircast.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AC_STORE_HEADER "aircast-store 1"
#define AC_STORE_MAX_DEVICES 256u

typedef struct ac_file_store ac_file_store;

/*
 * Opens (or starts) the store at path. *status is AC_OK when the file was missing or read whole, AC_ERR_IO when
 * it was corrupt (moved aside) and AC_ERR_UNSUPPORTED when it has a newer version (moved aside too).
 * Returns NULL only when memory runs out or path is NULL.
 */
ac_file_store *ac_file_store_open(const char *path, int *status);
void ac_file_store_close(ac_file_store *store);

/* The ac_store port backed by this store; valid until ac_file_store_close. */
const ac_store *ac_file_store_port(ac_file_store *store);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_CORE_STORE_FILE_H */
