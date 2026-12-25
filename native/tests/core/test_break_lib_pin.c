/*
 * Moonie AirCast breaker: access mode PIN, the engine over the real UxPlay lib/ on 127.0.0.1, attacked by a
 * client that does not follow the pairing order.
 *
 * The engine gives lib/ its code as 10000 + code (ac_backend_uxplay.c), so lib/ never clears it after a
 * pair-setup-pin (it only does so for codes below 10000) and never answers 403 for a missing pair-pin-start.
 * Wrong entries reach the engine only as a new pair-pin-start while a code is shown (ac_pin.h); a wrong
 * pair-setup-pin proof calls no engine hook at all. And SETUP calls report_client_request whether or not the
 * connection paired, so the engine decides alone who is let in.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <netinet/in.h>
#include <plist/plist.h>
#include <signal.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "check.h"
#include "fakes.h"

static world g_w;
static ac_engine *g_e;
static uint16_t g_port;

static int connect_lib(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(fd >= 0);
    struct timeval timeout = {10, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(g_port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(connect(fd, (struct sockaddr *) &a, sizeof(a)) == 0);
    return fd;
}

/* Sends one request on fd and returns the status of the reply (its body is read and dropped), or -1. */
static int exchange(int fd, const char *method_url, const char *type, const void *body, size_t len) {
    char head[512];
    snprintf(head, sizeof(head), "%s RTSP/1.0\r\nCSeq: 1\r\n%s%s%sContent-Length: %zu\r\n\r\n", method_url,
             type ? "Content-Type: " : "", type ? type : "", type ? "\r\n" : "", len);
    if (write(fd, head, strlen(head)) != (ssize_t) strlen(head) ||
        (len > 0 && write(fd, body, len) != (ssize_t) len)) {
        return -1;
    }
    char buf[8192];
    size_t got = 0;
    char *end = NULL;
    while (got < sizeof(buf) - 1 && !end) {
        ssize_t n = read(fd, buf + got, sizeof(buf) - 1 - got);
        if (n <= 0) {
            return -1;
        }
        got += (size_t) n;
        buf[got] = '\0';
        end = strstr(buf, "\r\n\r\n");
    }
    int code = -1;
    if (sscanf(buf, "RTSP/1.0 %d", &code) != 1) {
        return -1;
    }
    const char *cl = strcasestr(buf, "\r\nContent-Length:");
    size_t body_len = cl ? (size_t) strtoul(cl + 17, NULL, 10) : 0;
    size_t have = got - (size_t) (end + 4 - buf);
    while (have < body_len) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n <= 0) {
            break;
        }
        have += (size_t) n;
    }
    return code;
}

static int post_plist(int fd, const char *method_url, plist_t p) {
    char *bin = NULL;
    uint32_t len = 0;
    plist_to_bin(p, &bin, &len);
    int status = exchange(fd, method_url, "application/x-apple-binary-plist", bin, len);
    free(bin);
    plist_free(p);
    return status;
}

static int pin_start(void) {
    int fd = connect_lib();
    int status = exchange(fd, "POST /pair-pin-start", NULL, NULL, 0);
    close(fd);
    return status;
}

static plist_t step1(void) {
    plist_t p = plist_new_dict();
    plist_dict_set_item(p, "method", plist_new_string("pin"));
    plist_dict_set_item(p, "user", plist_new_string("AA:BB:CC:DD:EE:66"));
    return p;
}

/* A wrong guess: a well-formed A and a 20-byte proof M that matches no code. */
static plist_t step2_wrong(void) {
    unsigned char a[256];
    unsigned char m[20];
    for (size_t i = 0; i < sizeof(a); i++) {
        a[i] = (unsigned char) (i * 13 + 1);
    }
    memset(m, 0x3C, sizeof(m));
    plist_t p = plist_new_dict();
    plist_dict_set_item(p, "pk", plist_new_data((const char *) a, sizeof(a)));
    plist_dict_set_item(p, "proof", plist_new_data((const char *) m, sizeof(m)));
    return p;
}

/* One guess of the code: step 1 then a wrong step 2 on one connection. Returns the step 1 status. */
static int guess(int *proof_status) {
    int fd = connect_lib();
    int salt = post_plist(fd, "POST /pair-setup-pin", step1());
    *proof_status = salt == 200 ? post_plist(fd, "POST /pair-setup-pin", step2_wrong()) : 0;
    close(fd);
    return salt;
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

static void start_pin_engine(void) {
    signal(SIGPIPE, SIG_IGN);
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
    CHECK(started && started->i0 > 0);
    g_port = (uint16_t) started->i0;
}

static void stop_engine(void) {
    world_done(&g_w, g_e);
}

/* Expected: with no pair-pin-start (no code on screen), pair-setup-pin is refused (403), as lib/ does itself. */
static void break_lib_setup_pin_without_pin_start_is_refused(void) {
    start_pin_engine();
    int fd = connect_lib();
    CHECK_INT(post_plist(fd, "POST /pair-setup-pin", step1()), 403);
    close(fd);
    stop_engine();
}

/*
 * Expected: a code on screen allows one entry. After a wrong proof, a new pair-setup-pin without a new
 * pair-pin-start is refused (lib/ itself allows one pair-setup-pin per pair-pin-start); else a client can try
 * all 10000 codes against one code on screen.
 */
static void break_lib_one_entry_per_code(void) {
    start_pin_engine();
    CHECK_INT(pin_start(), 200);
    CHECK(wait_event(AC_EV_PIN_SHOWN, 1));
    int proof = 0;
    CHECK_INT(guess(&proof), 200);
    CHECK_INT(proof, 470);
    int second = guess(&proof);
    CHECK(second != 200);
    stop_engine();
}

/*
 * Expected: wrong proofs count towards the brake. After AC_PIN_BRAKE_AFTER wrong entries against one code on
 * screen, the client is refused (CLIENT_REJECTED, WRONG_PIN) and further entries fail before the proof.
 */
static void break_lib_wrong_proofs_reach_the_brake(void) {
    start_pin_engine();
    CHECK_INT(pin_start(), 200);
    CHECK(wait_event(AC_EV_PIN_SHOWN, 1));
    int accepted = 0;
    for (int i = 0; i < 20; i++) {
        int proof = 0;
        if (guess(&proof) == 200) {
            accepted++;
        }
    }
    CHECK(accepted <= 3);
    CHECK(world_count(&g_w, g_e, AC_EV_CLIENT_REJECTED) >= 1);
    stop_engine();
}

/* Expected: while pairing is braked (no code on screen), pair-setup-pin is refused before any proof is checked. */
static void break_lib_braked_refuses_entries(void) {
    start_pin_engine();
    for (int i = 0; i < 4; i++) {
        CHECK_INT(pin_start(), 200); /* each request while a code is shown counts a wrong entry */
    }
    const ac_event *rejected = wait_event(AC_EV_CLIENT_REJECTED, 1);
    CHECK(rejected);
    CHECK_INT(rejected->i0, AC_REJECT_WRONG_PIN);
    int proof = 0;
    CHECK(guess(&proof) != 200);
    stop_engine();
}

/*
 * Expected: in access mode PIN, SETUP from a connection that neither paired nor proved a paired key is refused
 * (401) and opens no session.
 */
static void break_lib_setup_without_pairing_is_refused(void) {
    start_pin_engine();
    unsigned char ekey[72];
    unsigned char eiv[16];
    memset(ekey, 0x42, sizeof(ekey));
    memset(eiv, 0x24, sizeof(eiv));
    plist_t p = plist_new_dict();
    plist_dict_set_item(p, "deviceID", plist_new_string("AA:BB:CC:DD:EE:66"));
    plist_dict_set_item(p, "model", plist_new_string("iPhone15,2"));
    plist_dict_set_item(p, "name", plist_new_string("Intruder"));
    plist_dict_set_item(p, "ekey", plist_new_data((const char *) ekey, sizeof(ekey)));
    plist_dict_set_item(p, "eiv", plist_new_data((const char *) eiv, sizeof(eiv)));
    int fd = connect_lib();
    int status = post_plist(fd, "SETUP rtsp://127.0.0.1/1", p);
    close(fd);
    CHECK_INT(status, 401);
    ac_engine_flush_events(g_e);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);
    stop_engine();
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"break_lib_setup_pin_without_pin_start_is_refused", break_lib_setup_pin_without_pin_start_is_refused},
        {"break_lib_one_entry_per_code", break_lib_one_entry_per_code},
        {"break_lib_wrong_proofs_reach_the_brake", break_lib_wrong_proofs_reach_the_brake},
        {"break_lib_braked_refuses_entries", break_lib_braked_refuses_entries},
        {"break_lib_setup_without_pairing_is_refused", break_lib_setup_without_pairing_is_refused},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
