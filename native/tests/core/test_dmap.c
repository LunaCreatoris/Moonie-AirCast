/* Track metadata: DMAP parsing (valid, malformed, fuzzed), progress, cover image cap. */
#include <stdlib.h>

#include "aircast/aircast.h"
#include "ac_dmap.h"
#include "check.h"

/* A small DMAP writer for the tests. */
typedef struct dmap_buf {
    uint8_t data[4096];
    size_t len;
} dmap_buf;

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t) (v >> 24);
    p[1] = (uint8_t) (v >> 16);
    p[2] = (uint8_t) (v >> 8);
    p[3] = (uint8_t) v;
}

static void item(dmap_buf *b, const char *tag, const void *data, size_t len) {
    memcpy(b->data + b->len, tag, 4);
    put32(b->data + b->len + 4, (uint32_t) len);
    memcpy(b->data + b->len + 8, data, len);
    b->len += 8 + len;
}

static void text(dmap_buf *b, const char *tag, const char *s) {
    item(b, tag, s, strlen(s));
}

/* Wraps everything written since start in a container tag. */
static void wrap(dmap_buf *b, size_t start, const char *tag) {
    size_t inner = b->len - start;
    memmove(b->data + start + 8, b->data + start, inner);
    memcpy(b->data + start, tag, 4);
    put32(b->data + start + 4, (uint32_t) inner);
    b->len += 8;
}

static void sample(dmap_buf *b) {
    b->len = 0;
    uint8_t kind = 2;
    item(b, "mikd", &kind, 1);
    text(b, "asal", "Album \xC3\xA9t\xC3\xA9");
    text(b, "asar", "Artist");
    uint8_t ms[4];
    put32(ms, 215000);
    item(b, "astm", ms, 4);
    text(b, "minm", "Title");
    text(b, "asgn", "Genre");
    wrap(b, 0, "mlit");
}

static void parse_sample(void) {
    dmap_buf b;
    sample(&b);
    ac_track_meta m;
    CHECK_INT(ac_dmap_parse(b.data, b.len, &m), AC_OK);
    CHECK_STR(m.title, "Title");
    CHECK_STR(m.artist, "Artist");
    CHECK_STR(m.album, "Album \xC3\xA9t\xC3\xA9");
    CHECK_INT(m.duration_ms, 215000);
    /* Nested containers, items not wrapped at all. */
    size_t start = 0;
    b.len = 0;
    text(&b, "minm", "Top");
    start = b.len;
    text(&b, "asar", "Deep");
    wrap(&b, start, "mlit");
    wrap(&b, start, "mlcl");
    wrap(&b, start, "cmst");
    CHECK_INT(ac_dmap_parse(b.data, b.len, &m), AC_OK);
    CHECK_STR(m.title, "Top");
    CHECK_STR(m.artist, "Deep");
    CHECK_STR(m.album, "");
    CHECK_INT(m.duration_ms, -1);
    /* Empty: valid and clears. */
    CHECK_INT(ac_dmap_parse(NULL, 0, &m), AC_OK);
    CHECK_STR(m.title, "");
}

static void parse_malformed(void) {
    dmap_buf b;
    sample(&b);
    ac_track_meta m;
    /* Every truncation of a valid buffer is either valid (an item boundary) or rejected, never read past. */
    for (size_t cut = 1; cut < b.len; cut++) {
        uint8_t *copy = malloc(cut);
        memcpy(copy, b.data, cut);
        int rc = ac_dmap_parse(copy, cut, &m);
        CHECK(rc == AC_ERR_INVALID); /* the outer mlit always overruns */
        CHECK_STR(m.title, "");
        CHECK_STR(m.artist, "");
        free(copy);
    }
    /* A length beyond the buffer. */
    b.len = 0;
    text(&b, "minm", "x");
    put32(b.data + 4, 0xFFFFFFFFu);
    CHECK_INT(ac_dmap_parse(b.data, b.len, &m), AC_ERR_INVALID);
    CHECK_INT(ac_dmap_parse(NULL, 3, &m), AC_ERR_INVALID);
    /* Too deep. */
    b.len = 0;
    text(&b, "minm", "deep");
    for (int i = 0; i <= AC_DMAP_MAX_DEPTH; i++) {
        wrap(&b, 0, "mlit");
    }
    CHECK_INT(ac_dmap_parse(b.data, b.len, &m), AC_ERR_INVALID);
    CHECK_STR(m.title, "");
    /* One level less is fine. */
    b.len = 0;
    text(&b, "minm", "deep");
    for (int i = 0; i < AC_DMAP_MAX_DEPTH; i++) {
        wrap(&b, 0, "mlit");
    }
    CHECK_INT(ac_dmap_parse(b.data, b.len, &m), AC_OK);
    CHECK_STR(m.title, "deep");
    /* A wrong-size duration is ignored. */
    b.len = 0;
    item(&b, "astm", "\x01\x02", 2);
    CHECK_INT(ac_dmap_parse(b.data, b.len, &m), AC_OK);
    CHECK_INT(m.duration_ms, -1);
}

static void text_cleanup(void) {
    dmap_buf b;
    ac_track_meta m;
    /* Invalid UTF-8, a control character and an overlong form become U+FFFD; an embedded NUL ends the text. */
    b.len = 0;
    item(&b, "minm", "a\xFF" "b\x01" "c\xC0\xAF" "d", 8);
    item(&b, "asar", "left\0right", 10);
    item(&b, "asal", "\xF0\x9F\x8E\xB5 \xED\xA0\x80", 8); /* a 4-byte character, then a surrogate */
    CHECK_INT(ac_dmap_parse(b.data, b.len, &m), AC_OK);
    CHECK_STR(m.title, "a\xEF\xBF\xBD" "b\xEF\xBF\xBD" "c\xEF\xBF\xBD\xEF\xBF\xBD" "d");
    CHECK_STR(m.artist, "left");
    CHECK_STR(m.album, "\xF0\x9F\x8E\xB5 \xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD");
    /* Long text is cut on a character boundary. */
    char longtext[600];
    for (int i = 0; i < 300; i++) {
        longtext[2 * i] = (char) 0xC3;
        longtext[2 * i + 1] = (char) 0xA9;
    }
    b.len = 0;
    item(&b, "minm", longtext, 600);
    CHECK_INT(ac_dmap_parse(b.data, b.len, &m), AC_OK);
    CHECK_INT(strlen(m.title), AC_DMAP_TEXT_MAX - 2);
    CHECK((uint8_t) m.title[AC_DMAP_TEXT_MAX - 3] == 0xA9);
    /* A character cut by the end of its item is replaced. */
    b.len = 0;
    item(&b, "minm", "ab\xE2\x82", 4);
    CHECK_INT(ac_dmap_parse(b.data, b.len, &m), AC_OK);
    CHECK_STR(m.title, "ab\xEF\xBF\xBD\xEF\xBF\xBD");
}

static uint32_t g_seed = 0xC0FFEEu;

static uint32_t next_rand(void) {
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return g_seed;
}

/* Every parsed text is valid UTF-8 without control characters, NUL-terminated within its field. */
static void check_clean(const char *s) {
    size_t n = strnlen(s, AC_DMAP_TEXT_MAX);
    CHECK(n < AC_DMAP_TEXT_MAX);
    for (size_t i = 0; i < n; i++) {
        CHECK((uint8_t) s[i] >= 0x20 && (uint8_t) s[i] != 0x7F);
    }
}

static void fuzz(void) {
    dmap_buf b;
    ac_track_meta m;
    int ok = 0;
    for (int round = 0; round < 20000; round++) {
        size_t len;
        uint8_t *buf;
        if (round % 2 == 0) {
            /* Random bytes, with plausible tags now and then. */
            len = next_rand() % 300;
            buf = malloc(len ? len : 1);
            for (size_t i = 0; i < len; i++) {
                buf[i] = (uint8_t) next_rand();
            }
            if (len >= 8 && next_rand() % 2) {
                memcpy(buf, next_rand() % 2 ? "mlit" : "minm", 4);
                put32(buf + 4, next_rand() % (uint32_t) len);
            }
        } else {
            /* A valid buffer with a few bytes flipped. */
            sample(&b);
            len = b.len;
            buf = malloc(len);
            memcpy(buf, b.data, len);
            int flips = 1 + (int) (next_rand() % 4);
            for (int i = 0; i < flips; i++) {
                buf[next_rand() % len] = (uint8_t) next_rand();
            }
        }
        int rc = ac_dmap_parse(buf, len, &m);
        CHECK(rc == AC_OK || rc == AC_ERR_INVALID);
        if (rc == AC_OK) {
            ok++;
        }
        check_clean(m.title);
        check_clean(m.artist);
        check_clean(m.album);
        free(buf);
    }
    fprintf(stderr, "fuzz: %d of 20000 accepted\n", ok);
    CHECK(ok > 0);
}

static void progress(void) {
    ac_progress p;
    CHECK_INT(ac_progress_position_ms(&(ac_progress){0}, 0, true), -1);
    /* 44100 Hz: start 1000, current +441000 (10 s), end +8820000 (200 s). */
    CHECK_INT(ac_progress_set(&p, 1000, 1000 + 441000, 1000 + 8820000, 44100, 5000000000LL), AC_OK);
    CHECK(p.known);
    CHECK_INT(p.position_ms, 10000);
    CHECK_INT(p.duration_ms, 200000);
    /* Extrapolated while playing, frozen while paused, capped at the duration. */
    CHECK_INT(ac_progress_position_ms(&p, 5000000000LL + 2500000000LL, true), 12500);
    CHECK_INT(ac_progress_position_ms(&p, 5000000000LL + 2500000000LL, false), 10000);
    CHECK_INT(ac_progress_position_ms(&p, 5000000000LL + 900000000000LL, true), 200000);
    CHECK_INT(ac_progress_position_ms(&p, 4000000000LL, true), 10000);
    ac_progress_rebase(&p, 5000000000LL + 3000000000LL);
    CHECK_INT(ac_progress_position_ms(&p, 5000000000LL + 60000000000LL, false), 13000);
    /* RTP counters wrap. */
    CHECK_INT(ac_progress_set(&p, 0xFFFFFF00u, 0xFFFFFF00u + 44100u, 0xFFFFFF00u + 441000u, 44100, 0), AC_OK);
    CHECK_INT(p.position_ms, 1000);
    CHECK_INT(p.duration_ms, 10000);
    /* Out of range: clamped to the nearest edge. */
    CHECK_INT(ac_progress_set(&p, 1000, 900, 1000 + 441000, 44100, 0), AC_OK);
    CHECK_INT(p.position_ms, 0);
    CHECK_INT(ac_progress_set(&p, 1000, 1000 + 500000, 1000 + 441000, 44100, 0), AC_OK);
    CHECK_INT(p.position_ms, 10000);
    /* Invalid. */
    CHECK_INT(ac_progress_set(&p, 5, 5, 5, 44100, 0), AC_ERR_INVALID);
    CHECK(!p.known);
    CHECK_INT(ac_progress_set(&p, 0, 1, 2, 0, 0), AC_ERR_INVALID);
    CHECK_INT(ac_progress_position_ms(&p, 0, true), -1);
    ac_progress_rebase(&p, 10);
    CHECK(!p.known);
}

static void cover_cap(void) {
    ac_cover c;
    ac_cover_init(&c);
    size_t len = 99;
    uint8_t small[8];
    CHECK_INT(ac_cover_copy(&c, small, sizeof(small), &len), AC_ERR_NOT_FOUND);
    CHECK_INT(len, 0);

    uint8_t *big = malloc(AC_COVER_ART_MAX + 1);
    for (size_t i = 0; i <= AC_COVER_ART_MAX; i++) {
        big[i] = (uint8_t) (i * 7);
    }
    /* Exactly the cap is kept. */
    CHECK_INT(ac_cover_set(&c, big, AC_COVER_ART_MAX), AC_OK);
    CHECK_INT(c.generation, 1);
    uint8_t *out = malloc(AC_COVER_ART_MAX);
    CHECK_INT(ac_cover_copy(&c, out, AC_COVER_ART_MAX, &len), 1);
    CHECK_INT(len, AC_COVER_ART_MAX);
    CHECK(memcmp(out, big, AC_COVER_ART_MAX) == 0);
    /* One byte more is ignored: the previous image stays. */
    CHECK_INT(ac_cover_set(&c, big, AC_COVER_ART_MAX + 1), AC_ERR_INVALID);
    CHECK_INT(c.generation, 1);
    CHECK_INT(c.len, AC_COVER_ART_MAX);
    /* Too small a buffer: nothing copied, the size told. */
    memset(small, 0xAA, sizeof(small));
    CHECK_INT(ac_cover_copy(&c, small, sizeof(small), &len), AC_ERR_INVALID);
    CHECK_INT(len, AC_COVER_ART_MAX);
    CHECK_INT(small[0], 0xAA);
    CHECK_INT(ac_cover_copy(&c, NULL, AC_COVER_ART_MAX, NULL), AC_ERR_INVALID);
    /* Replace with a small one, then clear. */
    CHECK_INT(ac_cover_set(&c, (const uint8_t *) "\xFF\xD8\xFF", 3), AC_OK);
    CHECK_INT(ac_cover_copy(&c, small, sizeof(small), &len), 2);
    CHECK_INT(len, 3);
    CHECK_INT(small[2], 0xFF);
    CHECK_INT(ac_cover_set(&c, NULL, 0), AC_OK);
    CHECK_INT(c.generation, 3);
    CHECK_INT(ac_cover_copy(&c, small, sizeof(small), &len), AC_ERR_NOT_FOUND);
    CHECK_INT(len, 0);
    /* The generation wraps to 0, never negative. */
    c.generation = INT32_MAX;
    CHECK_INT(ac_cover_set(&c, (const uint8_t *) "x", 1), AC_OK);
    CHECK_INT(c.generation, 0);
    ac_cover_free(&c);
    CHECK(c.data == NULL);
    free(big);
    free(out);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"parse_sample", parse_sample},
        {"parse_malformed", parse_malformed},
        {"text_cleanup", text_cleanup},
        {"fuzz", fuzz},
        {"progress", progress},
        {"cover_cap", cover_cap},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
