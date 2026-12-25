/*
 * The core ALAC decoder (ac_alac over Apple's vendored decoder): the AirPlay configuration, bit-exact round trips
 * through Apple's vendored encoder, frames built bit by bit, and malformed, truncated and random input, which must
 * be refused or decoded without ever reading or writing out of bounds (run under ASan and UBSan by
 * test-native-asan).
 */
#include <stdint.h>

#include "ac_alac.h"
#include "alac_encoder.h"
#include "check.h"

/* UxPlay's ALAC magic cookie for AirPlay audio (an 'alac' atom around the ALACSpecificConfig). */
static const uint8_t airplay_cookie[36] = {
    0x00, 0x00, 0x00, 0x24, 'a',  'l',  'a',  'c',  0x00, 0x00, 0x00, 0x00, /* atom header */
    0x00, 0x00, 0x01, 0x60,                                                 /* frame length 352 */
    0x00, 0x10, 0x28, 0x0a, 0x0e, 0x02, 0x00, 0xff,                         /* v0, 16 bits, 40, 10, 14, 2, 255 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                         /* max frame bytes, bit rate */
    0x00, 0x00, 0xac, 0x44                                                  /* 44100 Hz */
};

#define FRAME 352u
#define MAX_PACKET 8192u

/* ---- Helpers --------------------------------------------------------------------------------------------- */

static uint32_t lcg_state;

static uint32_t lcg(void) {
    lcg_state = lcg_state * 1664525u + 1013904223u;
    return lcg_state >> 8;
}

/* A MSB-first bit writer for hand-built frames. */
typedef struct bit_writer {
    uint8_t buf[MAX_PACKET];
    size_t pos;
} bit_writer;

static void bw_init(bit_writer *w) {
    memset(w, 0, sizeof(*w));
}

static void bw_put(bit_writer *w, uint32_t value, unsigned bits) {
    for (unsigned i = 0; i < bits; i++) {
        uint32_t bit = (value >> (bits - 1 - i)) & 1u;
        w->buf[w->pos >> 3] |= (uint8_t)(bit << (7 - (w->pos & 7)));
        w->pos++;
    }
}

static size_t bw_bytes(const bit_writer *w) {
    return (w->pos + 7) / 8;
}

/* Element header: tag, instance 0, 12 unused bits, partial/shift/escape flags, optional 32-bit frame count. */
static void put_element_header(bit_writer *w, uint32_t tag, uint32_t unused, uint32_t shifted, int escape,
                               int partial, uint32_t frames) {
    bw_put(w, tag, 3);
    bw_put(w, 0, 4);
    bw_put(w, unused, 12);
    bw_put(w, ((uint32_t)(partial != 0) << 3) | (shifted << 1) | (uint32_t)(escape != 0), 4);
    if (partial) {
        bw_put(w, frames >> 16, 16);
        bw_put(w, frames & 0xffffu, 16);
    }
}

/* An uncompressed stereo frame (CPE, escape flag) carrying pcm (frames interleaved frames), ended by ID_END. */
static size_t build_escape_stereo(bit_writer *w, const int16_t *pcm, uint32_t frames, int partial) {
    bw_init(w);
    put_element_header(w, 1, 0, 0, 1, partial, frames);
    for (uint32_t i = 0; i < frames; i++) {
        bw_put(w, (uint16_t)pcm[2 * i], 16);
        bw_put(w, (uint16_t)pcm[2 * i + 1], 16);
    }
    bw_put(w, 7, 3);
    return bw_bytes(w);
}

/* A compressed stereo element header with the given parameters, followed by filler bytes. */
static size_t build_compressed_stereo(bit_writer *w, uint32_t mix_bits, uint32_t mix_res, uint32_t mode,
                                      uint32_t den_shift, uint32_t coefs) {
    bw_init(w);
    put_element_header(w, 1, 0, 0, 0, 0, 0);
    bw_put(w, mix_bits, 8);
    bw_put(w, mix_res, 8);
    for (int c = 0; c < 2; c++) {
        bw_put(w, (mode << 4) | den_shift, 8);
        bw_put(w, (4u << 5) | coefs, 8);
        for (uint32_t i = 0; i < coefs; i++) {
            bw_put(w, 0, 16);
        }
    }
    for (int i = 0; i < 64; i++) {
        bw_put(w, 0x55, 8);
    }
    return bw_bytes(w);
}

static ac_alac *open_airplay(void) {
    ac_alac *a = ac_alac_create();
    CHECK(a != NULL);
    CHECK_INT(ac_alac_open(a, NULL, 0, 44100, 2), AC_OK);
    return a;
}

/* Decodes and checks the result is either a refusal or a frame within bounds. Returns 1 when decoded. */
static int decode_any(ac_alac *a, const uint8_t *in, size_t len) {
    int16_t pcm[FRAME * 2 + 8];
    size_t frames = 12345;
    pcm[FRAME * 2] = 0x5a5a;
    int rc = ac_alac_decode(a, in, len, pcm, FRAME, &frames);
    CHECK(rc == AC_OK || rc == AC_ERR_INVALID);
    if (rc == AC_OK) {
        CHECK(frames >= 1 && frames <= FRAME);
    } else {
        CHECK_INT(frames, 0);
    }
    CHECK_INT(pcm[FRAME * 2], 0x5a5a);
    return rc == AC_OK;
}

/* Makes the test signal of the given kind: 0 sine, 1 noise, 2 full-scale square, 3 silence. */
static void make_signal(int kind, int16_t *pcm, uint32_t frames, uint32_t channels, uint32_t offset) {
    for (uint32_t i = 0; i < frames; i++) {
        for (uint32_t c = 0; c < channels; c++) {
            int32_t v = 0;
            uint32_t t = offset + i;
            switch (kind) {
            case 0: {
                /* Integer sine approximation (Bhaskara), periods of 100 and 147 frames: no libm needed. */
                uint32_t period = c == 0 ? 100u : 147u;
                int32_t x = (int32_t)(t % period) * 360 / (int32_t)period; /* degrees */
                int32_t sign = x < 180 ? 1 : -1;
                int32_t d = x % 180;
                v = sign * (4 * d * (180 - d) * 26000) / (40500 - d * (180 - d));
                break;
            }
            case 1:
                v = (int32_t)(lcg() & 0xffffu) - 32768;
                break;
            case 2:
                v = ((t / 7) & 1u) ? 32767 : -32768;
                break;
            default:
                v = 0;
                break;
            }
            pcm[i * channels + c] = (int16_t)v;
        }
    }
}

/* Header bit 0 of the first element: set when the frame is stored uncompressed. */
static int is_escape(const uint8_t *packet) {
    return (packet[2] >> 1) & 1;
}

/*
 * Encodes total frames of the given signal with Apple's encoder, packet by packet, decodes each packet with a
 * decoder opened on cookie (or the AirPlay default when cookie is NULL) and checks every sample. Returns the
 * number of uncompressed packets.
 */
static int round_trip(int kind, uint32_t channels, uint32_t total, int fast, int use_encoder_cookie) {
    test_alac_encoder *enc = test_alac_encoder_create(channels, 44100, FRAME, fast);
    CHECK(enc != NULL);
    CHECK(test_alac_max_packet(enc) <= MAX_PACKET);
    uint8_t cookie[64];
    size_t cookie_len = test_alac_cookie(enc, cookie, sizeof(cookie));
    CHECK_INT(cookie_len, AC_ALAC_COOKIE_SIZE);

    ac_alac *a = ac_alac_create();
    CHECK(a != NULL);
    ac_audio_decoder port;
    ac_alac_port(a, &port);
    CHECK_INT(port.open(port.ctx, AC_AUDIO_ALAC, use_encoder_cookie ? cookie : NULL,
                        use_encoder_cookie ? cookie_len : 0, 44100, channels),
              AC_OK);

    static int16_t in[FRAME * 2];
    static int16_t out[FRAME * 2];
    static uint8_t packet[MAX_PACKET];
    int escapes = 0;
    lcg_state = 12345u;
    for (uint32_t done = 0; done < total;) {
        uint32_t n = total - done < FRAME ? total - done : FRAME;
        make_signal(kind, in, n, channels, done);
        size_t len = 0;
        CHECK_INT(test_alac_encode(enc, in, n, packet, sizeof(packet), &len), 0);
        escapes += is_escape(packet);
        size_t frames = 0;
        memset(out, 0, sizeof(out));
        CHECK_INT(port.decode(port.ctx, packet, len, out, FRAME, &frames), AC_OK);
        CHECK_INT(frames, n);
        for (uint32_t i = 0; i < n * channels; i++) {
            if (out[i] != in[i]) {
                fprintf(stderr, "kind %d packet at %u sample %u: %d, expected %d\n", kind, done, i, out[i], in[i]);
                CHECK(out[i] == in[i]);
            }
        }
        done += n;
    }
    port.close(port.ctx);
    ac_alac_destroy(a);
    test_alac_encoder_destroy(enc);
    return escapes;
}

/* ---- Configuration -------------------------------------------------------------------------------------- */

static void airplay_cookie_known_answer(void) {
    ac_alac *a = ac_alac_create();
    CHECK(a != NULL);
    ac_alac_config c;
    CHECK_INT(ac_alac_get_config(a, &c), AC_ERR_STATE);
    /* The atom form and the bare config give the same configuration. */
    for (int bare = 0; bare < 2; bare++) {
        const uint8_t *cookie = bare ? airplay_cookie + 12 : airplay_cookie;
        size_t len = bare ? 24 : sizeof(airplay_cookie);
        CHECK_INT(ac_alac_open(a, cookie, len, 44100, 2), AC_OK);
        CHECK_INT(ac_alac_get_config(a, &c), AC_OK);
        CHECK_INT(c.frame_length, 352);
        CHECK_INT(c.compatible_version, 0);
        CHECK_INT(c.bit_depth, 16);
        CHECK_INT(c.pb, 40);
        CHECK_INT(c.mb, 10);
        CHECK_INT(c.kb, 14);
        CHECK_INT(c.channels, 2);
        CHECK_INT(c.max_run, 255);
        CHECK_INT(c.max_frame_bytes, 0);
        CHECK_INT(c.avg_bit_rate, 0);
        CHECK_INT(c.sample_rate, 44100);
    }
    /* No cookie: the same AirPlay configuration. */
    CHECK_INT(ac_alac_open(a, NULL, 0, 44100, 2), AC_OK);
    ac_alac_config d;
    CHECK_INT(ac_alac_get_config(a, &d), AC_OK);
    CHECK(memcmp(&c, &d, sizeof(c)) == 0);
    ac_alac_destroy(a);
}

static void fmtp_gives_the_airplay_cookie(void) {
    uint8_t cookie[AC_ALAC_COOKIE_SIZE];
    CHECK_INT(ac_alac_cookie_from_fmtp("96 352 0 16 40 10 14 2 255 0 0 44100", cookie), AC_OK);
    CHECK(memcmp(cookie, airplay_cookie + 12, sizeof(cookie)) == 0);
    CHECK_INT(ac_alac_cookie_from_fmtp("  96\t352 0 16 40 10 14 2 255 0 0 44100  ", cookie), AC_OK);
    CHECK(memcmp(cookie, airplay_cookie + 12, sizeof(cookie)) == 0);

    static const char *const bad[] = {
        "",
        "96 352 0 16 40 10 14 2 255 0 0",          /* 11 fields */
        "96 352 0 16 40 10 14 2 255 0 0 44100 1",  /* 13 fields */
        "96 352 0 16 40 10 14 2 255 0 0 44100x",   /* junk */
        "96 352 0 256 40 10 14 2 255 0 0 44100",   /* bit depth past 8 bits */
        "96 352 0 16 40 10 14 2 65536 0 0 44100",  /* max run past 16 bits */
        "128 352 0 16 40 10 14 2 255 0 0 44100",   /* payload type past 127 */
        "96 -352 0 16 40 10 14 2 255 0 0 44100",   /* negative */
        "96 4294967296 0 16 40 10 14 2 255 0 0 1", /* past 32 bits */
        "96 352 0 16 40 10 14 2 255 0 0 44100 ;",
        NULL,
    };
    for (size_t i = 0; bad[i]; i++) {
        CHECK_INT(ac_alac_cookie_from_fmtp(bad[i], cookie), AC_ERR_INVALID);
    }
    CHECK_INT(ac_alac_cookie_from_fmtp(NULL, cookie), AC_ERR_INVALID);
}

static void encoder_cookie_matches_airplay(void) {
    test_alac_encoder *enc = test_alac_encoder_create(2, 44100, FRAME, 0);
    CHECK(enc != NULL);
    uint8_t cookie[64];
    CHECK_INT(test_alac_cookie(enc, cookie, sizeof(cookie)), 24);
    /* Frame length, version, depth, pb, mb, kb, channels, max run, sample rate (rates and sizes aside). */
    CHECK(memcmp(cookie, airplay_cookie + 12, 12) == 0);
    CHECK(memcmp(cookie + 20, airplay_cookie + 32, 4) == 0);
    test_alac_encoder_destroy(enc);
}

static void unsupported_configurations_are_refused(void) {
    ac_alac *a = ac_alac_create();
    CHECK(a != NULL);
    uint8_t c[24];
    struct {
        int offset;
        uint8_t value;
    } edits[] = {
        {5, 24},    /* 24-bit */
        {5, 20},    /* 20-bit */
        {4, 1},     /* compatible version 1 */
        {9, 3},     /* 3 channels */
        {9, 0},     /* no channel */
        {8, 0},     /* kb 0 */
        {8, 15},    /* kb above 14 */
        {2, 0x11},  /* frame length 4448 */
        {23, 0x45}, /* 44101 Hz: does not match the sample rate asked for */
    };
    for (size_t i = 0; i < sizeof(edits) / sizeof(edits[0]); i++) {
        memcpy(c, airplay_cookie + 12, sizeof(c));
        c[edits[i].offset] = edits[i].value;
        CHECK_INT(ac_alac_open(a, c, sizeof(c), 44100, 2), AC_ERR_INVALID);
    }
    /* Frame length 0, 31 and 4097. */
    memcpy(c, airplay_cookie + 12, sizeof(c));
    memset(c, 0, 4);
    CHECK_INT(ac_alac_open(a, c, sizeof(c), 44100, 2), AC_ERR_INVALID);
    c[3] = 31;
    CHECK_INT(ac_alac_open(a, c, sizeof(c), 44100, 2), AC_ERR_INVALID);
    c[2] = 0x10;
    c[3] = 0x01;
    CHECK_INT(ac_alac_open(a, c, sizeof(c), 44100, 2), AC_ERR_INVALID);
    /* Bounds: 32 and 4096 are accepted. */
    c[2] = 0x10;
    c[3] = 0x00;
    CHECK_INT(ac_alac_open(a, c, sizeof(c), 44100, 2), AC_OK);
    c[2] = 0x00;
    c[3] = 0x20;
    CHECK_INT(ac_alac_open(a, c, sizeof(c), 44100, 2), AC_OK);

    /* The configuration must match the stream's rate and channels. */
    CHECK_INT(ac_alac_open(a, airplay_cookie, sizeof(airplay_cookie), 48000, 2), AC_ERR_INVALID);
    CHECK_INT(ac_alac_open(a, airplay_cookie, sizeof(airplay_cookie), 44100, 1), AC_ERR_INVALID);
    CHECK_INT(ac_alac_open(a, NULL, 0, 0, 2), AC_ERR_INVALID);
    CHECK_INT(ac_alac_open(a, NULL, 0, 44100, 3), AC_ERR_INVALID);
    CHECK_INT(ac_alac_open(a, NULL, 0, 44100, 258), AC_ERR_INVALID);
    /* Short cookies, bare or in their atom. */
    CHECK_INT(ac_alac_open(a, airplay_cookie + 12, 23, 44100, 2), AC_ERR_INVALID);
    CHECK_INT(ac_alac_open(a, airplay_cookie, 35, 44100, 2), AC_ERR_INVALID);
    CHECK_INT(ac_alac_open(a, airplay_cookie, 8, 44100, 2), AC_ERR_INVALID);
    CHECK_INT(ac_alac_open(a, airplay_cookie, 0, 44100, 2), AC_ERR_INVALID);
    CHECK_INT(ac_alac_open(a, NULL, 4, 44100, 2), AC_ERR_INVALID);
    CHECK_INT(ac_alac_open(NULL, NULL, 0, 44100, 2), AC_ERR_INVALID);

    /* A refused open leaves the decoder closed. */
    int16_t pcm[FRAME * 2];
    size_t frames = 0;
    uint8_t one = 0;
    CHECK_INT(ac_alac_decode(a, &one, 1, pcm, FRAME, &frames), AC_ERR_STATE);
    ac_alac_destroy(a);
}

static void port_accepts_alac_only(void) {
    ac_alac *a = ac_alac_create();
    CHECK(a != NULL);
    ac_audio_decoder port;
    memset(&port, 0xff, sizeof(port));
    ac_alac_port(a, &port);
    CHECK_INT(port.size, sizeof(ac_audio_decoder));
    CHECK(port.ctx == a);
    CHECK(port.open && port.decode && port.flush && port.close);
    CHECK_INT(port.open(port.ctx, AC_AUDIO_AAC_ELD, NULL, 0, 44100, 2), AC_ERR_UNSUPPORTED);
    CHECK_INT(port.open(port.ctx, AC_AUDIO_AAC_LC, NULL, 0, 44100, 2), AC_ERR_UNSUPPORTED);
    CHECK_INT(port.open(port.ctx, 0, NULL, 0, 44100, 2), AC_ERR_UNSUPPORTED);
    CHECK_INT(port.open(port.ctx, AC_AUDIO_ALAC, airplay_cookie, sizeof(airplay_cookie), 44100, 2), AC_OK);
    port.flush(port.ctx);
    port.close(port.ctx);
    port.close(port.ctx);
    ac_alac_port(a, NULL);
    ac_alac_destroy(a);
}

/* ---- Round trips ---------------------------------------------------------------------------------------- */

static void sine_round_trip_bit_exact(void) {
    /* 100 full packets and a partial one, with the AirPlay default and with the encoder's own cookie. */
    for (int fast = 0; fast < 2; fast++) {
        CHECK_INT(round_trip(0, 2, FRAME * 100 + 100, fast, 0), 0);
        /* A last packet of a single frame does not compress: the encoder stores it uncompressed. */
        CHECK_INT(round_trip(0, 2, FRAME * 10 + 1, fast, 1), 1);
    }
}

static void mono_round_trip_bit_exact(void) {
    test_alac_encoder *enc = test_alac_encoder_create(1, 44100, FRAME, 0);
    CHECK(enc != NULL);
    uint8_t cookie[64];
    size_t cookie_len = test_alac_cookie(enc, cookie, sizeof(cookie));
    test_alac_encoder_destroy(enc);
    CHECK_INT(cookie[9], 1);
    (void)cookie_len;
    CHECK_INT(round_trip(0, 1, FRAME * 20 + 200, 0, 1), 0);
    CHECK(round_trip(1, 1, FRAME * 5, 0, 1) > 0);
}

static void noise_and_extremes_round_trip_bit_exact(void) {
    /* White noise does not compress: the encoder stores those packets uncompressed (the escape path). */
    CHECK(round_trip(1, 2, FRAME * 20 + 5, 0, 0) > 0);
    round_trip(2, 2, FRAME * 20, 0, 0);
    round_trip(2, 2, FRAME * 20, 1, 0);
    CHECK_INT(round_trip(3, 2, FRAME * 5 + 100, 0, 0), 0);
}

/* ---- Frames built bit by bit ---------------------------------------------------------------------------- */

static void hand_built_uncompressed_frame_known_answer(void) {
    ac_alac *a = open_airplay();
    static int16_t in[FRAME * 2];
    static int16_t out[FRAME * 2];
    for (uint32_t i = 0; i < FRAME * 2; i++) {
        in[i] = (int16_t)(i * 2654435761u >> 16);
    }
    in[0] = -32768;
    in[1] = 32767;
    static bit_writer w;
    size_t len = build_escape_stereo(&w, in, FRAME, 0);
    size_t frames = 0;
    CHECK_INT(ac_alac_decode(a, w.buf, len, out, FRAME, &frames), AC_OK);
    CHECK_INT(frames, FRAME);
    CHECK(memcmp(in, out, sizeof(in)) == 0);

    /* A partial frame of 5 frames, into a buffer of exactly 5 frames. */
    len = build_escape_stereo(&w, in, 5, 1);
    int16_t small[10 + 1];
    small[10] = 0x7777;
    CHECK_INT(ac_alac_decode(a, w.buf, len, small, 5, &frames), AC_OK);
    CHECK_INT(frames, 5);
    CHECK(memcmp(in, small, 10 * sizeof(int16_t)) == 0);
    CHECK_INT(small[10], 0x7777);

    /* The same frame into 4 frames: refused, nothing written. */
    memset(small, 0, sizeof(small));
    CHECK_INT(ac_alac_decode(a, w.buf, len, small, 4, &frames), AC_ERR_INVALID);
    CHECK_INT(frames, 0);
    for (int i = 0; i < 11; i++) {
        CHECK_INT(small[i], 0);
    }

    /* Fill and data stream elements before the audio are skipped, as the decoder does. */
    bit_writer *x = &w;
    bw_init(x);
    bw_put(x, 6, 3);  /* FIL */
    bw_put(x, 3, 4);  /* 3 bytes */
    bw_put(x, 0xabcdef, 24);
    bw_put(x, 4, 3);  /* DSE */
    bw_put(x, 0, 4);  /* instance */
    bw_put(x, 1, 1);  /* byte align */
    bw_put(x, 2, 8);  /* 2 bytes */
    x->pos = (x->pos + 7) & ~(size_t)7;
    bw_put(x, 0x1234, 16);
    put_element_header(x, 1, 0, 0, 1, 1, 3);
    for (uint32_t i = 0; i < 3; i++) {
        bw_put(x, (uint16_t)in[2 * i], 16);
        bw_put(x, (uint16_t)in[2 * i + 1], 16);
    }
    bw_put(x, 7, 3);
    CHECK_INT(ac_alac_decode(a, x->buf, bw_bytes(x), out, FRAME, &frames), AC_OK);
    CHECK_INT(frames, 3);
    CHECK(memcmp(in, out, 6 * sizeof(int16_t)) == 0);
    ac_alac_destroy(a);
}

static void malformed_headers_are_refused(void) {
    ac_alac *a = open_airplay();
    static int16_t pcm[FRAME * 2];
    static bit_writer w;
    size_t frames = 0;
    int16_t zeros[FRAME * 2] = {0};

    /* Partial frame lengths: 0, one past the frame length, and the largest 32-bit value. */
    static const uint32_t lengths[] = {0, FRAME + 1, 0xffffffffu, 0x10000u};
    for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
        bw_init(&w);
        put_element_header(&w, 1, 0, 0, 1, 1, lengths[i]);
        for (int k = 0; k < 2048; k++) {
            bw_put(&w, 0, 8);
        }
        CHECK_INT(ac_alac_decode(a, w.buf, bw_bytes(&w), pcm, FRAME, &frames), AC_ERR_INVALID);
    }
    /* Shifted-off bytes (1 and 2 are only for depths above 16; 3 is never valid). */
    for (uint32_t shifted = 1; shifted <= 3; shifted++) {
        bw_init(&w);
        put_element_header(&w, 1, 0, shifted, 0, 0, 0);
        bw_put(&w, 0, 32);
        CHECK_INT(ac_alac_decode(a, w.buf, 64, pcm, FRAME, &frames), AC_ERR_INVALID);
    }
    /* Unused header bits set. */
    bw_init(&w);
    put_element_header(&w, 1, 0x800, 0, 1, 0, 0);
    CHECK_INT(ac_alac_decode(a, w.buf, 2000, pcm, FRAME, &frames), AC_ERR_INVALID);
    /* An uncompressed frame one byte short of its samples. */
    size_t len = build_escape_stereo(&w, zeros, FRAME, 0);
    CHECK_INT(ac_alac_decode(a, w.buf, len - 2, pcm, FRAME, &frames), AC_ERR_INVALID);
    /* Compressed headers the decoder cannot handle safely. */
    len = build_compressed_stereo(&w, 2, 0, 1, 9, 4); /* prediction mode 1 */
    CHECK_INT(ac_alac_decode(a, w.buf, len, pcm, FRAME, &frames), AC_ERR_INVALID);
    len = build_compressed_stereo(&w, 2, 0, 0, 0, 4); /* denominator shift 0 */
    CHECK_INT(ac_alac_decode(a, w.buf, len, pcm, FRAME, &frames), AC_ERR_INVALID);
    len = build_compressed_stereo(&w, 40, 1, 0, 9, 4); /* mix shift 40 */
    CHECK_INT(ac_alac_decode(a, w.buf, len, pcm, FRAME, &frames), AC_ERR_INVALID);
    len = build_compressed_stereo(&w, 2, 0, 0, 9, 31); /* coefficients past the end */
    CHECK_INT(ac_alac_decode(a, w.buf, 20, pcm, FRAME, &frames), AC_ERR_INVALID);
    /* Valid-looking headers over garbage entropy data: refused or decoded, never out of bounds. */
    for (uint32_t coefs = 0; coefs < 32; coefs++) {
        len = build_compressed_stereo(&w, 2, 1, 0, 9, coefs);
        decode_any(a, w.buf, len);
        decode_any(a, w.buf, len / 2);
    }

    /* Element kinds: END alone, CCE, PCE, mono elements in a stereo stream. */
    static const uint32_t tags[] = {7, 2, 5, 0, 3};
    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); i++) {
        bw_init(&w);
        put_element_header(&w, tags[i], 0, 0, 1, 0, 0);
        CHECK_INT(ac_alac_decode(a, w.buf, 2000, pcm, FRAME, &frames), AC_ERR_INVALID);
    }
    /* Fill and data stream elements running past the end, or filling the whole frame. */
    bw_init(&w);
    bw_put(&w, 6, 3);
    bw_put(&w, 15, 4);
    bw_put(&w, 255, 8);
    CHECK_INT(ac_alac_decode(a, w.buf, 40, pcm, FRAME, &frames), AC_ERR_INVALID);
    bw_init(&w);
    bw_put(&w, 4, 3);
    bw_put(&w, 0, 4);
    bw_put(&w, 0, 1);
    bw_put(&w, 255, 8);
    bw_put(&w, 255, 8);
    CHECK_INT(ac_alac_decode(a, w.buf, 300, pcm, FRAME, &frames), AC_ERR_INVALID);
    bw_init(&w);
    for (int i = 0; i < 100; i++) {
        bw_put(&w, 6, 3);
        bw_put(&w, 0, 4);
    }
    CHECK_INT(ac_alac_decode(a, w.buf, bw_bytes(&w), pcm, FRAME, &frames), AC_ERR_INVALID);

    /* Arguments. */
    uint8_t one = 0x20;
    CHECK_INT(ac_alac_decode(a, NULL, 10, pcm, FRAME, &frames), AC_ERR_INVALID);
    CHECK_INT(ac_alac_decode(a, &one, 0, pcm, FRAME, &frames), AC_ERR_INVALID);
    CHECK_INT(ac_alac_decode(a, &one, 1, NULL, FRAME, &frames), AC_ERR_INVALID);
    CHECK_INT(ac_alac_decode(a, &one, 1, pcm, FRAME, NULL), AC_ERR_INVALID);
    CHECK_INT(ac_alac_decode(NULL, &one, 1, pcm, FRAME, &frames), AC_ERR_INVALID);
    static uint8_t huge[FRAME * 4 + 2048];
    CHECK_INT(ac_alac_decode(a, huge, sizeof(huge), pcm, FRAME, &frames), AC_ERR_INVALID);
    ac_alac_destroy(a);
}

/* ---- Truncated, mutated and random input ---------------------------------------------------------------- */

/* Encodes one packet of the given signal into packet; returns its length. */
static size_t encode_one(int kind, uint32_t channels, int fast, uint8_t *packet) {
    test_alac_encoder *enc = test_alac_encoder_create(channels, 44100, FRAME, fast);
    CHECK(enc != NULL);
    static int16_t in[FRAME * 2];
    lcg_state = 777u;
    make_signal(kind, in, FRAME, channels, 0);
    size_t len = 0;
    CHECK_INT(test_alac_encode(enc, in, FRAME, packet, MAX_PACKET, &len), 0);
    test_alac_encoder_destroy(enc);
    return len;
}

static void truncated_frames_never_crash(void) {
    ac_alac *a = open_airplay();
    static uint8_t packet[MAX_PACKET];
    int decoded = 0;
    for (int kind = 0; kind < 3; kind++) {
        size_t len = encode_one(kind, 2, 0, packet);
        for (size_t cut = 1; cut < len; cut++) {
            /* A fresh copy of exactly cut bytes, so ASan sees any read past it. */
            uint8_t *copy = malloc(cut);
            CHECK(copy != NULL);
            memcpy(copy, packet, cut);
            decoded += decode_any(a, copy, cut);
            free(copy);
        }
    }
    fprintf(stderr, "truncated: %d decoded\n", decoded);
    ac_alac_destroy(a);
}

static void mutated_frames_never_crash(void) {
    ac_alac *a = open_airplay();
    ac_alac *mono = ac_alac_create();
    CHECK(mono != NULL);
    CHECK_INT(ac_alac_open(mono, NULL, 0, 44100, 1), AC_OK);
    static uint8_t packets[4][MAX_PACKET];
    size_t lens[4];
    lens[0] = encode_one(0, 2, 0, packets[0]);
    lens[1] = encode_one(0, 2, 1, packets[1]);
    lens[2] = encode_one(1, 2, 0, packets[2]);
    lens[3] = encode_one(0, 1, 0, packets[3]);
    lcg_state = 4242u;
    int decoded = 0;
    for (int iteration = 0; iteration < 20000; iteration++) {
        int which = (int)(lcg() % 4u);
        size_t len = lens[which];
        uint8_t *copy = malloc(len);
        CHECK(copy != NULL);
        memcpy(copy, packets[which], len);
        int edits = 1 + (int)(lcg() % 8u);
        for (int e = 0; e < edits; e++) {
            /* Most edits land in the header, where the decoder takes its sizes and shift counts from. */
            size_t at = (lcg() & 1u) ? lcg() % (len < 16 ? len : 16) : lcg() % len;
            if (lcg() & 1u) {
                copy[at] ^= (uint8_t)(1u << (lcg() % 8u));
            } else {
                copy[at] = (uint8_t)lcg();
            }
        }
        size_t used = (lcg() % 4u == 0) ? 1 + lcg() % len : len;
        decoded += decode_any(which == 3 ? mono : a, copy, used);
        free(copy);
    }
    /* Many mutations still pass the header checks, so the decoder's own paths run on damaged data. */
    fprintf(stderr, "mutated: %d of 20000 decoded\n", decoded);
    CHECK(decoded > 2000);
    ac_alac_destroy(mono);
    ac_alac_destroy(a);
}

static void random_frames_never_crash(void) {
    ac_alac *a = open_airplay();
    lcg_state = 99u;
    for (int iteration = 0; iteration < 5000; iteration++) {
        size_t len = 1 + lcg() % 2000u;
        uint8_t *buf = malloc(len);
        CHECK(buf != NULL);
        for (size_t i = 0; i < len; i++) {
            buf[i] = (uint8_t)lcg();
        }
        /* Half of them start like a stereo element, so they get past the tag. */
        if (iteration & 1) {
            buf[0] = (uint8_t)((buf[0] & 0x1fu) | 0x20u);
        }
        decode_any(a, buf, len);
        free(buf);
    }
    ac_alac_destroy(a);
}

/* ---- Lifecycle ------------------------------------------------------------------------------------------ */

static void lifecycle(void) {
    ac_alac_destroy(NULL);
    ac_alac_close(NULL);
    ac_alac_flush(NULL);
    ac_alac *a = ac_alac_create();
    CHECK(a != NULL);
    static int16_t in[FRAME * 2];
    static int16_t out[FRAME * 2];
    static bit_writer w;
    make_signal(0, in, FRAME, 2, 0);
    size_t len = build_escape_stereo(&w, in, FRAME, 0);
    size_t frames = 1;

    CHECK_INT(ac_alac_decode(a, w.buf, len, out, FRAME, &frames), AC_ERR_STATE);
    CHECK_INT(frames, 0);
    ac_alac_flush(a);
    ac_alac_close(a);

    CHECK_INT(ac_alac_open(a, NULL, 0, 44100, 2), AC_OK);
    CHECK_INT(ac_alac_decode(a, w.buf, len, out, FRAME, &frames), AC_OK);
    /* Flush keeps the decoder ready. */
    ac_alac_flush(a);
    CHECK_INT(ac_alac_decode(a, w.buf, len, out, FRAME, &frames), AC_OK);
    CHECK(memcmp(in, out, sizeof(in)) == 0);
    /* Reopen replaces the configuration: now mono, so the stereo frame is refused. */
    CHECK_INT(ac_alac_open(a, NULL, 0, 44100, 1), AC_OK);
    CHECK_INT(ac_alac_decode(a, w.buf, len, out, FRAME, &frames), AC_ERR_INVALID);
    /* A failed reopen leaves it closed. */
    CHECK_INT(ac_alac_open(a, NULL, 0, 44100, 5), AC_ERR_INVALID);
    CHECK_INT(ac_alac_decode(a, w.buf, len, out, FRAME, &frames), AC_ERR_STATE);
    CHECK_INT(ac_alac_open(a, NULL, 0, 44100, 2), AC_OK);
    ac_alac_close(a);
    ac_alac_close(a);
    CHECK_INT(ac_alac_decode(a, w.buf, len, out, FRAME, &frames), AC_ERR_STATE);
    /* Destroy while open releases everything (ASan checks the leaks). */
    CHECK_INT(ac_alac_open(a, NULL, 0, 44100, 2), AC_OK);
    ac_alac_destroy(a);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"airplay_cookie_known_answer", airplay_cookie_known_answer},
        {"fmtp_gives_the_airplay_cookie", fmtp_gives_the_airplay_cookie},
        {"encoder_cookie_matches_airplay", encoder_cookie_matches_airplay},
        {"unsupported_configurations_are_refused", unsupported_configurations_are_refused},
        {"port_accepts_alac_only", port_accepts_alac_only},
        {"sine_round_trip_bit_exact", sine_round_trip_bit_exact},
        {"mono_round_trip_bit_exact", mono_round_trip_bit_exact},
        {"noise_and_extremes_round_trip_bit_exact", noise_and_extremes_round_trip_bit_exact},
        {"hand_built_uncompressed_frame_known_answer", hand_built_uncompressed_frame_known_answer},
        {"malformed_headers_are_refused", malformed_headers_are_refused},
        {"truncated_frames_never_crash", truncated_frames_never_crash},
        {"mutated_frames_never_crash", mutated_frames_never_crash},
        {"random_frames_never_crash", random_frames_never_crash},
        {"lifecycle", lifecycle},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
