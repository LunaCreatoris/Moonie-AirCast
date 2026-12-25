/* Tests of the UTF-8 / UTF-16 converters of the JNI bridge (native/src/android/jni_text.c). */
#include <stdint.h>
#include <string.h>

#include "check.h"
#include "jni_text.h"

static size_t to16(const char *s, uint16_t *out, size_t capacity) {
    return ac_utf8_to_utf16(s, strlen(s), out, capacity);
}

static void test_ascii_and_bmp(void) {
    uint16_t out[16];
    CHECK_EQ_INT(to16("TV", out, 16), 2);
    CHECK_EQ_INT(out[0], 'T');
    CHECK_EQ_INT(out[1], 'V');
    /* U+00E9 (2 bytes), U+20AC (3 bytes). */
    CHECK_EQ_INT(to16("\xC3\xA9\xE2\x82\xAC", out, 16), 2);
    CHECK_EQ_INT(out[0], 0x00E9);
    CHECK_EQ_INT(out[1], 0x20AC);
    CHECK_EQ_INT(to16("", out, 16), 0);
    CHECK_EQ_INT(ac_utf8_to_utf16(NULL, 3, out, 16), 0);
}

static void test_supplementary_to_surrogates(void) {
    uint16_t out[8];
    /* U+1F4FA (television), 4 bytes: what *StringUTF calls would choke on. */
    CHECK_EQ_INT(to16("a\xF0\x9F\x93\xBA" "b", out, 8), 4);
    CHECK_EQ_INT(out[0], 'a');
    CHECK_EQ_INT(out[1], 0xD83D);
    CHECK_EQ_INT(out[2], 0xDCFA);
    CHECK_EQ_INT(out[3], 'b');
}

static void test_malformed_becomes_replacement(void) {
    uint16_t out[16];
    /* Stray continuation byte, invalid lead byte. */
    CHECK_EQ_INT(to16("\x80" "\xFF", out, 16), 2);
    CHECK_EQ_INT(out[0], 0xFFFD);
    CHECK_EQ_INT(out[1], 0xFFFD);
    /* Overlong "/" (C0 AF): each byte becomes one replacement. */
    CHECK_EQ_INT(to16("\xC0\xAF", out, 16), 2);
    CHECK_EQ_INT(out[0], 0xFFFD);
    /* An encoded surrogate (ED A0 80) is refused. */
    size_t n = to16("\xED\xA0\x80", out, 16);
    CHECK(n >= 1);
    CHECK_EQ_INT(out[0], 0xFFFD);
    /* A sequence cut by the end of the text. */
    n = to16("x\xE2\x82", out, 16);
    CHECK_EQ_INT(out[0], 'x');
    CHECK_EQ_INT(out[1], 0xFFFD);
    CHECK_EQ_INT(n, 3);
    /* Above U+10FFFF. */
    CHECK_EQ_INT(to16("\xF4\x90\x80\x80", out, 16) >= 1, 1);
    CHECK_EQ_INT(out[0], 0xFFFD);
}

static void test_capacity_never_splits_a_pair(void) {
    uint16_t out[3] = {0, 0, 0x7777};
    /* "a" + U+1F4FA needs 3 units; with 2, only "a" is written and the pair is left out whole. */
    CHECK_EQ_INT(to16("a\xF0\x9F\x93\xBA", out, 2), 3);
    CHECK_EQ_INT(out[0], 'a');
    CHECK_EQ_INT(out[1], 0);
    CHECK_EQ_INT(out[2], 0x7777);
    /* Measuring only. */
    CHECK_EQ_INT(ac_utf8_to_utf16("abc", 3, NULL, 0), 3);
}

static void test_utf16_to_utf8(void) {
    char out[32];
    const uint16_t text[] = {'T', 0x00E9, 0x20AC, 0xD83D, 0xDCFA};
    size_t n = ac_utf16_to_utf8(text, 5, out, sizeof out);
    CHECK_EQ_INT(n, 1 + 2 + 3 + 4);
    CHECK_EQ_STR(out, "T\xC3\xA9\xE2\x82\xAC\xF0\x9F\x93\xBA");
    /* Lone surrogates become U+FFFD. */
    const uint16_t lone[] = {0xDC00, 'x', 0xD800};
    ac_utf16_to_utf8(lone, 3, out, sizeof out);
    CHECK_EQ_STR(out, "\xEF\xBF\xBDx\xEF\xBF\xBD");
    /* NUL is kept as a real NUL byte (the text simply ends there for C). */
    const uint16_t nul[] = {'a', 0, 'b'};
    CHECK_EQ_INT(ac_utf16_to_utf8(nul, 3, out, sizeof out), 3);
    CHECK_EQ_STR(out, "a");
}

static void test_utf16_to_utf8_cuts_on_boundary(void) {
    char out[6];
    const uint16_t text[] = {'a', 'b', 0x20AC, 0xD83D, 0xDCFA};
    /* 5 usable bytes: "ab" + euro (3 bytes) fits; the 4-byte character does not and is left out whole. */
    CHECK_EQ_INT(ac_utf16_to_utf8(text, 5, out, sizeof out), 5);
    CHECK_EQ_STR(out, "ab\xE2\x82\xAC");
    char tiny[1] = {'z'};
    CHECK_EQ_INT(ac_utf16_to_utf8(text, 5, tiny, 1), 0);
    CHECK_EQ_INT(tiny[0], 0);
    CHECK_EQ_INT(ac_utf16_to_utf8(text, 5, NULL, 0), 0);
    CHECK_EQ_INT(ac_utf16_to_utf8(NULL, 0, out, sizeof out), 0);
    CHECK_EQ_STR(out, "");
}

static void test_round_trip(void) {
    const char *samples[] = {"Living room TV", "Z\xC3\xBCrich TV", "\xE6\x97\xA5\xE6\x9C\xAC",
                             "\xF0\x9F\x93\xBA \xF0\x9F\x8E\xAE", ""};
    for (size_t i = 0; i < sizeof samples / sizeof samples[0]; i++) {
        uint16_t mid[64];
        char back[128];
        size_t units = to16(samples[i], mid, 64);
        CHECK(units <= 64);
        ac_utf16_to_utf8(mid, units, back, sizeof back);
        CHECK_EQ_STR(back, samples[i]);
    }
}

static const test_case cases[] = {
    {"ascii_and_bmp", test_ascii_and_bmp},
    {"supplementary_to_surrogates", test_supplementary_to_surrogates},
    {"malformed_becomes_replacement", test_malformed_becomes_replacement},
    {"capacity_never_splits_a_pair", test_capacity_never_splits_a_pair},
    {"utf16_to_utf8", test_utf16_to_utf8},
    {"utf16_to_utf8_cuts_on_boundary", test_utf16_to_utf8_cuts_on_boundary},
    {"round_trip", test_round_trip},
};

CHECK_MAIN(cases)
