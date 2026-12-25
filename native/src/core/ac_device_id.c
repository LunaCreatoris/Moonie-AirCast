/* Moonie AirCast native core: the receiver's device id. See ac_device_id.h. */
#define _GNU_SOURCE
#include "ac_device_id.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "aircast/aircast.h"

static int hex_value(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    c = (char) tolower((unsigned char) c);
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return -1;
}

bool ac_device_id_valid(const char *id) {
    if (!id || strlen(id) != AC_DEVICE_ID_LEN - 1) {
        return false;
    }
    for (int i = 0; i < 17; i++) {
        if (i % 3 == 2) {
            if (id[i] != ':') {
                return false;
            }
        } else if (hex_value(id[i]) < 0) {
            return false;
        }
    }
    int first = hex_value(id[0]) * 16 + hex_value(id[1]);
    return (first & 0x02) != 0 && (first & 0x01) == 0;
}

static void lower(char *s) {
    for (; *s; s++) {
        *s = (char) tolower((unsigned char) *s);
    }
}

int ac_device_id_load_or_create(const char *path, const ac_rng *rng, char *out, size_t cap) {
    if (!path || !*path || !out || cap < AC_DEVICE_ID_LEN) {
        return AC_ERR_INVALID;
    }
    FILE *f = fopen(path, "rb");
    if (f) {
        char buf[64] = {0};
        size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) {
            buf[--n] = '\0';
        }
        if (ac_device_id_valid(buf)) {
            lower(buf);
            memcpy(out, buf, AC_DEVICE_ID_LEN);
            return AC_OK;
        }
    }

    if (!rng) {
        rng = ac_rng_system();
    }
    uint8_t mac[6];
    for (int i = 0; i < 6; i++) {
        mac[i] = (uint8_t) (rng->next(rng->ctx) & 0xFF);
    }
    mac[0] = (uint8_t) ((mac[0] | 0x02) & 0xFE); /* locally administered, unicast */
    snprintf(out, cap, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    size_t len = strlen(path);
    char *tmp = malloc(len + 5);
    if (!tmp) {
        return AC_ERR_IO;
    }
    memcpy(tmp, path, len);
    memcpy(tmp + len, ".tmp", 5);
    int rc = AC_ERR_IO;
    f = fopen(tmp, "wb");
    if (f) {
        bool ok = fprintf(f, "%s\n", out) > 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
        ok = fclose(f) == 0 && ok;
        if (ok && rename(tmp, path) == 0) {
            rc = AC_OK;
        } else {
            remove(tmp);
        }
    }
    free(tmp);
    return rc;
}
