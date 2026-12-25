/*
 * Moonie AirCast breaker: holes in the engine core found with the fake backend and ports. Each case states the
 * expected behaviour in one line; a failing case is a reproduction, not a description of the current code.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include "ac_pin.h"
#include "ac_store_file.h"
#include "check.h"
#include "fakes.h"

static world g_w;
static ac_engine *g_e;

static void teardown(void) {
    world_done(&g_w, g_e);
}

static bool request(const char *device_id, const char *name) {
    bool admit = false;
    g_w.cb.report_client_request(g_w.cb.cls, (char *) device_id, "Mac14,2", (char *) name, NULL, &admit);
    return admit;
}

/* ---- Access control ------------------------------------------------------------------------------------ */

/*
 * Expected: in access mode PIN, a client that never paired (no register_client) and never proved a paired key
 * (no successful check_register) is refused at SETUP. UxPlay calls report_client_request from SETUP whether or
 * not the connection ran pair-setup-pin / pair-verify, so the engine is the only gate.
 */
static void break_pin_mode_refuses_unverified_client(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_connect(&g_w);
    CHECK(!request("AA:BB:CC:DD:EE:66", "Intruder"));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);
    teardown();
}

/*
 * Expected: in access mode ASK, a device id alone is not proof of a pairing: a client that only claims the device
 * id of a paired phone (sent in clear in every SETUP) is still asked. lib/ runs no pair-verify in ASK mode
 * (pin_pw 0), so nothing ties the claimed id to the paired key.
 */
static void break_ask_mode_trusts_claimed_device_id(void) {
    world_init(&g_w);
    g_w.config.access_mode = AC_ACCESS_ASK;
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.backend = &g_w.backend;
    o.clock = &g_w.clock;
    o.rng = &g_w.rng;
    o.no_ticker = true;
    o.ask_timeout_ms = 100;
    g_e = ac_create_ex(&g_w.config, &g_w.ports, &o);
    CHECK(g_e);
    ac_raop_fill_callbacks(&g_w.cb, g_e);
    CHECK_INT(ac_start(g_e), AC_OK);
    /* The owner's phone paired earlier (in PIN mode); the store keeps its id and key. */
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "b3duZXIta2V5", "Owner's phone");
    world_connect(&g_w);
    /* Another device sends SETUP with the phone's device id and no proof of its key. */
    request("AA:BB:CC:DD:EE:01", "Owner's phone");
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ADMIT_REQUEST), 1);
    teardown();
}

/* ---- Reconfigure --------------------------------------------------------------------------------------- */

/* Expected: leaving access mode PIN while a code is on screen takes the code off the screen (PIN_CLEARED). */
static void break_reconfigure_pin_to_open_clears_pin(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_connect(&g_w);
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_SHOWN), 1);
    ac_config c = g_w.config;
    c.access_mode = AC_ACCESS_OPEN;
    CHECK_INT(ac_reconfigure(g_e, &c), AC_OK);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 1);
    teardown();
}

/* ---- Backend handle lifetime ----------------------------------------------------------------------------- */

/*
 * A backend whose handle is freed by stop, like UxPlay's (ac_backend_uxplay.c frees it in ux_stop). Its slow
 * calls (disconnect, republish) wait a little inside, the way raop_remove_known_connections or a new dnssd do.
 * It records a stop that freed the handle while one of them was still running on it.
 */
typedef struct slow_backend {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int in_flight;      /* disconnect or republish calls running */
    bool entered;       /* a slow call started */
    int stop_in_flight; /* stops that ran while a slow call was running: a use after free in the product */
    int stops;
} slow_backend;

static slow_backend g_sb;

static int sb_start(void *ctx, ac_engine *engine, const ac_backend_params *p, void **handle, uint16_t *port) {
    (void) ctx;
    (void) engine;
    (void) p;
    *handle = malloc(16);
    *port = 7000;
    return AC_OK;
}

static void sb_stop(void *ctx, void *handle) {
    (void) ctx;
    pthread_mutex_lock(&g_sb.mu);
    g_sb.stops++;
    if (g_sb.in_flight > 0) {
        g_sb.stop_in_flight++;
    }
    pthread_cond_broadcast(&g_sb.cv);
    pthread_mutex_unlock(&g_sb.mu);
    free(handle);
}

static void sb_set_pin(void *ctx, void *handle, uint16_t code) {
    (void) ctx;
    (void) handle;
    (void) code;
}

/* Runs for up to 300 ms, or until a stop happened meanwhile. */
static void slow_call(void) {
    pthread_mutex_lock(&g_sb.mu);
    g_sb.in_flight++;
    g_sb.entered = true;
    int stops = g_sb.stops;
    pthread_cond_broadcast(&g_sb.cv);
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_nsec += 300 * 1000000L;
    deadline.tv_sec += deadline.tv_nsec / 1000000000L;
    deadline.tv_nsec %= 1000000000L;
    while (g_sb.stops == stops) {
        if (pthread_cond_timedwait(&g_sb.cv, &g_sb.mu, &deadline) != 0) {
            break;
        }
    }
    g_sb.in_flight--;
    pthread_mutex_unlock(&g_sb.mu);
}

static void sb_disconnect(void *ctx, void *handle) {
    (void) ctx;
    (void) handle;
    slow_call();
}

static int sb_republish(void *ctx, void *handle, const char *name) {
    (void) ctx;
    (void) handle;
    (void) name;
    slow_call();
    return AC_OK;
}

static void slow_world(void) {
    world_init(&g_w);
    memset(&g_sb, 0, sizeof(g_sb));
    pthread_mutex_init(&g_sb.mu, NULL);
    pthread_cond_init(&g_sb.cv, NULL);
    g_w.backend = (ac_backend){NULL, sb_start, sb_stop, sb_set_pin, sb_disconnect, sb_republish};
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
}

static void wait_entered(void) {
    pthread_mutex_lock(&g_sb.mu);
    while (!g_sb.entered) {
        pthread_cond_wait(&g_sb.cv, &g_sb.mu);
    }
    pthread_mutex_unlock(&g_sb.mu);
}

static void *disconnect_thread(void *arg) {
    (void) arg;
    ac_disconnect(g_e, AC_SESSION_NONE);
    return NULL;
}

static void *rename_thread(void *arg) {
    (void) arg;
    ac_config c = g_w.config;
    c.name = "Kitchen";
    ac_reconfigure(g_e, &c);
    return NULL;
}

/* Expected: ac_stop never frees the backend handle while ac_disconnect is still using it on another thread. */
static void break_stop_while_disconnect_runs(void) {
    slow_world();
    pthread_t t;
    pthread_create(&t, NULL, disconnect_thread, NULL);
    wait_entered();
    ac_stop(g_e);
    pthread_join(t, NULL);
    CHECK_INT(g_sb.stop_in_flight, 0);
    teardown();
}

/* Expected: ac_stop never frees the backend handle while a rename (ac_reconfigure -> republish) still uses it. */
static void break_stop_while_republish_runs(void) {
    slow_world();
    pthread_t t;
    pthread_create(&t, NULL, rename_thread, NULL);
    wait_entered();
    ac_stop(g_e);
    pthread_join(t, NULL);
    CHECK_INT(g_sb.stop_in_flight, 0);
    teardown();
}

/* Expected: the deferred disconnect of a connection reset (ticker) never runs on a handle ac_stop freed. */
static void *tick_thread(void *arg) {
    (void) arg;
    ac_engine_tick(g_e);
    return NULL;
}

static void break_stop_while_deferred_disconnect_runs(void) {
    slow_world();
    g_w.cb.conn_reset(g_w.cb.cls, 0); /* the housekeeping thread will drop the connections */
    pthread_t t;
    pthread_create(&t, NULL, tick_thread, NULL);
    wait_entered();
    ac_stop(g_e);
    pthread_join(t, NULL);
    CHECK_INT(g_sb.stop_in_flight, 0);
    teardown();
}

/* ---- Video during stop ----------------------------------------------------------------------------------- */

/* A backend stop that, like raop_destroy joining a mirror thread busy with a new stream, reports a codec. */

static void late_codec_stop(void *ctx, void *handle) {
    world *w = ctx;
    (void) handle;
    w->stop_calls++;
    w->cb.video_set_codec(w->cb.cls, VIDEO_CODEC_H264);
    world_frame(w);
}

/* Expected: once ac_stop has returned, the video sink is not left configured (any late configure is cleared). */
static void break_codec_reported_during_stop_is_cleared(void) {
    world_init(&g_w);
    g_w.backend.stop = late_codec_stop;
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    ac_stop(g_e);
    pthread_mutex_lock(&g_w.mu);
    int configured = g_w.configure_calls;
    int cleared = g_w.clear_calls;
    pthread_mutex_unlock(&g_w.mu);
    CHECK(configured == 0 || cleared >= configured);
    teardown();
}

/* ---- Paired client store --------------------------------------------------------------------------------- */

/* A whole PIN pairing on its own connection, like the lib: a code shown, the SETUP that proved it, register. */
static void pin_pair(const char *device_id, const char *key, const char *name) {
    world_connect(&g_w);
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    world_pin_setup(&g_w, device_id, key, name);
    world_disconnect(&g_w);
}

/*
 * Expected: expired pairings do not hold the store's places forever. With the store full of pairings that all
 * expired, a new client still pairs (CLIENT_PAIRED, not ERROR).
 */
static void break_store_full_of_expired_pairings_accepts_a_new_one(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    for (unsigned i = 0; i < AC_STORE_MAX_DEVICES; i++) {
        char id[32];
        char key[32];
        snprintf(id, sizeof(id), "AA:BB:CC:DD:%02X:%02X", i / 256, i % 256);
        snprintf(key, sizeof(key), "a2V5LSVk%u", i);
        pin_pair(id, key, "Old guest");
        CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 1);
        world_clear_events(&g_w, g_e); /* five events per pairing: more than the recorder holds in all */
    }
    size_t stored = 0;
    CHECK_INT(ac_store_list(g_e, NULL, 0, &stored), AC_OK);
    CHECK_INT(stored, AC_STORE_MAX_DEVICES);
    world_set_wall(&g_w, 1800000000 + 400LL * 86400); /* a year later: every pairing expired long ago */
    world_clear_events(&g_w, g_e);
    pin_pair("AA:BB:CC:DD:FF:FF", "bmV3LWtleQ", "New phone");
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ERROR), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 1);
    teardown();
}

/* Held: every byte value 1..255 in a name, and names cut at the limit, survive a save and a reload. */
static void break_store_names_with_any_byte_round_trip(void) {
    char dir[256];
    make_temp_dir(dir, sizeof(dir));
    char path[512];
    snprintf(path, sizeof(path), "%s/paired.txt", dir);
    uint32_t seed = 12345;
    ac_paired_device written[64];
    int status = 0;
    ac_file_store *fs = ac_file_store_open(path, &status);
    CHECK(fs);
    const ac_store *s = ac_file_store_port(fs);
    for (int i = 0; i < 64; i++) {
        ac_paired_device d;
        memset(&d, 0, sizeof(d));
        d.size = sizeof(d);
        snprintf(d.device_id, sizeof(d.device_id), "id-%d", i);
        snprintf(d.pubkey_b64, sizeof(d.pubkey_b64), "key+/%d=", i);
        size_t len = (size_t) (i * 2 < AC_NAME_MAX - 1 ? i * 2 : AC_NAME_MAX - 1);
        for (size_t k = 0; k < len; k++) {
            seed = seed * 1103515245u + 12345u;
            d.name[k] = (char) (1 + (seed >> 16) % 255); /* 1..255: tab, CR, LF, backslash, high bytes */
        }
        d.paired_at = i;
        d.expires_at = i % 3 ? 0 : 1800000000 + i;
        d.blocked = i % 2;
        CHECK_INT(s->add(s->ctx, &d), AC_OK);
        written[i] = d;
    }
    ac_file_store_close(fs);
    fs = ac_file_store_open(path, &status);
    CHECK_INT(status, AC_OK);
    s = ac_file_store_port(fs);
    ac_paired_device back[64];
    size_t n = 0;
    CHECK_INT(s->list(s->ctx, back, 64, &n), AC_OK);
    CHECK_INT(n, 64);
    for (int i = 0; i < 64; i++) {
        CHECK_STR(back[i].device_id, written[i].device_id);
        CHECK_STR(back[i].pubkey_b64, written[i].pubkey_b64);
        CHECK_STR(back[i].name, written[i].name);
        CHECK_INT(back[i].expires_at, written[i].expires_at);
        CHECK_INT(back[i].blocked, written[i].blocked);
    }
    ac_file_store_close(fs);
    remove_tree(dir);
}

/* Held: the expiry boundary is exact. Used at t, 30 days: valid until t + 30 d - 1 s, refused at t + 30 d. */
static void break_expiry_boundary_is_exact(void) {
    world_init(&g_w);
    g_w.config.access_mode = AC_ACCESS_OPEN;
    g_e = world_engine(&g_w, false);
    CHECK_INT(ac_start(g_e), AC_OK);
    const int64_t t0 = 1800000000;
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "Phone");
    world_set_wall(&g_w, t0 + 30 * 86400 - 1);
    CHECK(g_w.cb.check_register(g_w.cb.cls, "a2V5")); /* last second: still paired, and the use extends it */
    world_set_wall(&g_w, t0 + 30 * 86400 - 1 + 30 * 86400);
    CHECK(!g_w.cb.check_register(g_w.cb.cls, "a2V5"));
    CHECK_INT(world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED)->i0, AC_REJECT_EXPIRED);
    teardown();
}

/* ---- Event queue ------------------------------------------------------------------------------------------ */

/*
 * Expected: a burst that fills the queue never leaves the UI with a stale PIN: when PIN_SHOWN gets through
 * (reserved slot), the PIN_CLEARED that follows it gets through too.
 */
static void break_overflow_keeps_pin_cleared(void) {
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
    const ac_mdns_port *mdns = ac_core_mdns_port(g_e);
    CHECK_INT(mdns->register_service(mdns->ctx, 7, "n", "_airplay._tcp", 7000, NULL, 0), AC_OK);
    world_hold_sink(&g_w, true);
    ac_mdns_result(g_e, 7, true); /* the dispatcher takes this one and blocks in the sink */
    world_wait_sink_blocked(&g_w);
    for (int i = 0; i < 100; i++) {
        ac_mdns_result(g_e, 7, true); /* floods the queue with ordinary events */
    }
    world_connect(&g_w);
    g_w.cb.display_pin(g_w.cb.cls, "x"); /* PIN_SHOWN: reserved, kept */
    world_pin_setup(&g_w, "AA:BB:CC:DD:EE:01", "a2V5", "Phone"); /* the code was used */
    world_hold_sink(&g_w, false);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_SHOWN), 1);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 1);
    teardown();
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"break_pin_mode_refuses_unverified_client", break_pin_mode_refuses_unverified_client},
        {"break_ask_mode_trusts_claimed_device_id", break_ask_mode_trusts_claimed_device_id},
        {"break_reconfigure_pin_to_open_clears_pin", break_reconfigure_pin_to_open_clears_pin},
        {"break_stop_while_disconnect_runs", break_stop_while_disconnect_runs},
        {"break_stop_while_republish_runs", break_stop_while_republish_runs},
        {"break_stop_while_deferred_disconnect_runs", break_stop_while_deferred_disconnect_runs},
        {"break_codec_reported_during_stop_is_cleared", break_codec_reported_during_stop_is_cleared},
        {"break_store_full_of_expired_pairings_accepts_a_new_one",
         break_store_full_of_expired_pairings_accepts_a_new_one},
        {"break_store_names_with_any_byte_round_trip", break_store_names_with_any_byte_round_trip},
        {"break_expiry_boundary_is_exact", break_expiry_boundary_is_exact},
        {"break_overflow_keeps_pin_cleared", break_overflow_keeps_pin_cleared},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
