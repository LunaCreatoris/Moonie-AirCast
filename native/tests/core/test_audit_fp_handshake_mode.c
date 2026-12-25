/*
 * Audit 2026-12-22 (re-audit of 0013): the second FairPlay message, the 164-byte POST /fp-setup, carries its own
 * mode in byte 12. lib/fairplay_playfair.c fairplay_handshake keeps that body as it is (only byte 4, the version,
 * is checked), and the SETUP that follows hands it to playfair_decrypt: lib/playfair/omg_hax.c generate_session_key
 * takes messageIn[12] as an index into message_key[4][144] and message_iv[4][16] without checking it. A mode of 4 to
 * 255 reads up to 36 KiB past those tables (a global read out of bounds, caught by `just test-native-asan`; it may
 * crash the receiver on an unmapped page). In the open access mode anyone on the network gets there with no
 * pairing: fp-setup, then SETUP. 0013 bounds the mode of the first message only.
 *
 *   handshake_with_unknown_mode_is_refused
 *       A 164-byte fp-setup whose mode lib/ has no key for gets no 32-byte answer, like an unknown first-message
 *       mode (0013).
 *   setup_after_unknown_mode_reads_nothing
 *       The SETUP that follows such a handshake reads nothing past the tables, and the receiver lives on.
 *   known_modes_still_set_up
 *       The four known modes are still answered and still lead to a session (mirroring needs one of them). It also
 *       holds the SETUP of a known mode to lib/'s own rules: lib/playfair/modified_md5.c builds each 32-bit word
 *       with `blockIn[4*j] << 24` on an int, undefined behaviour for any byte over 127 (UndefinedBehaviorSanitizer
 *       stops it under `just test-native-asan`). The bytes come from the client's handshake, before any pairing.
 */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "check.h"
#include "fakes.h"
#include "pair_client.h"
#include "uxplay_harness.h"

static world g_w;
static ac_engine *g_e;
static uint16_t g_port;

static void mdns_unregister(void *ctx, uint32_t token) {
    (void) ctx;
    (void) token;
}

static int mdns_register(void *ctx, uint32_t token, const char *name, const char *regtype, uint16_t port,
                         const uint8_t *txt, size_t len) {
    (void) ctx;
    (void) token;
    (void) name;
    (void) regtype;
    (void) port;
    (void) txt;
    (void) len;
    return AC_OK;
}

static void start_engine(int32_t access_mode) {
    signal(SIGPIPE, SIG_IGN);
    world_init(&g_w);
    memset(g_w.config.ports, 0, sizeof(g_w.config.ports)); /* system-chosen: tests run in parallel */
    g_w.config.access_mode = access_mode;
    g_w.config.name = "Audit FP Handshake";
    g_w.mdns = (ac_mdns_port){sizeof(ac_mdns_port), NULL, mdns_register, mdns_unregister};
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.clock = &g_w.clock; /* default backend: UxPlay */
    o.rng = &g_w.rng;
    o.no_ticker = true;
    g_e = ac_create_ex(&g_w.config, &g_w.ports, &o);
    CHECK(g_e);
    CHECK_INT(ac_start(g_e), AC_OK);
    const ac_event *started = world_last(&g_w, g_e, AC_EV_STARTED);
    CHECK(started && started->i0 > 0);
    g_port = (uint16_t) started->i0;
}

static int connect_receiver(void) {
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    struct timeval short_wait = {2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &short_wait, sizeof(short_wait));
    return fd;
}

/* POST /fp-setup on fd with a FairPlay version 3 handshake (164 bytes) asking for mode; the status (-1: none). */
static int fp_handshake(int fd, uint8_t mode, size_t *answer_len) {
    uint8_t body[164];
    memset(body, 0x5a, sizeof(body));
    const uint8_t header[12] = {0x46, 0x50, 0x4c, 0x59, 0x03, 0x01, 0x03, 0x00, 0x00, 0x00, 0x00, 0x98};
    memcpy(body, header, sizeof(header));
    body[12] = mode;
    const char *head = "POST /fp-setup RTSP/1.0\r\nCSeq: 1\r\nUser-Agent: AirPlay/690.7.1\r\n"
                       "Content-Type: application/octet-stream\r\nContent-Length: 164\r\n\r\n";
    int status = 0;
    char *answer = NULL;
    *answer_len = 0;
    int rc = uxplay_harness_exchange(fd, head, body, sizeof(body), &status, &answer, answer_len, NULL, 0);
    free(answer);
    return rc == 0 ? status : -1;
}

static void check_receiver_alive(void) {
    int fd = connect_receiver();
    int status = 0;
    char *body = NULL;
    size_t body_len = 0;
    CHECK_INT(uxplay_harness_exchange(fd, "OPTIONS * RTSP/1.0\r\nCSeq: 9\r\n\r\n", NULL, 0, &status, &body, &body_len,
                                      NULL, 0),
              0);
    free(body);
    CHECK_INT(status, 200);
    close(fd);
}

static const uint8_t unknown_modes[] = {4, 0x80, 0xff};

static void handshake_with_unknown_mode_is_refused(void) {
    start_engine(AC_ACCESS_OPEN);
    for (size_t i = 0; i < sizeof(unknown_modes); i++) {
        int fd = connect_receiver();
        size_t len = 0;
        int status = fp_handshake(fd, unknown_modes[i], &len);
        if (status == 200 && len == 32) {
            fprintf(stderr, "fp-setup handshake mode %u accepted: its SETUP indexes message_key with it\n",
                    unknown_modes[i]);
        }
        CHECK(!(status == 200 && len == 32));
        close(fd);
        check_receiver_alive();
    }
    world_done(&g_w, g_e);
}

static void setup_after_unknown_mode_reads_nothing(void) {
    start_engine(AC_ACCESS_OPEN);
    for (size_t i = 0; i < sizeof(unknown_modes); i++) {
        int fd = connect_receiver();
        size_t len = 0;
        (void) fp_handshake(fd, unknown_modes[i], &len);
        /* The open access mode admits anyone: this SETUP reaches fairplay_decrypt with the handshake kept above. */
        (void) pair_client_setup_session(fd, "AA:BB:CC:DD:EE:31", "Stranger");
        close(fd);
        check_receiver_alive();
    }
    world_done(&g_w, g_e);
}

static void known_modes_still_set_up(void) {
    start_engine(AC_ACCESS_OPEN);
    for (uint8_t mode = 0; mode < 4; mode++) {
        int fd = connect_receiver();
        size_t len = 0;
        CHECK_INT(fp_handshake(fd, mode, &len), 200);
        CHECK_INT((int) len, 32);
        CHECK_INT(pair_client_setup_session(fd, "AA:BB:CC:DD:EE:32", "Phone"), 200);
        close(fd);
        check_receiver_alive();
    }
    world_done(&g_w, g_e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"handshake_with_unknown_mode_is_refused", handshake_with_unknown_mode_is_refused},
        {"setup_after_unknown_mode_reads_nothing", setup_after_unknown_mode_reads_nothing},
        {"known_modes_still_set_up", known_modes_still_set_up},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
