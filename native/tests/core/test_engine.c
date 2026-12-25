/* The engine API: validation, start and stop, access modes (PIN, OPEN, ASK), mDNS, reconfigure, controls,
 * the paired client store, and the event queue seen through the engine. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

#include "ac_pin.h"
#include "check.h"
#include "fakes.h"

static world g_w;
static ac_engine *g_e;

static void teardown(void) {
    world_done(&g_w, g_e);
}

static ac_engine *create(const ac_config *c, const ac_ports *p) {
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.backend = &g_w.backend;
    o.clock = &g_w.clock;
    o.rng = &g_w.rng;
    o.no_ticker = true;
    return ac_create_ex(c, p, &o);
}

/*
 * The key each test device proves with pair-verify: ...:01 holds "a2V5" and ...:02 "b3Ro" (the keys the tests
 * pair them with); any other device a key nobody paired.
 */
static const char *key_of(const char *device_id) {
    if (strcmp(device_id, "AA:BB:CC:DD:EE:01") == 0) {
        return "a2V5";
    }
    return strcmp(device_id, "AA:BB:CC:DD:EE:02") == 0 ? "b3Ro" : "dW5wYWlyZWQ";
}

/* SETUP from a client; proved: the backend saw it prove a paired key on its connection (pair-verify). */
static bool request_as(const char *device_id, const char *name, bool proved) {
    bool admit = proved;
    g_w.cb.report_client_request(g_w.cb.cls, (char *) device_id, "Mac14,2", (char *) name,
                                 proved ? key_of(device_id) : NULL, &admit);
    return admit;
}

/* SETUP from a client that proved a paired key. */
static bool request(const char *device_id, const char *name) {
    return request_as(device_id, name, true);
}

/* ---- Validation ---------------------------------------------------------------------------------------- */

static void create_refuses_bad_config_and_ports(void) {
    world_init(&g_w);
    ac_config c = g_w.config;
    CHECK(create(NULL, &g_w.ports) == NULL);
    CHECK(create(&c, NULL) == NULL);
    c.version = 2;
    CHECK(create(&c, &g_w.ports) == NULL);
    c = g_w.config;
    c.device_id = "00:11:22:33:44:55";
    CHECK(create(&c, &g_w.ports) == NULL);
    c = g_w.config;
    c.name = "";
    CHECK(create(&c, &g_w.ports) == NULL);
    c = g_w.config;
    c.access_mode = 3;
    CHECK(create(&c, &g_w.ports) == NULL);
    c = g_w.config;
    c.max_w = 0;
    CHECK(create(&c, &g_w.ports) == NULL);
    c = g_w.config;
    c.av_offset_ms = 501;
    CHECK(create(&c, &g_w.ports) == NULL);
    c = g_w.config;
    c.keyfile_path = NULL;
    CHECK(create(&c, &g_w.ports) == NULL);
    c = g_w.config;
    c.store_path = NULL; /* no store port and no path */
    CHECK(create(&c, &g_w.ports) == NULL);

    ac_ports p = g_w.ports;
    p.video = NULL;
    CHECK(create(&g_w.config, &p) == NULL);
    p = g_w.ports;
    p.size = 4;
    CHECK(create(&g_w.config, &p) == NULL);
    ac_event_sink bad_sink = g_w.sink;
    bad_sink.emit = NULL;
    p = g_w.ports;
    p.events = &bad_sink;
    CHECK(create(&g_w.config, &p) == NULL);
    ac_video_sink small = g_w.video;
    small.size = 8;
    p = g_w.ports;
    p.video = &small;
    CHECK(create(&g_w.config, &p) == NULL);

    g_e = create(&g_w.config, &g_w.ports);
    CHECK(g_e != NULL);
    ac_destroy(NULL);
    teardown();
}

static void config_strings_are_copied(void) {
    world_init(&g_w);
    char name[32] = "Kitchen";
    ac_config c = g_w.config;
    c.name = name;
    g_e = create(&c, &g_w.ports);
    ac_raop_fill_callbacks(&g_w.cb, g_e);
    strcpy(name, "Changed");
    CHECK_INT(ac_start(g_e), AC_OK);
    CHECK_STR(g_w.start_config.name, "Kitchen");
    teardown();
}

static void start_twice_and_start_failure(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    g_w.start_rc = AC_ERR_NETWORK;
    CHECK_INT(ac_start(g_e), AC_ERR_NETWORK);
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_ERROR);
    CHECK(ev);
    CHECK_INT(ev->i0, AC_ERR_NETWORK);
    CHECK(!request("AA:BB:CC:DD:EE:01", "x")); /* not running: nobody is admitted */
    g_w.start_rc = AC_OK;
    CHECK_INT(ac_start(g_e), AC_OK);
    CHECK_INT(ac_start(g_e), AC_ERR_STATE);
    ac_stop(g_e);
    CHECK_INT(ac_start(g_e), AC_OK); /* may be started again */
    CHECK_INT(g_w.start_calls, 3);
    teardown();
}

/* ---- Access modes -------------------------------------------------------------------------------------- */

static void open_mode_admits_without_pin(void) {
    world_init(&g_w);
    g_w.config.access_mode = AC_ACCESS_OPEN;
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    CHECK_INT(g_w.start_pin_code, -1);
    CHECK(request("AA:BB:CC:DD:EE:01", "Phone"));
    g_w.cb.display_pin(g_w.cb.cls, "1234"); /* not PIN mode: ignored */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_SHOWN), 0);
    teardown();
}

/*
 * PIN mode admits only a client that proved a paired key on its connection: what it claims (device id, even a
 * paired one) is not enough, and nothing is shown or opened for it.
 */
static void pin_mode_admits_only_proved_clients(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "Phone");
    world_connect(&g_w);
    CHECK(!request_as("AA:BB:CC:DD:EE:01", "Phone", false));
    CHECK(!request_as("AA:BB:CC:DD:EE:02", "Other", false));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);
    CHECK(request_as("AA:BB:CC:DD:EE:01", "Phone", true));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 1);
    teardown();
}

/* Session numbers wrap from INT32_MAX back to 1: never negative, never a signed overflow (UBSan checks it). */
static void session_numbers_wrap_after_int32_max(void) {
    world_init(&g_w);
    g_w.config.access_mode = AC_ACCESS_OPEN;
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.backend = &g_w.backend;
    o.clock = &g_w.clock;
    o.rng = &g_w.rng;
    o.no_ticker = true;
    o.last_session = INT32_MAX - 1;
    g_e = ac_create_ex(&g_w.config, &g_w.ports, &o);
    CHECK(g_e);
    ac_raop_fill_callbacks(&g_w.cb, g_e);
    CHECK_INT(ac_start(g_e), AC_OK);
    const int32_t expected[] = {INT32_MAX, 1, 2};
    for (int i = 0; i < 3; i++) {
        CHECK(request("AA:BB:CC:DD:EE:01", "Phone"));
        const ac_event *ev = world_last(&g_w, g_e, AC_EV_CLIENT_CONNECTED);
        CHECK(ev);
        CHECK_INT(ev->session, expected[i]);
    }
    teardown();
}

static void blocked_client_is_refused_in_every_mode(void) {
    int32_t modes[] = {AC_ACCESS_PIN, AC_ACCESS_ASK, AC_ACCESS_OPEN};
    for (int i = 0; i < 3; i++) {
        world_init(&g_w);
        g_w.config.access_mode = modes[i];
        g_e = world_engine(&g_w, true);
        CHECK_INT(ac_start(g_e), AC_OK);
        world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "Phone");
        CHECK_INT(ac_store_set_blocked(g_e, "AA:BB:CC:DD:EE:01", true), AC_OK);
        CHECK(!request("AA:BB:CC:DD:EE:01", "Phone"));
        const ac_event *ev = world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED);
        CHECK(ev);
        CHECK_INT(ev->i0, AC_REJECT_BLOCKED);
        CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 0);
        CHECK_INT(g_w.admit_calls, 0);
        CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);
        teardown();
    }
}

typedef struct asker {
    const char *device_id;
    bool admitted;
    bool done;
} asker;

static void *ask_thread(void *arg) {
    asker *a = arg;
    a->admitted = request(a->device_id, "Phone");
    __atomic_store_n(&a->done, true, __ATOMIC_SEQ_CST);
    return NULL;
}

static void ask_setup(bool with_policy, uint32_t timeout_ms) {
    world_init(&g_w);
    g_w.config.access_mode = AC_ACCESS_ASK;
    g_w.ports.policy = with_policy ? &g_w.policy : NULL;
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.backend = &g_w.backend;
    o.clock = &g_w.clock;
    o.rng = &g_w.rng;
    o.no_ticker = true;
    o.ask_timeout_ms = timeout_ms;
    g_e = ac_create_ex(&g_w.config, &g_w.ports, &o);
    CHECK(g_e);
    ac_raop_fill_callbacks(&g_w.cb, g_e);
    CHECK_INT(ac_start(g_e), AC_OK);
}

/* Starts a connection thread that asks; returns the request id once ADMIT_REQUEST was emitted. */
static uint32_t ask_in_thread(pthread_t *t, asker *a) {
    CHECK(pthread_create(t, NULL, ask_thread, a) == 0);
    for (int i = 0; i < 500; i++) {
        const ac_event *ev = world_last(&g_w, g_e, AC_EV_ADMIT_REQUEST);
        if (ev) {
            return (uint32_t) ev->i0;
        }
        usleep(10000);
    }
    CHECK(!"no ADMIT_REQUEST");
    return 0;
}

static void ask_waits_for_ac_decide(void) {
    bool answers[] = {true, false};
    for (int i = 0; i < 2; i++) {
        ask_setup(false, 60000); /* a long timeout: only the decision ends the wait */
        pthread_t t;
        asker a = {"AA:BB:CC:DD:EE:01", !answers[i], false};
        uint32_t id = ask_in_thread(&t, &a);
        const ac_event *ev = world_last(&g_w, g_e, AC_EV_ADMIT_REQUEST);
        CHECK_INT(ev->i1, 60000);
        CHECK_STR(ev->s0, "Phone");
        CHECK_STR(ev->s1, "AA:BB:CC:DD:EE:01");
        usleep(20000);
        CHECK(!__atomic_load_n(&a.done, __ATOMIC_SEQ_CST)); /* blocked until the answer */
        CHECK_INT(ac_decide(g_e, id + 1000, true), AC_ERR_NOT_FOUND);
        CHECK_INT(ac_decide(g_e, id, answers[i]), AC_OK);
        pthread_join(t, NULL);
        CHECK(a.admitted == answers[i]);
        CHECK_INT(ac_decide(g_e, id, answers[i]), AC_ERR_NOT_FOUND); /* answered once */
        if (answers[i]) {
            CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 1);
        } else {
            CHECK_INT(world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED)->i0, AC_REJECT_DENIED);
        }
        teardown();
    }
}

static void ask_timeout_is_a_refusal(void) {
    ask_setup(false, 200);
    CHECK(!request("AA:BB:CC:DD:EE:01", "Phone")); /* nobody answers within 200 ms */
    const ac_event *req = world_last(&g_w, g_e, AC_EV_ADMIT_REQUEST);
    CHECK(req);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED)->i0, AC_REJECT_TIMEOUT);
    CHECK_INT(ac_decide(g_e, (uint32_t) req->i0, true), AC_ERR_NOT_FOUND); /* too late */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);
    teardown();
}

static void ask_stop_refuses_waiting_requests(void) {
    ask_setup(false, 60000);
    pthread_t t;
    asker a = {"AA:BB:CC:DD:EE:01", true, false};
    ask_in_thread(&t, &a);
    ac_stop(g_e);
    pthread_join(t, NULL);
    CHECK(!a.admitted);
    teardown();
}

static void ask_policy_hook_answers_first(void) {
    ask_setup(true, 200);
    g_w.policy_answer = true;
    CHECK(request("AA:BB:CC:DD:EE:01", "Phone")); /* admitted by the hook: nobody is asked */
    CHECK_INT(g_w.admit_calls, 1);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 0);
    g_w.policy_answer = false;
    CHECK(!request("AA:BB:CC:DD:EE:02", "Other")); /* the hook says no: the user is asked, nobody answers */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 1);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED)->i0, AC_REJECT_TIMEOUT);
    teardown();
}

/* A paired client that proves its key is not asked; one that only claims a paired device id is. */
static void ask_skips_paired_client(void) {
    ask_setup(false, 200);
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "Phone");
    CHECK(request("AA:BB:CC:DD:EE:01", "Phone"));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 0);
    CHECK(!request_as("AA:BB:CC:DD:EE:01", "Phone", false)); /* the id alone: asked, nobody answers */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 1);
    world_set_wall(&g_w, 1800000000 + 31 * 86400); /* expired: asked again */
    CHECK(!request("AA:BB:CC:DD:EE:01", "Phone"));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 2);
    teardown();
}

static void ask_paired_client_use_extends_pairing(void) {
    ask_setup(false, 200);
    const int64_t t0 = 1800000000;
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "Phone");
    world_set_wall(&g_w, t0 + 20 * 86400); /* used at day 20 */
    CHECK(request("AA:BB:CC:DD:EE:01", "Phone"));
    world_set_wall(&g_w, t0 + 45 * 86400); /* still paired: 25 days since the last use */
    CHECK(request("AA:BB:CC:DD:EE:01", "Phone"));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 0);
    world_set_wall(&g_w, t0 + 76 * 86400); /* 31 days without use: asked again */
    CHECK(!request("AA:BB:CC:DD:EE:01", "Phone"));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 1);
    teardown();
}

static void pin_flow_through_the_engine(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, true);
    CHECK_INT(ac_start(g_e), AC_OK);
    int32_t lib_code = g_w.start_pin_code;
    world_connect(&g_w);
    g_w.cb.display_pin(g_w.cb.cls, "9999");
    CHECK_INT(world_last(&g_w, g_e, AC_EV_PIN_SHOWN)->i0, lib_code);
    CHECK_INT(g_w.pin_code, lib_code);
    /* 60 s without entry: cleared, and the lib holds no code until the next one is shown */
    world_advance_ms(&g_w, 60000);
    ac_engine_tick(g_e);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 1);
    CHECK_INT(g_w.pin_code, -1);
    /* three wrong codes: braked */
    g_w.cb.display_pin(g_w.cb.cls, "x");
    g_w.cb.display_pin(g_w.cb.cls, "x");
    g_w.cb.display_pin(g_w.cb.cls, "x");
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_SHOWN), 4); /* the first one, then shown, wrong 1, wrong 2 */
    g_w.cb.display_pin(g_w.cb.cls, "x"); /* wrong 3: braked */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_SHOWN), 4); /* nothing shown while braked */
    CHECK_INT(g_w.pin_code, -1);                           /* and nothing the lib would accept */
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED);
    CHECK(ev);
    CHECK_INT(ev->i0, AC_REJECT_WRONG_PIN);
    CHECK_INT(ev->i1, 1); /* braked, not just wrong */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 2);
    /* the client hangs up with a code shown (a Mac does, before its prompt): the code stays, unchanged */
    world_advance_ms(&g_w, AC_PIN_BRAKE_MS);
    g_w.cb.display_pin(g_w.cb.cls, "x");
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_SHOWN), 5);
    int32_t shown = world_last(&g_w, g_e, AC_EV_PIN_SHOWN)->i0;
    world_disconnect(&g_w);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 2);
    CHECK_INT(g_w.pin_code, shown);
    /* stop with a code on screen clears it */
    world_connect(&g_w);
    ac_stop(g_e);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 3);
    teardown();
}

/*
 * The user's Cancel (ac_pin_cancel): the code on screen stops pairing at once (the lib holds none, PIN_CLEARED once),
 * a running stream and the connections stay, a second Cancel does nothing, and the next request shows a new code
 * with no wrong-code warning.
 */
static void pin_cancel_clears_the_code_and_keeps_the_stream(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_pin_cancel(NULL), AC_ERR_INVALID);
    CHECK_INT(ac_pin_cancel(g_e), AC_OK); /* stopped: nothing to clear */
    CHECK_INT(ac_start(g_e), AC_OK);
    CHECK_INT(ac_pin_cancel(g_e), AC_OK); /* no code on screen: nothing happens */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 0);
    world_stream(&g_w, g_e);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_VIDEO_CONFIGURED), 1);
    g_w.cb.display_pin(g_w.cb.cls, "x"); /* a newcomer asks for a code over the stream */
    int32_t shown = world_last(&g_w, g_e, AC_EV_PIN_SHOWN)->i0;
    CHECK_INT(g_w.pin_code, shown);
    int disconnects = g_w.disconnect_calls;
    CHECK_INT(ac_pin_cancel(g_e), AC_OK);
    CHECK_INT(g_w.pin_code, -1);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 1);
    CHECK_INT(g_w.disconnect_calls, disconnects);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_VIDEO_STOPPED), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CONN_CLOSED), 0);
    CHECK_INT(ac_pin_cancel(g_e), AC_OK); /* idempotent */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 1);
    g_w.cb.display_pin(g_w.cb.cls, "x");
    const ac_event *next = world_last(&g_w, g_e, AC_EV_PIN_SHOWN);
    CHECK(next->i0 != shown);
    CHECK_INT(next->i1, 0); /* a Cancel is no wrong entry */
    teardown();
}

/*
 * Only a local disconnect of every session is the user's refusal of the code: one session's disconnect and a
 * blocked streaming client leave the code on screen (it belongs to another client).
 */
static void pin_survives_a_targeted_disconnect_and_a_block(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_stream(&g_w, g_e);
    int32_t session = world_last(&g_w, g_e, AC_EV_CLIENT_CONNECTED)->session;
    g_w.cb.display_pin(g_w.cb.cls, "x");
    int32_t shown = world_last(&g_w, g_e, AC_EV_PIN_SHOWN)->i0;
    CHECK_INT(ac_disconnect(g_e, session), AC_OK);
    CHECK_INT(g_w.pin_code, shown);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 0);
    teardown();

    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "Phone");
    world_stream(&g_w, g_e);
    g_w.cb.display_pin(g_w.cb.cls, "x");
    shown = world_last(&g_w, g_e, AC_EV_PIN_SHOWN)->i0;
    int disconnects = g_w.disconnect_calls;
    CHECK_INT(ac_store_set_blocked(g_e, "AA:BB:CC:DD:EE:01", true), AC_OK);
    CHECK_INT(g_w.disconnect_calls, disconnects + 1); /* the blocked client is dropped */
    CHECK_INT(g_w.pin_code, shown);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 0);
    teardown();
}

/* ---- mDNS ---------------------------------------------------------------------------------------------- */

static int mdns_reg(uint32_t token, const char *name, const char *regtype, const uint8_t *txt, size_t len) {
    const ac_mdns_port *p = ac_core_mdns_port(g_e);
    CHECK(p->size >= sizeof(ac_mdns_port));
    return p->register_service(p->ctx, token, name, regtype, 7000, txt, len);
}

static void mdns_register_result_and_unregister(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    uint8_t txt[] = {3, 'a', '=', 'b'};
    CHECK_INT(mdns_reg(1, "Living room", "_airplay._tcp", txt, sizeof(txt)), AC_OK);
    CHECK_INT(g_w.mdns_last_token, 1); /* the shim's token goes through unchanged */
    CHECK_INT(g_w.mdns_last_port, 7000);
    CHECK_STR(g_w.mdns_last_regtype, "_airplay._tcp");
    CHECK_INT(mdns_reg(2, "021122334455@Living room", "_raop._tcp", txt, sizeof(txt)), AC_OK);
    ac_mdns_result(g_e, 1, true);
    ac_mdns_result(g_e, 2, false);
    ac_mdns_result(g_e, 999, true); /* unknown token: ignored */
    const ac_event *ok = world_last(&g_w, g_e, AC_EV_MDNS_REGISTERED);
    CHECK(ok);
    CHECK_STR(ok->s0, "_airplay._tcp");
    CHECK_STR(ok->s1, "Living room");
    const ac_event *bad = world_last(&g_w, g_e, AC_EV_MDNS_FAILED);
    CHECK(bad);
    CHECK_INT(bad->i0, AC_ERR_NETWORK);
    CHECK_STR(bad->s0, "_raop._tcp");
    CHECK_INT(world_count(&g_w, g_e, AC_EV_MDNS_REGISTERED), 1);
    const ac_mdns_port *p = ac_core_mdns_port(g_e);
    p->unregister(p->ctx, 1);
    CHECK_INT(g_w.mdns_unregister_calls, 1);
    p->unregister(p->ctx, 1);
    CHECK_INT(g_w.mdns_unregister_calls, 1);
    ac_stop(g_e); /* token 2 was left registered by the backend: the engine withdraws it */
    CHECK_INT(g_w.mdns_unregister_calls, 2);
    teardown();
}

static void mdns_register_refused_by_platform(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    g_w.mdns_register_rc = AC_ERR_NETWORK;
    CHECK_INT(mdns_reg(5, "n", "_airplay._tcp", NULL, 0), AC_ERR_NETWORK);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_MDNS_FAILED)->i0, AC_ERR_NETWORK);
    ac_mdns_result(g_e, 5, true); /* refused: not remembered */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_MDNS_REGISTERED), 0);
    CHECK_INT(mdns_reg(6, NULL, "_airplay._tcp", NULL, 0), AC_ERR_INVALID);
    teardown();
}

/* ---- Reconfigure and controls -------------------------------------------------------------------------- */

static void reconfigure_rename_republishes(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    ac_config c = g_w.config;
    c.name = "Bedroom";
    CHECK_INT(ac_reconfigure(g_e, &c), AC_OK);
    CHECK_INT(g_w.republish_calls, 1);
    CHECK_STR(g_w.republish_name, "Bedroom");
    CHECK_INT(g_w.stop_calls, 0);
    c.version = 9;
    CHECK_INT(ac_reconfigure(g_e, &c), AC_ERR_INVALID);
    teardown();
}

static void reconfigure_video_settings_restart(void) {
    int changes = 4;
    for (int i = 0; i < changes; i++) {
        world_init(&g_w);
        g_e = world_engine(&g_w, false);
        CHECK_INT(ac_start(g_e), AC_OK);
        ac_config c = g_w.config;
        if (i == 0) c.max_w = 1280, c.max_h = 720;
        if (i == 1) c.max_fps = 30;
        if (i == 2) c.h265 = false;
        if (i == 3) c.access_mode = AC_ACCESS_OPEN;
        CHECK_INT(ac_reconfigure(g_e, &c), AC_OK);
        CHECK_INT(g_w.stop_calls, 1);
        CHECK_INT(g_w.start_calls, 2);
        CHECK_INT(g_w.start_config.max_fps, c.max_fps);
        CHECK_INT(g_w.start_config.h265, c.h265);
        teardown();
    }
}

static void reconfigure_when_stopped_only_stores(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    ac_config c = g_w.config;
    c.max_fps = 30;
    c.name = "Office";
    CHECK_INT(ac_reconfigure(g_e, &c), AC_OK);
    CHECK_INT(g_w.start_calls, 0);
    CHECK_INT(g_w.republish_calls, 0);
    CHECK_INT(ac_start(g_e), AC_OK);
    CHECK_INT(g_w.start_config.max_fps, 30);
    CHECK_STR(g_w.start_config.name, "Office");
    teardown();
}

static void mute_and_av_offset_are_stored(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK(!ac_engine_muted(g_e));
    CHECK_INT(ac_set_muted(g_e, true), AC_OK);
    CHECK(ac_engine_muted(g_e));
    CHECK_INT(ac_set_av_offset_ms(g_e, -500), AC_OK);
    CHECK_INT(ac_engine_av_offset_ms(g_e), -500);
    CHECK_INT(ac_set_av_offset_ms(g_e, 500), AC_OK);
    CHECK_INT(ac_set_av_offset_ms(g_e, 501), AC_ERR_INVALID);
    CHECK_INT(ac_set_av_offset_ms(g_e, -501), AC_ERR_INVALID);
    CHECK_INT(ac_engine_av_offset_ms(g_e), 500);
    CHECK_INT(ac_set_muted(NULL, true), AC_ERR_INVALID);
    CHECK_INT(ac_decide(NULL, 1, true), AC_ERR_INVALID);
    teardown();
}

static void blocking_the_current_client_disconnects_it(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "Phone");
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:02", "b3Ro", "Other");
    world_stream(&g_w, g_e);
    CHECK_INT(ac_store_set_blocked(g_e, "AA:BB:CC:DD:EE:02", true), AC_OK);
    CHECK_INT(g_w.disconnect_calls, 0); /* not the one on screen */
    CHECK_INT(ac_store_set_blocked(g_e, "AA:BB:CC:DD:EE:01", true), AC_OK);
    CHECK_INT(g_w.disconnect_calls, 1);
    CHECK_INT(g_w.clear_calls, 1);
    CHECK_INT(g_w.clear_reasons[0], AC_STOP_LOCAL_DISCONNECT);
    teardown();
}

static void store_api_passthrough(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    size_t n = 9;
    CHECK_INT(ac_store_list(g_e, NULL, 0, &n), AC_OK);
    CHECK_INT(n, 0);
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "Phone");
    CHECK_INT(ac_store_list(g_e, NULL, 0, &n), AC_OK);
    CHECK_INT(n, 1);
    CHECK_INT(ac_store_remove(g_e, "nobody"), AC_ERR_NOT_FOUND);
    CHECK_INT(ac_store_set_blocked(g_e, "nobody", true), AC_ERR_NOT_FOUND);
    CHECK_INT(ac_store_remove(g_e, "AA:BB:CC:DD:EE:01"), AC_OK);
    CHECK_INT(ac_store_list(g_e, NULL, 0, &n), AC_OK);
    CHECK_INT(n, 0);
    CHECK_INT(ac_store_list(g_e, NULL, 1, &n), AC_ERR_INVALID);
    CHECK_INT(ac_store_remove(g_e, NULL), AC_ERR_INVALID);
    /* the file store survives a new engine on the same path */
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:03", "a2V5", "Again");
    ac_destroy(g_e);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_store_list(g_e, NULL, 0, &n), AC_OK);
    CHECK_INT(n, 1);
    teardown();
}

static void corrupt_store_is_reported(void) {
    world_init(&g_w);
    FILE *f = fopen(g_w.store_path, "wb");
    CHECK(f);
    fputs("junk\n", f);
    fclose(f);
    g_e = world_engine(&g_w, false);
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_ERROR);
    CHECK(ev);
    CHECK_INT(ev->i0, AC_ERR_IO);
    teardown();
}

/* ---- Events through the engine ------------------------------------------------------------------------- */

static void event_text_is_cut_safely(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    char name[300];
    memset(name, 0, sizeof(name));
    for (int i = 0; i < 100; i++) {
        memcpy(name + i * 2, "\xC3\xA9", 2); /* 200 bytes of U+00E9 */
    }
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", key_of("AA:BB:CC:DD:EE:01"), "Phone");
    world_connect(&g_w);
    CHECK(request("AA:BB:CC:DD:EE:01", name));
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_CLIENT_CONNECTED);
    CHECK_INT(strlen(ev->s0), 126); /* 127 would split a character */
    teardown();
}

static void overflow_keeps_pin_and_video_stopped(void) {
    world_init(&g_w);
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.backend = &g_w.backend;
    o.clock = &g_w.clock;
    o.rng = &g_w.rng;
    o.no_ticker = true;
    o.queue_capacity = 32;
    g_e = ac_create_ex(&g_w.config, &g_w.ports, &o);
    CHECK(g_e);
    ac_raop_fill_callbacks(&g_w.cb, g_e);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_stream(&g_w, g_e);
    ac_engine_flush_events(g_e);
    world_hold_sink(&g_w, true);
    g_w.cb.mirror_video_running(g_w.cb.cls, true);
    ac_mdns_result(g_e, 0, true);
    uint32_t t = 1;
    mdns_reg(t, "n", "_airplay._tcp", NULL, 0);
    ac_mdns_result(g_e, t, true); /* the dispatcher takes this one and blocks in the sink */
    world_wait_sink_blocked(&g_w);
    for (int i = 0; i < 100; i++) {
        ac_mdns_result(g_e, t, true); /* floods the queue with ordinary events */
    }
    CHECK(ac_engine_dropped_events(g_e) > 0);
    world_connect(&g_w);
    g_w.cb.display_pin(g_w.cb.cls, "x");
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_RTP_SHUTDOWN);
    world_hold_sink(&g_w, false);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_SHOWN), 1);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_VIDEO_STOPPED), 1);
    CHECK(world_count(&g_w, g_e, AC_EV_MDNS_REGISTERED) < 101);
    teardown();
}

static void ticker_thread_runs_the_watchdog(void) {
    world_init(&g_w);
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.backend = &g_w.backend;
    o.clock = &g_w.clock; /* virtual time, real ticker thread */
    o.rng = &g_w.rng;
    g_e = ac_create_ex(&g_w.config, &g_w.ports, &o);
    CHECK(g_e);
    ac_raop_fill_callbacks(&g_w.cb, g_e);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_stream(&g_w, g_e);
    world_advance_ms(&g_w, 16000);
    for (int i = 0; i < 100; i++) {
        pthread_mutex_lock(&g_w.mu);
        int clears = g_w.clear_calls;
        pthread_mutex_unlock(&g_w.mu);
        if (clears) {
            break;
        }
        usleep(20000);
    }
    pthread_mutex_lock(&g_w.mu);
    CHECK_INT(g_w.clear_calls, 1);
    CHECK_INT(g_w.clear_reasons[0], AC_STOP_WATCHDOG);
    pthread_mutex_unlock(&g_w.mu);
    teardown();
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"create_refuses_bad_config_and_ports", create_refuses_bad_config_and_ports},
        {"config_strings_are_copied", config_strings_are_copied},
        {"start_twice_and_start_failure", start_twice_and_start_failure},
        {"open_mode_admits_without_pin", open_mode_admits_without_pin},
        {"pin_mode_admits_only_proved_clients", pin_mode_admits_only_proved_clients},
        {"session_numbers_wrap_after_int32_max", session_numbers_wrap_after_int32_max},
        {"blocked_client_is_refused_in_every_mode", blocked_client_is_refused_in_every_mode},
        {"ask_waits_for_ac_decide", ask_waits_for_ac_decide},
        {"ask_timeout_is_a_refusal", ask_timeout_is_a_refusal},
        {"ask_stop_refuses_waiting_requests", ask_stop_refuses_waiting_requests},
        {"ask_policy_hook_answers_first", ask_policy_hook_answers_first},
        {"ask_skips_paired_client", ask_skips_paired_client},
        {"ask_paired_client_use_extends_pairing", ask_paired_client_use_extends_pairing},
        {"pin_flow_through_the_engine", pin_flow_through_the_engine},
        {"pin_cancel_clears_the_code_and_keeps_the_stream", pin_cancel_clears_the_code_and_keeps_the_stream},
        {"pin_survives_a_targeted_disconnect_and_a_block", pin_survives_a_targeted_disconnect_and_a_block},
        {"mdns_register_result_and_unregister", mdns_register_result_and_unregister},
        {"mdns_register_refused_by_platform", mdns_register_refused_by_platform},
        {"reconfigure_rename_republishes", reconfigure_rename_republishes},
        {"reconfigure_video_settings_restart", reconfigure_video_settings_restart},
        {"reconfigure_when_stopped_only_stores", reconfigure_when_stopped_only_stores},
        {"mute_and_av_offset_are_stored", mute_and_av_offset_are_stored},
        {"blocking_the_current_client_disconnects_it", blocking_the_current_client_disconnects_it},
        {"store_api_passthrough", store_api_passthrough},
        {"corrupt_store_is_reported", corrupt_store_is_reported},
        {"event_text_is_cut_safely", event_text_is_cut_safely},
        {"overflow_keeps_pin_and_video_stopped", overflow_keeps_pin_and_video_stopped},
        {"ticker_thread_runs_the_watchdog", ticker_thread_runs_the_watchdog},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
