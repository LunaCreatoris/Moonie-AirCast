/* Small units: UTF-8 safe text copies, the device id, unbiased random draws. */
#define _GNU_SOURCE
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ac_device_id.h"
#include "ac_internal.h"
#include "check.h"
#include "fakes.h"

static void text_copy_cuts_on_character_boundary(void) {
    char buf[6];
    ac_text_copy(buf, sizeof(buf), "abcdefgh");
    CHECK_STR(buf, "abcde");
    /* "ab" + U+00E9 (2 bytes) + U+20AC (3 bytes): 7 bytes; 5 fit, the euro sign would be split */
    ac_text_copy(buf, sizeof(buf), "ab\xC3\xA9\xE2\x82\xAC");
    CHECK_STR(buf, "ab\xC3\xA9");
    char small[4];
    ac_text_copy(small, sizeof(small), "a\xF0\x9F\x98\x80"); /* a + 4-byte emoji */
    CHECK_STR(small, "a");
    ac_text_copy(buf, sizeof(buf), NULL);
    CHECK_STR(buf, "");
    ac_text_copy(buf, sizeof(buf), "\xC3\xA9");
    CHECK_STR(buf, "\xC3\xA9");
}

static void rng_below_stays_in_range(void) {
    world w;
    world_init(&w);
    for (int i = 0; i < 10000; i++) {
        CHECK(ac_rng_below(&w.rng, 10000) < 10000);
        CHECK(ac_rng_below(&w.rng, 1) == 0);
    }
    CHECK(ac_rng_below(ac_rng_system(), 10) < 10);
    remove_tree(w.dir);
}

static void device_id_validation(void) {
    CHECK(ac_device_id_valid("02:11:22:33:44:55"));
    CHECK(ac_device_id_valid("FE:00:00:00:00:00"));
    CHECK(!ac_device_id_valid("00:11:22:33:44:55")); /* universally administered */
    CHECK(!ac_device_id_valid("03:11:22:33:44:55")); /* group address */
    CHECK(!ac_device_id_valid("02-11-22-33-44-55"));
    CHECK(!ac_device_id_valid("02:11:22:33:44"));
    CHECK(!ac_device_id_valid("02:11:22:33:44:5g"));
    CHECK(!ac_device_id_valid(""));
    CHECK(!ac_device_id_valid(NULL));
}

static void device_id_created_kept_and_repaired(void) {
    world w;
    world_init(&w);
    char path[600];
    snprintf(path, sizeof(path), "%s/device-id", w.dir);
    char first[AC_DEVICE_ID_LEN], again[AC_DEVICE_ID_LEN];
    CHECK_INT(ac_device_id_load_or_create(path, &w.rng, first, sizeof(first)), AC_OK);
    CHECK(ac_device_id_valid(first));
    for (const char *p = first; *p; p++) {
        CHECK(!(*p >= 'A' && *p <= 'F')); /* lower case */
    }
    CHECK_INT(ac_device_id_load_or_create(path, &w.rng, again, sizeof(again)), AC_OK);
    CHECK_STR(again, first); /* kept across restarts */

    char tmp[620];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    CHECK(access(tmp, F_OK) != 0); /* written through a temporary file, renamed */

    FILE *f = fopen(path, "wb");
    CHECK(f);
    fputs("not a mac\n", f);
    fclose(f);
    CHECK_INT(ac_device_id_load_or_create(path, &w.rng, again, sizeof(again)), AC_OK);
    CHECK(ac_device_id_valid(again));

    f = fopen(path, "wb");
    CHECK(f);
    fputs("0A:BB:CC:DD:EE:FF\n", f);
    fclose(f);
    CHECK_INT(ac_device_id_load_or_create(path, &w.rng, again, sizeof(again)), AC_OK);
    CHECK_STR(again, "0a:bb:cc:dd:ee:ff");
    remove_tree(w.dir);
}

static void device_id_unwritable_still_returns_an_id(void) {
    world w;
    world_init(&w);
    char path[600];
    snprintf(path, sizeof(path), "%s/missing-folder/device-id", w.dir);
    char id[AC_DEVICE_ID_LEN];
    CHECK_INT(ac_device_id_load_or_create(path, &w.rng, id, sizeof(id)), AC_ERR_IO);
    CHECK(ac_device_id_valid(id));
    CHECK_INT(ac_device_id_load_or_create(path, &w.rng, id, 4), AC_ERR_INVALID);
    CHECK_INT(ac_device_id_load_or_create(NULL, &w.rng, id, sizeof(id)), AC_ERR_INVALID);
    remove_tree(w.dir);
}

static void version_string_and_capabilities(void) {
    const char *v = ac_version_string();
    CHECK(v != NULL);
    CHECK(strncmp(v, "aircast ", 8) == 0);
    CHECK(strstr(v, "; UxPlay v1.73.7; OpenSSL 3.") != NULL);
    CHECK(strstr(v, "; libplist 2.") != NULL);
    CHECK(v == ac_version_string()); /* static storage */
    uint32_t caps = ac_capabilities();
    /* Every capability is wired: every bit in use is set, and no other. */
    CHECK_INT(caps, AC_CAP_ASK | AC_CAP_TAKEOVER | AC_CAP_DISCONNECT | AC_CAP_AUDIO | AC_CAP_AV_SYNC | AC_CAP_MUTE |
                        AC_CAP_COVER_ART | AC_CAP_NERD_VIDEO | AC_CAP_NERD_AUDIO | AC_CAP_SHOW_ON_CONNECT);
    CHECK_INT(caps, (AC_CAP_SHOW_ON_CONNECT << 1) - 1);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"text_copy_cuts_on_character_boundary", text_copy_cuts_on_character_boundary},
        {"rng_below_stays_in_range", rng_below_stays_in_range},
        {"device_id_validation", device_id_validation},
        {"device_id_created_kept_and_repaired", device_id_created_kept_and_repaired},
        {"device_id_unwritable_still_returns_an_id", device_id_unwritable_still_returns_an_id},
        {"version_string_and_capabilities", version_string_and_capabilities},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
