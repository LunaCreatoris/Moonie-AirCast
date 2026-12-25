/*
 * Admission against the real lib/ (native/patches 0011): which connection holds the receiver and when a client takes
 * over. The engine over the real lib/ on loopback, the lib/ tests' OpenSSL client for pair-verify and SETUP. The
 * AirPlay video requests (no CSeq) get no answer at all: this receiver takes no video a client sends
 * (test_no_sent_video.c).
 *
 *   session_id_mismatch_is_refused
 *       An RTSP request whose X-Apple-Session-ID does not match its connection (an RTSP connection has none) is
 *       answered 400: it hit an assert that crashed builds with asserts on (the sanitizer builds and the debug APK).
 *   second_client_is_refused_at_setup
 *       Takeover off: two connections pair-verify; the first one SETUP admits holds the receiver, the other one's
 *       SETUP is answered 409 and the holder stays.
 *   admitted_client_takes_over
 *       Takeover on: a second paired client is admitted at SETUP, then the owner's connection is dropped.
 *   stranger_cannot_start_a_pairing_over_the_owner
 *       Takeover off: while the owner is admitted, /pair-pin-start and /pair-setup-pin from another connection
 *       opened before the owner was admitted are answered 409 (a new one without CSeq gets no answer at all). No code is shown
 *       over the owner's stream and nothing counts as a wrong entry: once the owner leaves, the next code is shown
 *       with no wrong entry behind it.
 *   newcomer_pairs_and_takes_over
 *       Takeover on: while the owner is admitted, a newcomer shows a code, pairs with it, is admitted at SETUP and
 *       takes over.
 *   failed_setup_admits_nobody
 *       Takeover off: a SETUP refused for its keys (an eiv or ekey of the wrong size, 400) admits nobody: no
 *       session is opened and the connection does not hold the receiver, so another paired client gets its own.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "check.h"
#include "fakes.h"
#include "pair_client.h"
#include "real_pin_seed.h"
#include "uxplay_harness.h"

static world g_w;
static ac_engine *g_e;
static uint16_t g_port;

static const char dev_owner[] = "AA:BB:CC:DD:EE:01";
static const char dev_other[] = "AA:BB:CC:DD:EE:02";

/* ---- Engine over the real lib/ ------------------------------------------------------------------------- */

static void start_real(int32_t mode, bool takeover) {
    signal(SIGPIPE, SIG_IGN);
    world_init(&g_w);
    g_w.config.access_mode = mode;
    g_w.config.takeover = takeover;
    memset(g_w.config.ports, 0, sizeof(g_w.config.ports)); /* system-chosen: tests run in parallel */
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.clock = &g_w.clock; /* default backend: UxPlay */
    o.rng = &g_w.rng;
    o.no_ticker = true;
    o.ask_timeout_ms = 100;
    g_e = ac_create_ex(&g_w.config, &g_w.ports, &o);
    CHECK(g_e);
    CHECK_INT(ac_start(g_e), AC_OK);
    const ac_event *started = world_last(&g_w, g_e, AC_EV_STARTED);
    CHECK(started && started->i0 > 0);
    g_port = (uint16_t) started->i0;
}

static const ac_event *wait_event(uint16_t type, int count) {
    for (int i = 0; i < 300; i++) {
        if (world_count(&g_w, g_e, type) >= count) {
            return world_last(&g_w, g_e, type);
        }
        usleep(10000);
    }
    return NULL;
}

/*
 * A connection to the receiver from source (a loopback address).
 */
static int connect_from(const char *source) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    struct timeval timeout = {10, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    inet_pton(AF_INET, source, &addr.sin_addr);
    if (bind(fd, (struct sockaddr *) &addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    addr.sin_port = htons(g_port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *) &addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* A paired phone opens its session: pair-verify, then SETUP. Returns its socket and the SETUP status. */
static int paired_session(EVP_PKEY *key, const char *device_id, int *setup_status) {
    int fd = connect_from("127.0.0.1");
    CHECK(fd >= 0);
    pair_client_verify v = pair_client_verify_key(fd, key);
    CHECK(pair_client_verified(&v));
    *setup_status = pair_client_setup_session(fd, device_id, "Phone");
    return fd;
}

static int rtsp(int fd, const char *head) {
    char *body = NULL;
    size_t len = 0;
    char type[64];
    int status = 0;
    int rc = uxplay_harness_exchange(fd, head, NULL, 0, &status, &body, &len, type, sizeof(type));
    free(body);
    return rc == 0 ? status : -1;
}

#define SID "4D2A6B71-6C3E-4F0E-9B65-1A3C5D7E9F03"

/* ---- Cases --------------------------------------------------------------------------------------------- */

static void session_id_mismatch_is_refused(void) {
    start_real(AC_ACCESS_OPEN, false);
    int fd = connect_from("127.0.0.1");
    CHECK(fd >= 0);
    CHECK_INT(rtsp(fd, "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n\r\n"), 200);
    CHECK_INT(rtsp(fd, "OPTIONS * RTSP/1.0\r\nCSeq: 2\r\nX-Apple-Session-ID: " SID "\r\n\r\n"), 400);
    CHECK_INT(rtsp(fd, "OPTIONS * RTSP/1.0\r\nCSeq: 3\r\n\r\n"), 200);
    close(fd);
    world_done(&g_w, g_e);
}

static void second_client_is_refused_at_setup(void) {
    start_real(AC_ACCESS_PIN, false);
    EVP_PKEY *owner_key = pair_client_new_key();
    EVP_PKEY *other_key = pair_client_new_key();
    real_pin_seed(&g_w, g_e, g_port, dev_owner, owner_key, "Owner's phone");
    real_pin_seed(&g_w, g_e, g_port, dev_other, other_key, "Other phone");

    /* the other phone pair-verifies first, and is not admitted yet */
    int other = connect_from("127.0.0.1");
    CHECK(other >= 0);
    pair_client_verify v = pair_client_verify_key(other, other_key);
    CHECK(pair_client_verified(&v));

    int setup = 0;
    int owner = paired_session(owner_key, dev_owner, &setup);
    CHECK(setup != 401 && setup != 409);
    CHECK(wait_event(AC_EV_CLIENT_CONNECTED, 1));

    CHECK_INT(pair_client_setup_session(other, dev_other, "Other phone"), 409);
    ac_engine_flush_events(g_e);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 1);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CONN_CLOSED), 0);
    CHECK_INT(rtsp(owner, "OPTIONS * RTSP/1.0\r\nCSeq: 9\r\n\r\n"), 200);
    /* a new connection, while a client is admitted, is refused at its first request */
    int third = connect_from("127.0.0.1");
    CHECK(third >= 0);
    CHECK_INT(rtsp(third, "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n\r\n"), 409);

    close(third);
    close(other);
    close(owner);
    EVP_PKEY_free(owner_key);
    EVP_PKEY_free(other_key);
    world_done(&g_w, g_e);
}

static void admitted_client_takes_over(void) {
    start_real(AC_ACCESS_PIN, true);
    EVP_PKEY *owner_key = pair_client_new_key();
    EVP_PKEY *other_key = pair_client_new_key();
    real_pin_seed(&g_w, g_e, g_port, dev_owner, owner_key, "Owner's phone");
    real_pin_seed(&g_w, g_e, g_port, dev_other, other_key, "Other phone");
    int setup = 0;
    int owner = paired_session(owner_key, dev_owner, &setup);
    CHECK(setup != 401 && setup != 409);
    CHECK(wait_event(AC_EV_CLIENT_CONNECTED, 1));

    int other = paired_session(other_key, dev_other, &setup);
    CHECK(setup != 401 && setup != 409);
    CHECK(wait_event(AC_EV_CLIENT_CONNECTED, 2));
    usleep(300000); /* lib/ removes the marked connections on its next loop */
    CHECK_INT(rtsp(owner, "OPTIONS * RTSP/1.0\r\nCSeq: 9\r\n\r\n"), -1); /* the owner's connection is gone */
    CHECK_INT(rtsp(other, "OPTIONS * RTSP/1.0\r\nCSeq: 9\r\n\r\n"), 200);

    close(other);
    close(owner);
    EVP_PKEY_free(owner_key);
    EVP_PKEY_free(other_key);
    world_done(&g_w, g_e);
}

/* POST url with no body on the connection fd, with or without a CSeq header. Returns the status, or -1. */
static int post_empty_on(int fd, const char *url, bool cseq) {
    char head[192];
    snprintf(head, sizeof(head), "POST %s RTSP/1.0\r\n%sContent-Length: 0\r\n\r\n", url, cseq ? "CSeq: 3\r\n" : "");
    return rtsp(fd, head);
}

static void stranger_cannot_start_a_pairing_over_the_owner(void) {
    start_real(AC_ACCESS_PIN, false);
    EVP_PKEY *key = pair_client_new_key();
    real_pin_seed(&g_w, g_e, g_port, dev_owner, key, "Owner's phone");
    /* the stranger's connection is known before the owner is admitted, so its first request was not refused */
    int stranger = connect_from("127.0.0.1");
    CHECK(stranger >= 0);
    CHECK_INT(rtsp(stranger, "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n\r\n"), 200);
    int setup = 0;
    int owner = paired_session(key, dev_owner, &setup);
    CHECK(setup != 401 && setup != 409);
    CHECK(wait_event(AC_EV_CLIENT_CONNECTED, 1));

    for (int i = 0; i < 5; i++) { /* more than the brake allows, were they counted */
        CHECK_INT(post_empty_on(stranger, "/pair-pin-start", true), 409);
    }
    CHECK_INT(post_empty_on(stranger, "/pair-setup-pin", true), 409);
    int fresh = connect_from("127.0.0.1"); /* a new connection whose requests carry no CSeq: lib/ ignores them */
    CHECK(fresh >= 0);
    struct timeval short_wait = {1, 0};
    setsockopt(fresh, SOL_SOCKET, SO_RCVTIMEO, &short_wait, sizeof(short_wait));
    CHECK_INT(post_empty_on(fresh, "/pair-pin-start", false), -1);
    CHECK_INT(post_empty_on(fresh, "/pair-setup-pin", false), -1);
    usleep(200000);
    ac_engine_flush_events(g_e);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_SHOWN), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_REJECTED), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CONN_CLOSED), 0);
    CHECK_INT(rtsp(owner, "OPTIONS * RTSP/1.0\r\nCSeq: 9\r\n\r\n"), 200);

    /* the owner leaves: a code is shown again, with no wrong entry counted for the refused requests */
    close(owner);
    usleep(300000);
    CHECK_INT(post_empty_on(stranger, "/pair-pin-start", true), 200);
    const ac_event *shown = wait_event(AC_EV_PIN_SHOWN, 1);
    CHECK(shown);
    CHECK_INT(shown->i1, 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_REJECTED), 0);

    close(fresh);
    close(stranger);
    EVP_PKEY_free(key);
    world_done(&g_w, g_e);
}

static void newcomer_pairs_and_takes_over(void) {
    start_real(AC_ACCESS_PIN, true);
    EVP_PKEY *owner_key = pair_client_new_key();
    EVP_PKEY *new_key = pair_client_new_key();
    real_pin_seed(&g_w, g_e, g_port, dev_owner, owner_key, "Owner's phone");
    int setup = 0;
    int owner = paired_session(owner_key, dev_owner, &setup);
    CHECK(setup != 401 && setup != 409);
    CHECK(wait_event(AC_EV_CLIENT_CONNECTED, 1));

    unsigned char receiver_pk[32];
    CHECK(pair_client_server_key(g_port, receiver_pk));
    CHECK_INT(pair_client_post_empty(g_port, "/pair-pin-start"), 200);
    const ac_event *shown = wait_event(AC_EV_PIN_SHOWN, 1);
    CHECK(shown);
    char pin[8];
    snprintf(pin, sizeof(pin), "%04d", (int) shown->i0);
    int fd = connect_from("127.0.0.1");
    CHECK(fd >= 0);
    pair_client_setup s = pair_client_setup_pin(fd, dev_other, pin, new_key, receiver_pk);
    CHECK_INT(s.key_status, 200);
    pair_client_verify v = pair_client_verify_key(fd, new_key);
    CHECK(pair_client_verified(&v));
    setup = pair_client_setup_session(fd, dev_other, "New phone");
    CHECK(setup != 401 && setup != 409);
    CHECK(wait_event(AC_EV_CLIENT_PAIRED, 1));
    CHECK(wait_event(AC_EV_CLIENT_CONNECTED, 2));
    usleep(300000); /* lib/ removes the marked connections on its next loop */
    CHECK_INT(rtsp(owner, "OPTIONS * RTSP/1.0\r\nCSeq: 9\r\n\r\n"), -1);
    CHECK_INT(rtsp(fd, "OPTIONS * RTSP/1.0\r\nCSeq: 9\r\n\r\n"), 200);

    close(fd);
    close(owner);
    EVP_PKEY_free(owner_key);
    EVP_PKEY_free(new_key);
    world_done(&g_w, g_e);
}

static void failed_setup_admits_nobody(void) {
    start_real(AC_ACCESS_PIN, false);
    EVP_PKEY *owner_key = pair_client_new_key();
    EVP_PKEY *other_key = pair_client_new_key();
    real_pin_seed(&g_w, g_e, g_port, dev_owner, owner_key, "Owner's phone");
    real_pin_seed(&g_w, g_e, g_port, dev_other, other_key, "Other phone");

    int owner = connect_from("127.0.0.1");
    CHECK(owner >= 0);
    pair_client_verify v = pair_client_verify_key(owner, owner_key);
    CHECK(pair_client_verified(&v));
    CHECK_INT(pair_client_setup_session_sized(owner, dev_owner, "Owner's phone", 72, 15), 400);
    CHECK_INT(pair_client_setup_session_sized(owner, dev_owner, "Owner's phone", 71, 16), 400);
    usleep(200000);
    ac_engine_flush_events(g_e);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);

    /* the refused connection does not hold the receiver: another paired client gets its session */
    int setup = 0;
    int other = paired_session(other_key, dev_other, &setup);
    CHECK(setup != 401 && setup != 409);
    CHECK(wait_event(AC_EV_CLIENT_CONNECTED, 1));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CONN_CLOSED), 0);

    close(other);
    close(owner);
    EVP_PKEY_free(owner_key);
    EVP_PKEY_free(other_key);
    world_done(&g_w, g_e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"session_id_mismatch_is_refused", session_id_mismatch_is_refused},
        {"second_client_is_refused_at_setup", second_client_is_refused_at_setup},
        {"admitted_client_takes_over", admitted_client_takes_over},
        {"stranger_cannot_start_a_pairing_over_the_owner", stranger_cannot_start_a_pairing_over_the_owner},
        {"newcomer_pairs_and_takes_over", newcomer_pairs_and_takes_over},
        {"failed_setup_admits_nobody", failed_setup_admits_nobody},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
