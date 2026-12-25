/*
 * The timing (NTP) thread of a session stops at once when the session ends. lib/raop_ntp.c's thread asks the client
 * for its time (a 300 ms receive timeout), then sleeps 3 s on a condition variable; raop_ntp_stop signalled that
 * condition without a predicate, so a stop that came while the thread was not waiting yet (during the receive) was
 * lost, and the join in the HTTP server's thread waited the whole 3 s: every connection of the receiver went
 * unanswered meanwhile. Any client allowed to SETUP, then closing at once, froze the receiver for 3 s.
 *
 *   teardown_right_after_setup_does_not_stall
 *       SETUP with a timing port that never answers (the timing thread then sits in its 300 ms receive), close the
 *       connection at once: the next OPTIONS on a new connection is answered well under 3 s, every time.
 */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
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
    g_w.config.name = "NTP Stop";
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


static int64_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* An OPTIONS on a new connection; the time it took to be answered, in ms. */
static int64_t options_ms(void) {
    int fd = connect_receiver();
    struct timeval wait = {10, 0}; /* long enough to measure a stall, not to hide it */
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
    int status = 0;
    char *body = NULL;
    size_t body_len = 0;
    int64_t start = mono_ms();
    CHECK_INT(uxplay_harness_exchange(fd, "OPTIONS * RTSP/1.0\r\nCSeq: 9\r\n\r\n", NULL, 0, &status, &body,
                                      &body_len, NULL, 0),
              0);
    int64_t took = mono_ms() - start;
    free(body);
    CHECK_INT(status, 200);
    close(fd);
    return took;
}

/* A UDP socket on 127.0.0.1 that never answers: the receiver's timing thread waits its whole receive timeout. */
static int silent_timing_socket(uint16_t *port) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(fd >= 0);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK_INT(bind(fd, (struct sockaddr *) &addr, sizeof(addr)), 0);
    socklen_t addr_len = sizeof(addr);
    CHECK_INT(getsockname(fd, (struct sockaddr *) &addr, &addr_len), 0);
    *port = ntohs(addr.sin_port);
    return fd;
}

static void teardown_right_after_setup_does_not_stall(void) {
    start_engine(AC_ACCESS_OPEN);
    uint16_t timing_port = 0;
    int timing = silent_timing_socket(&timing_port);
    for (int round = 0; round < 5; round++) {
        int fd = connect_receiver();
        size_t len = 0;
        CHECK_INT(fp_handshake(fd, 0, &len), 200);
        CHECK_INT(pair_client_setup_session_timing(fd, "AA:BB:CC:DD:EE:33", "Phone", timing_port), 200);
        close(fd); /* the timing thread is in its first receive: its stop must not wait for the 3 s sleep */
        int64_t took = options_ms();
        if (took >= 1500) {
            fprintf(stderr, "round %d: OPTIONS answered after %lld ms\n", round, (long long) took);
        }
        CHECK(took < 1500);
    }
    close(timing);
    world_done(&g_w, g_e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"teardown_right_after_setup_does_not_stall", teardown_right_after_setup_does_not_stall},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
