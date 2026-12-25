/*
 * Audit 2026-12-22 (re-audit of the hls gate): POST /fp-setup over RTSP/1.0, reachable by anyone on the network
 * before any pairing and in every access mode. lib/fairplay_playfair.c fairplay_setup takes byte 14 of the 16-byte
 * body as an index into reply_message[4][142] and copies 142 bytes from there into the answer, without checking it:
 * a mode of 4 to 255 reads up to 36 KiB past the array and sends that memory back to the client (a read out of
 * bounds that leaks the process memory, or crashes it on an unmapped page). A mode lib/ has no reply for must not be
 * answered with those bytes; the four known ones still are.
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
    g_w.config.name = "Audit FP Setup";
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

/* POST /fp-setup with a FairPlay version 3 setup message asking for mode; the status (-1: no answer). */
static int fp_setup(uint8_t mode, size_t *answer_len) {
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    struct timeval short_wait = {2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &short_wait, sizeof(short_wait));
    uint8_t body[16] = {0x46, 0x50, 0x4c, 0x59, 0x03, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x04, 0x02, 0x00, 0x00, 0xbb};
    body[14] = mode;
    const char *head = "POST /fp-setup RTSP/1.0\r\nCSeq: 1\r\nUser-Agent: AirPlay/690.7.1\r\n"
                       "Content-Type: application/octet-stream\r\nContent-Length: 16\r\n\r\n";
    int status = 0;
    char *answer = NULL;
    *answer_len = 0;
    int rc = uxplay_harness_exchange(fd, head, body, sizeof(body), &status, &answer, answer_len, NULL, 0);
    free(answer);
    close(fd);
    return rc == 0 ? status : -1;
}

static void check_receiver_alive(void) {
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    int status = 0;
    char *body = NULL;
    size_t body_len = 0;
    CHECK_INT(uxplay_harness_exchange(fd, "OPTIONS * RTSP/1.0\r\nCSeq: 2\r\n\r\n", NULL, 0, &status, &body, &body_len,
                                      NULL, 0),
              0);
    free(body);
    CHECK_INT(status, 200);
    close(fd);
}

/* The four modes lib/ has a reply for still get it (mirroring needs one of them). */
static void known_modes_are_answered(void) {
    start_engine(AC_ACCESS_PIN);
    for (uint8_t mode = 0; mode < 4; mode++) {
        size_t len = 0;
        CHECK_INT(fp_setup(mode, &len), 200);
        CHECK_INT((int) len, 142);
    }
    world_done(&g_w, g_e);
}

/* Any other mode gets no 142 bytes of memory past reply_message, and the receiver lives on. */
static void unknown_mode_leaks_nothing(void) {
    start_engine(AC_ACCESS_PIN);
    const uint8_t modes[] = {4, 0x80, 0xff};
    for (size_t i = 0; i < sizeof(modes); i++) {
        size_t len = 0;
        int status = fp_setup(modes[i], &len);
        if (status == 200 && len == 142) {
            fprintf(stderr, "fp-setup mode %u answered with 142 bytes read past reply_message\n", modes[i]);
        }
        CHECK(!(status == 200 && len == 142));
        check_receiver_alive();
    }
    world_done(&g_w, g_e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"known_modes_are_answered", known_modes_are_answered},
        {"unknown_mode_leaks_nothing", unknown_mode_leaks_nothing},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
