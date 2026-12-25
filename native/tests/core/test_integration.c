/*
 * The engine over the real UxPlay lib/ on 127.0.0.1 (system-chosen ports), with fake platform ports: start
 * publishes both services through the dns_sd shim and the engine's mDNS port, POST /pair-pin-start shows the
 * engine's PIN, a second request counts a wrong code, and stop withdraws everything.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

#include "aircast/dns_sd_shim.h"
#include "check.h"
#include "fakes.h"

static world g_w;
static ac_engine *g_e;

/* Sends one request and returns the status code of the reply, or -1. */
static int http_status(uint16_t port, const char *head) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int status = -1;
    if (connect(fd, (struct sockaddr *) &a, sizeof(a)) == 0 && write(fd, head, strlen(head)) == (ssize_t) strlen(head)) {
        char buf[512] = {0};
        size_t got = 0;
        while (got < sizeof(buf) - 1) {
            ssize_t n = read(fd, buf + got, sizeof(buf) - 1 - got);
            if (n <= 0) {
                break;
            }
            got += (size_t) n;
            if (strstr(buf, "\r\n\r\n")) {
                break;
            }
        }
        int code = 0;
        if (sscanf(buf, "RTSP/1.0 %d", &code) == 1 || sscanf(buf, "HTTP/1.1 %d", &code) == 1) {
            status = code;
        }
    }
    close(fd);
    return status;
}

static const ac_event *wait_event(uint16_t type, int count) {
    for (int i = 0; i < 1000; i++) {
        if (world_count(&g_w, g_e, type) >= count) {
            return world_last(&g_w, g_e, type);
        }
        usleep(10000);
    }
    return NULL;
}

static void engine_over_real_lib(void) {
    world_init(&g_w);
    memset(g_w.config.ports, 0, sizeof(g_w.config.ports)); /* system-chosen: tests run in parallel */
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.clock = &g_w.clock; /* default backend: UxPlay */
    o.rng = &g_w.rng;
    o.no_ticker = true;
    g_e = ac_create_ex(&g_w.config, &g_w.ports, &o);
    CHECK(g_e);
    CHECK_INT(ac_start(g_e), AC_OK);
    const ac_event *started = world_last(&g_w, g_e, AC_EV_STARTED);
    CHECK(started);
    CHECK(started->i0 > 0);
    uint16_t port = (uint16_t) started->i0;

    CHECK_INT(g_w.mdns_register_calls, 2); /* _raop._tcp and _airplay._tcp */
    CHECK_INT(g_w.mdns_last_port, port);
    CHECK_STR(g_w.mdns_last_regtype, "_airplay._tcp");
    CHECK_INT(g_w.mdns_last_token, ac_dns_sd_last_token());
    ac_mdns_result(g_e, g_w.mdns_last_token, true);
    const ac_event *reg = world_last(&g_w, g_e, AC_EV_MDNS_REGISTERED);
    CHECK(reg);
    CHECK_STR(reg->s0, "_airplay._tcp");
    CHECK_STR(reg->s1, "Living room");

    const char *pin_start = "POST /pair-pin-start RTSP/1.0\r\nCSeq: 3\r\nContent-Length: 0\r\n\r\n";
    CHECK_INT(http_status(port, pin_start), 200);
    const ac_event *pin = wait_event(AC_EV_PIN_SHOWN, 1);
    CHECK(pin);
    CHECK(pin->i0 >= 0 && pin->i0 <= 9999);
    CHECK_INT(pin->i1, 0);
    int32_t first = pin->i0;
    CHECK_INT(http_status(port, pin_start), 200);
    pin = wait_event(AC_EV_PIN_SHOWN, 2);
    CHECK(pin);
    CHECK_INT(pin->i1, 1); /* asked again: the previous entry was wrong */
    CHECK(pin->i0 != first);

    ac_stop(g_e);
    CHECK_INT(g_w.mdns_unregister_calls, 2);
    CHECK(wait_event(AC_EV_PIN_CLEARED, 1));
    CHECK_INT(http_status(port, pin_start), -1); /* no longer listening */
    world_done(&g_w, g_e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"engine_over_real_lib", engine_over_real_lib},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
