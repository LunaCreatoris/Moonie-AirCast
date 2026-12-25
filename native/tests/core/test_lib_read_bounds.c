/*
 * lib/'s HTTP server reads each connection into one 1024-byte buffer on its stack (httpd.c), and two paths reached
 * it past its end, from anyone on the network before any pairing and in every access mode:
 *   - a connection whose first bytes are "HTTP/1.1" (or "EVENT/1.0") is taken for a reverse-HTTP answer; at the debug
 *     log level, a read that fills the buffer wrote its terminating NUL one byte past it;
 *   - http_request.c on_url copies the 8 bytes after the URL, plus the space before them, as the protocol: a URL that
 *     ends where a read ends made it read up to 9 bytes past the buffer.
 * AddressSanitizer (just test-native-asan) catches either one; each case also checks the receiver still answers.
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

static void start_engine(int32_t access_mode, int32_t log_level) {
    signal(SIGPIPE, SIG_IGN);
    world_init(&g_w);
    memset(g_w.config.ports, 0, sizeof(g_w.config.ports)); /* system-chosen: tests run in parallel */
    g_w.config.access_mode = access_mode;
    g_w.config.log_level = log_level;
    g_w.config.name = "Read Bounds";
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

/* Sends len bytes on fd, all of them. */
static void send_all(int fd, const char *data, size_t len) {
    while (len > 0) {
        ssize_t sent = send(fd, data, len, 0);
        CHECK(sent > 0);
        data += sent;
        len -= (size_t) sent;
    }
}

/* lib/'s read size (httpd.c): one read never holds more than this. */
#define READ_BUFFER 1024

static void reverse_answer_filling_a_read(void) {
    start_engine(AC_ACCESS_PIN, AC_LOG_DEBUG);
    char data[2 * READ_BUFFER];
    memset(data, 'x', sizeof(data));
    memcpy(data, "HTTP/1.1 200 OK\r\n", strlen("HTTP/1.1 200 OK\r\n"));
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    send_all(fd, data, sizeof(data));
    usleep(200000);
    close(fd);
    check_receiver_alive();
    world_done(&g_w, g_e);
}

static void url_ending_where_a_read_ends(void) {
    start_engine(AC_ACCESS_PIN, AC_LOG_INFO);
    char first[READ_BUFFER];
    memset(first, 'a', sizeof(first));
    memcpy(first, "GET /", 5); /* the whole first read is method and URL: the URL ends with the read */
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    send_all(fd, first, sizeof(first));
    usleep(200000); /* lib/ reads those bytes on their own */
    const char rest[] = " RTSP/1.0\r\nCSeq: 1\r\n\r\n";
    send_all(fd, rest, strlen(rest));
    usleep(200000);
    close(fd);
    check_receiver_alive();
    world_done(&g_w, g_e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"reverse_answer_filling_a_read", reverse_answer_filling_a_read},
        {"url_ending_where_a_read_ends", url_ending_where_a_read_ends},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
