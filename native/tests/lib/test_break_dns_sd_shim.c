/*
 * Moonie AirCast breaker: TXT record edge cases of the dns_sd shim (native/src/dns_sd_shim).
 */
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "check.h"
#include "dns_sd.h"

/* Looks up key in a TXT record (case-insensitive), as a browser reads it. Returns the entry length or -1. */
static int entry_len(const TXTRecordRef *txt, const char *key) {
    const uint8_t *buf = TXTRecordGetBytesPtr(txt);
    size_t len = TXTRecordGetLength(txt);
    size_t key_len = strlen(key);
    size_t at = 0;
    while (at < len) {
        size_t n = buf[at];
        if (n >= key_len && strncasecmp((const char *)buf + at + 1, key, key_len) == 0 &&
            (n == key_len || buf[at + 1 + key_len] == '=')) {
            return (int)n;
        }
        at += 1 + n;
    }
    return -1;
}

/* Expected: a TXTRecordSetValue that fails for lack of room leaves the record as it was (old value kept). */
static void test_failed_replace_keeps_the_old_value(void) {
    uint8_t buffer[64];
    TXTRecordRef txt;
    TXTRecordCreate(&txt, sizeof(buffer), buffer);
    CHECK_INT(TXTRecordSetValue(&txt, "pk", 20, "0123456789abcdef0123"), kDNSServiceErr_NoError);
    CHECK_INT(TXTRecordSetValue(&txt, "ft", 10, "0x5A7FFFF7"), kDNSServiceErr_NoError);
    uint16_t before = TXTRecordGetLength(&txt);
    char big[60];
    memset(big, 'x', sizeof(big));
    CHECK(TXTRecordSetValue(&txt, "pk", sizeof(big), big) != kDNSServiceErr_NoError);
    CHECK_INT(TXTRecordGetLength(&txt), before);
    CHECK_INT(entry_len(&txt, "pk"), 23);
    TXTRecordDeallocate(&txt);
}

/* Expected: the same on a growing record that would pass the 65535-byte limit. */
static void test_failed_replace_at_the_size_limit_keeps_the_old_value(void) {
    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, NULL);
    char value[250];
    memset(value, 'v', sizeof(value));
    char key[16];
    int i = 0;
    for (;; i++) {
        snprintf(key, sizeof(key), "k%04d", i);
        if (TXTRecordSetValue(&txt, key, 200, value) != kDNSServiceErr_NoError) {
            break;
        }
    }
    for (int j = 0;; j++) { /* then key-only entries, until less than one more fits */
        snprintf(key, sizeof(key), "s%04d", j);
        if (TXTRecordSetValue(&txt, key, 0, NULL) != kDNSServiceErr_NoError) {
            break;
        }
    }
    CHECK(TXTRecordGetLength(&txt) > 65530);
    uint16_t before = TXTRecordGetLength(&txt);
    /* k0000 takes 207 bytes; its new value needs 255: 48 more than the room left. */
    CHECK(TXTRecordSetValue(&txt, "k0000", 248, value) != kDNSServiceErr_NoError);
    CHECK_INT(TXTRecordGetLength(&txt), before);
    CHECK(entry_len(&txt, "k0000") == 206);
    TXTRecordDeallocate(&txt);
}

/* Held: keys with '=', control or non-ASCII bytes, and entries over 255 bytes are refused; 255 exactly fits. */
static void test_bad_keys_and_entry_limit(void) {
    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, NULL);
    CHECK(TXTRecordSetValue(&txt, "a=b", 1, "1") != kDNSServiceErr_NoError);
    CHECK(TXTRecordSetValue(&txt, "a\tb", 1, "1") != kDNSServiceErr_NoError);
    CHECK(TXTRecordSetValue(&txt, "\xC3\xA9", 1, "1") != kDNSServiceErr_NoError);
    CHECK(TXTRecordSetValue(&txt, "", 1, "1") != kDNSServiceErr_NoError);
    char value[255];
    memset(value, 'z', sizeof(value));
    CHECK_INT(TXTRecordSetValue(&txt, "k", 253, value), kDNSServiceErr_NoError); /* 1 + 1 + 253 = 255 */
    CHECK(TXTRecordSetValue(&txt, "kk", 253, value) != kDNSServiceErr_NoError);   /* 256 */
    CHECK_INT(TXTRecordGetLength(&txt), 256);
    const uint8_t *bytes = TXTRecordGetBytesPtr(&txt);
    CHECK_INT(bytes[0], 255);
    TXTRecordDeallocate(&txt);
}

int main(void) {
    test_failed_replace_keeps_the_old_value();
    test_failed_replace_at_the_size_limit_keeps_the_old_value();
    test_bad_keys_and_entry_limit();
    CHECK_DONE();
}
