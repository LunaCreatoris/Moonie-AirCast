/* The built-in paired client store: round trip, atomic save, corruption, newer version, expiry, blocked. */
#define _GNU_SOURCE
#include <stdio.h>
#include <unistd.h>

#include "ac_store_file.h"
#include "check.h"
#include "fakes.h"

static char g_dir[512];
static char g_path[600];

static void setup(void) {
    make_temp_dir(g_dir, sizeof(g_dir));
    snprintf(g_path, sizeof(g_path), "%s/paired.txt", g_dir);
}

static void teardown(void) {
    remove_tree(g_dir);
}

static ac_paired_device device(const char *id, const char *key, const char *name, int64_t at, int64_t until) {
    ac_paired_device d;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    snprintf(d.device_id, sizeof(d.device_id), "%s", id);
    snprintf(d.pubkey_b64, sizeof(d.pubkey_b64), "%s", key);
    snprintf(d.name, sizeof(d.name), "%s", name);
    d.paired_at = at;
    d.expires_at = until;
    return d;
}

static void write_file(const char *text) {
    FILE *f = fopen(g_path, "wb");
    CHECK(f);
    fputs(text, f);
    fclose(f);
}

static bool exists(const char *suffix) {
    char p[700];
    snprintf(p, sizeof(p), "%s%s", g_path, suffix);
    return access(p, F_OK) == 0;
}

static size_t count(const ac_store *s) {
    size_t n = 99;
    CHECK_INT(s->list(s->ctx, NULL, 0, &n), AC_OK);
    return n;
}

static void round_trip_keeps_every_field(void) {
    setup();
    int status = -99;
    ac_file_store *fs = ac_file_store_open(g_path, &status);
    CHECK(fs);
    CHECK_INT(status, AC_OK); /* no file yet */
    const ac_store *s = ac_file_store_port(fs);
    CHECK_INT(count(s), 0);
    ac_paired_device a = device("AA:BB:CC:DD:EE:01", "a2V5LW9uZQ==", "Phone\tof\\Ann\nline \xC3\xA9", 100, 200);
    ac_paired_device b = device("AA:BB:CC:DD:EE:02", "a2V5LXR3bw==", "", 300, 0);
    CHECK_INT(s->add(s->ctx, &a), AC_OK);
    CHECK_INT(s->add(s->ctx, &b), AC_OK);
    CHECK_INT(s->set_blocked(s->ctx, b.device_id, true), AC_OK);
    CHECK(!exists(".tmp"));
    ac_file_store_close(fs);

    fs = ac_file_store_open(g_path, &status);
    CHECK_INT(status, AC_OK);
    s = ac_file_store_port(fs);
    ac_paired_device out[4];
    size_t n = 0;
    CHECK_INT(s->list(s->ctx, out, 4, &n), AC_OK);
    CHECK_INT(n, 2);
    CHECK_STR(out[0].device_id, a.device_id);
    CHECK_STR(out[0].pubkey_b64, a.pubkey_b64);
    CHECK_STR(out[0].name, a.name);
    CHECK_INT(out[0].paired_at, 100);
    CHECK_INT(out[0].expires_at, 200);
    CHECK(!out[0].blocked);
    CHECK_STR(out[1].name, "");
    CHECK(out[1].blocked);
    CHECK_INT(out[1].expires_at, 0);

    /* list reports the total even when fewer entries fit */
    CHECK_INT(s->list(s->ctx, out, 1, &n), AC_OK);
    CHECK_INT(n, 2);
    ac_file_store_close(fs);

    FILE *f = fopen(g_path, "rb");
    char line[64] = {0};
    CHECK(fgets(line, sizeof(line), f));
    fclose(f);
    CHECK_STR(line, "aircast-store 1\n");
    teardown();
}

static void add_replaces_same_device_and_remove(void) {
    setup();
    ac_file_store *fs = ac_file_store_open(g_path, NULL);
    const ac_store *s = ac_file_store_port(fs);
    ac_paired_device a = device("id-1", "key-1", "One", 1, 0);
    CHECK_INT(s->add(s->ctx, &a), AC_OK);
    a = device("id-1", "key-2", "One again", 2, 0);
    CHECK_INT(s->add(s->ctx, &a), AC_OK);
    CHECK_INT(count(s), 1);
    CHECK_INT(s->check(s->ctx, "id-1", "key-1", 10), AC_ERR_NOT_FOUND);
    CHECK_INT(s->check(s->ctx, "id-1", "key-2", 10), AC_OK);
    CHECK_INT(s->touch(s->ctx, "id-1", 10), AC_OK);
    CHECK_INT(s->touch(s->ctx, "id-9", 10), AC_ERR_NOT_FOUND);
    CHECK_INT(s->remove(s->ctx, "id-9"), AC_ERR_NOT_FOUND);
    CHECK_INT(s->set_blocked(s->ctx, "id-9", true), AC_ERR_NOT_FOUND);
    CHECK_INT(s->remove(s->ctx, "id-1"), AC_OK);
    CHECK_INT(count(s), 0);
    ac_file_store_close(fs);
    fs = ac_file_store_open(g_path, NULL);
    CHECK_INT(count(ac_file_store_port(fs)), 0);
    ac_file_store_close(fs);
    teardown();
}

static void add_refuses_bad_records(void) {
    setup();
    ac_file_store *fs = ac_file_store_open(g_path, NULL);
    const ac_store *s = ac_file_store_port(fs);
    ac_paired_device a = device("", "key", "x", 1, 0);
    CHECK_INT(s->add(s->ctx, &a), AC_ERR_INVALID);
    a = device("has space", "key", "x", 1, 0);
    CHECK_INT(s->add(s->ctx, &a), AC_ERR_INVALID);
    a = device("id", "", "x", 1, 0);
    CHECK_INT(s->add(s->ctx, &a), AC_ERR_INVALID);
    a = device("id", "key", "x", -1, 0);
    CHECK_INT(s->add(s->ctx, &a), AC_ERR_INVALID);
    CHECK_INT(s->add(s->ctx, NULL), AC_ERR_INVALID);
    CHECK_INT(count(s), 0);
    ac_file_store_close(fs);
    teardown();
}

static void expiry_and_blocked_in_check(void) {
    setup();
    ac_file_store *fs = ac_file_store_open(g_path, NULL);
    const ac_store *s = ac_file_store_port(fs);
    ac_paired_device a = device("id-1", "key-1", "One", 1000, 2000);
    CHECK_INT(s->add(s->ctx, &a), AC_OK);
    CHECK_INT(s->check(s->ctx, "id-1", "key-1", 1999), AC_OK);
    CHECK_INT(s->check(s->ctx, "id-1", "key-1", 2000), AC_ERR_NOT_FOUND); /* expired at expires_at */
    ac_paired_device b = device("id-2", "key-2", "Two", 1000, 0);
    CHECK_INT(s->add(s->ctx, &b), AC_OK);
    CHECK_INT(s->check(s->ctx, "id-2", "key-2", INT64_MAX), AC_OK); /* never expires */
    CHECK_INT(s->set_blocked(s->ctx, "id-2", true), AC_OK);
    CHECK_INT(s->check(s->ctx, "id-2", "key-2", 1001), AC_ERR_NOT_FOUND);
    CHECK_INT(s->set_blocked(s->ctx, "id-2", false), AC_OK);
    CHECK_INT(s->check(s->ctx, "id-2", "key-2", 1001), AC_OK);
    CHECK_INT(s->check(s->ctx, "id-2", "wrong", 1001), AC_ERR_NOT_FOUND);
    CHECK_INT(s->check(s->ctx, "nobody", "key-2", 1001), AC_ERR_NOT_FOUND);
    CHECK_INT(s->check(s->ctx, NULL, "key-2", 1001), AC_ERR_INVALID);
    ac_file_store_close(fs);
    teardown();
}

static void corrupt_header_is_set_aside(void) {
    setup();
    write_file("garbage\nid\tkey\tname\t1\t0\t0\n");
    int status = 0;
    ac_file_store *fs = ac_file_store_open(g_path, &status);
    CHECK(fs);
    CHECK_INT(status, AC_ERR_IO);
    CHECK_INT(count(ac_file_store_port(fs)), 0);
    CHECK(exists(".corrupt"));
    ac_file_store_close(fs);
    fs = ac_file_store_open(g_path, &status); /* a fresh, valid file was written */
    CHECK_INT(status, AC_OK);
    ac_file_store_close(fs);
    teardown();
}

static void bad_records_are_skipped_good_ones_kept(void) {
    setup();
    write_file("aircast-store 1\n"
               "good-1\tkey-1\tOne\t10\t0\t0\n"
               "too\tfew\tfields\n"
               "bad-num\tkey\tx\tten\t0\t0\n"
               "bad-bool\tkey\tx\t1\t0\t2\n"
               "bad-escape\tkey\tx\\q\t1\t0\t0\n"
               "good-2\tkey-2\tTwo\\tTabs\t20\t30\t1\n");
    int status = 0;
    ac_file_store *fs = ac_file_store_open(g_path, &status);
    CHECK_INT(status, AC_ERR_IO);
    const ac_store *s = ac_file_store_port(fs);
    ac_paired_device out[8];
    size_t n = 0;
    CHECK_INT(s->list(s->ctx, out, 8, &n), AC_OK);
    CHECK_INT(n, 2);
    CHECK_STR(out[0].device_id, "good-1");
    CHECK_STR(out[1].name, "Two\tTabs");
    CHECK(out[1].blocked);
    CHECK(exists(".corrupt"));
    ac_file_store_close(fs);
    fs = ac_file_store_open(g_path, &status);
    CHECK_INT(status, AC_OK);
    CHECK_INT(count(ac_file_store_port(fs)), 2);
    ac_file_store_close(fs);
    teardown();
}

static void truncated_last_line_and_empty_file(void) {
    setup();
    write_file("aircast-store 1\ngood\tkey\tOne\t10\t0\t0\ncut\tkey\tTw");
    int status = 0;
    ac_file_store *fs = ac_file_store_open(g_path, &status);
    CHECK_INT(status, AC_ERR_IO);
    CHECK_INT(count(ac_file_store_port(fs)), 1);
    ac_file_store_close(fs);
    write_file("");
    fs = ac_file_store_open(g_path, &status);
    CHECK_INT(status, AC_ERR_IO);
    CHECK_INT(count(ac_file_store_port(fs)), 0);
    ac_file_store_close(fs);
    teardown();
}

static void crlf_file_is_corrupt(void) {
    setup();
    write_file("aircast-store 1\r\ngood\tkey\tOne\t10\t0\t0\r\n");
    int status = 0;
    ac_file_store *fs = ac_file_store_open(g_path, &status);
    CHECK_INT(status, AC_ERR_IO);
    ac_file_store_close(fs);
    teardown();
}

static void newer_version_is_set_aside_not_overwritten(void) {
    setup();
    write_file("aircast-store 2\nwhatever\n");
    int status = 0;
    ac_file_store *fs = ac_file_store_open(g_path, &status);
    CHECK_INT(status, AC_ERR_UNSUPPORTED);
    CHECK(exists(".corrupt"));
    char aside[700];
    snprintf(aside, sizeof(aside), "%s.corrupt", g_path);
    FILE *f = fopen(aside, "rb");
    char line[64] = {0};
    CHECK(fgets(line, sizeof(line), f));
    fclose(f);
    CHECK_STR(line, "aircast-store 2\n");
    ac_file_store_close(fs);
    teardown();
}

static void failed_save_keeps_memory_unchanged(void) {
    setup();
    snprintf(g_path, sizeof(g_path), "%s/no-such-folder/paired.txt", g_dir);
    int status = 0;
    ac_file_store *fs = ac_file_store_open(g_path, &status);
    CHECK(fs);
    const ac_store *s = ac_file_store_port(fs);
    ac_paired_device a = device("id", "key", "x", 1, 0);
    CHECK_INT(s->add(s->ctx, &a), AC_ERR_IO);
    CHECK_INT(count(s), 0);
    ac_file_store_close(fs);
    CHECK(ac_file_store_open(NULL, &status) == NULL);
    teardown();
}

/*
 * A full store makes room for a new device by dropping the pairings that expired before it was paired; blocked
 * devices, live pairings and pairings that never expire stay, and the store never grows past its limit.
 */
static void full_store_drops_expired_unblocked_pairings(void) {
    setup();
    int status = 0;
    ac_file_store *fs = ac_file_store_open(g_path, &status);
    CHECK(fs);
    const ac_store *s = ac_file_store_port(fs);
    for (unsigned i = 0; i < AC_STORE_MAX_DEVICES; i++) {
        char id[32];
        snprintf(id, sizeof(id), "id-%u", i);
        /* i % 4: 0 expired, 1 expired but blocked, 2 still valid at 1000, 3 never expires */
        int64_t until = i % 4 == 0 || i % 4 == 1 ? 500 : (i % 4 == 2 ? 2000 : 0);
        ac_paired_device d = device(id, "key", "x", 1, until);
        d.blocked = i % 4 == 1;
        CHECK_INT(s->add(s->ctx, &d), AC_OK);
    }
    ac_paired_device fresh = device("new", "key", "x", 1000, 2000);
    CHECK_INT(s->add(s->ctx, &fresh), AC_OK);
    CHECK_INT(count(s), AC_STORE_MAX_DEVICES - AC_STORE_MAX_DEVICES / 4 + 1);
    ac_paired_device back[AC_STORE_MAX_DEVICES];
    size_t n = 0;
    CHECK_INT(s->list(s->ctx, back, AC_STORE_MAX_DEVICES, &n), AC_OK);
    for (size_t i = 0; i < n; i++) {
        CHECK(back[i].blocked || back[i].expires_at == 0 || back[i].expires_at > 1000);
    }
    ac_file_store_close(fs);

    /* The purge was saved: a reload sees the same records. */
    fs = ac_file_store_open(g_path, &status);
    CHECK_INT(status, AC_OK);
    s = ac_file_store_port(fs);
    CHECK_INT(count(s), n);

    /* Filled again with live pairings only: nothing to drop, the new device is refused. */
    for (size_t i = n; i < AC_STORE_MAX_DEVICES; i++) {
        char id[32];
        snprintf(id, sizeof(id), "live-%zu", i);
        ac_paired_device d = device(id, "key", "x", 1000, 0);
        CHECK_INT(s->add(s->ctx, &d), AC_OK);
    }
    ac_paired_device extra = device("extra", "key", "x", 1500, 0);
    CHECK_INT(s->add(s->ctx, &extra), AC_ERR_NOMEM);
    CHECK_INT(count(s), AC_STORE_MAX_DEVICES);
    ac_file_store_close(fs);
    teardown();
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"round_trip_keeps_every_field", round_trip_keeps_every_field},
        {"add_replaces_same_device_and_remove", add_replaces_same_device_and_remove},
        {"add_refuses_bad_records", add_refuses_bad_records},
        {"expiry_and_blocked_in_check", expiry_and_blocked_in_check},
        {"corrupt_header_is_set_aside", corrupt_header_is_set_aside},
        {"bad_records_are_skipped_good_ones_kept", bad_records_are_skipped_good_ones_kept},
        {"truncated_last_line_and_empty_file", truncated_last_line_and_empty_file},
        {"crlf_file_is_corrupt", crlf_file_is_corrupt},
        {"newer_version_is_set_aside_not_overwritten", newer_version_is_set_aside_not_overwritten},
        {"failed_save_keeps_memory_unchanged", failed_save_keeps_memory_unchanged},
        {"full_store_drops_expired_unblocked_pairings", full_store_drops_expired_unblocked_pairings},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
