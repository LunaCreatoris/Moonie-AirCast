/* Moonie AirCast native core tests: the fakes. See fakes.h. */
#define _GNU_SOURCE
#include "fakes.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "check.h"

/* ---- Clock and randomness ------------------------------------------------------------------------------ */

static int64_t clock_mono(void *ctx) {
    fake_clock *c = ctx;
    pthread_mutex_lock(&c->mu);
    int64_t v = c->mono_ms;
    pthread_mutex_unlock(&c->mu);
    return v;
}

static int64_t clock_wall(void *ctx) {
    fake_clock *c = ctx;
    pthread_mutex_lock(&c->mu);
    int64_t v = c->wall_s;
    pthread_mutex_unlock(&c->mu);
    return v;
}

static int64_t clock_mono_ns(void *ctx) {
    return clock_mono(ctx) * 1000000;
}

/* A fixed realtime base: the protocol's ntp_time_local of the tests is this base plus the monotonic time. */
#define FAKE_REAL_BASE_NS 1700000000000000000LL

static int64_t clock_real_ns(void *ctx) {
    return FAKE_REAL_BASE_NS + clock_mono_ns(ctx);
}

static uint32_t rng_next(void *ctx) {
    fake_rng *r = ctx;
    /* SplitMix64: fixed seed, same values on every machine. */
    uint64_t z = (r->state += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return (uint32_t) ((z ^ (z >> 31)) >> 16);
}

void world_advance_ms(world *w, int64_t ms) {
    pthread_mutex_lock(&w->clock_state.mu);
    w->clock_state.mono_ms += ms;
    w->clock_state.wall_s += ms / 1000;
    pthread_mutex_unlock(&w->clock_state.mu);
}

void world_set_wall(world *w, int64_t s) {
    pthread_mutex_lock(&w->clock_state.mu);
    w->clock_state.wall_s = s;
    pthread_mutex_unlock(&w->clock_state.mu);
}

/* ---- Event sink ----------------------------------------------------------------------------------------- */

static void sink_emit(void *ctx, const ac_event *ev) {
    world *w = ctx;
    pthread_mutex_lock(&w->mu);
    while (w->hold_sink) {
        w->sink_waiting = true;
        pthread_cond_broadcast(&w->cv);
        pthread_cond_wait(&w->cv, &w->mu);
    }
    w->sink_waiting = false;
    if (w->event_count < MAX_RECORDED) {
        w->events[w->event_count++] = *ev;
    }
    pthread_mutex_unlock(&w->mu);
}

void world_hold_sink(world *w, bool hold) {
    pthread_mutex_lock(&w->mu);
    w->hold_sink = hold;
    pthread_cond_broadcast(&w->cv);
    pthread_mutex_unlock(&w->mu);
}

void world_wait_sink_blocked(world *w) {
    pthread_mutex_lock(&w->mu);
    while (!w->sink_waiting) {
        pthread_cond_wait(&w->cv, &w->mu);
    }
    pthread_mutex_unlock(&w->mu);
}

int world_count(world *w, ac_engine *e, uint16_t type) {
    ac_engine_flush_events(e);
    pthread_mutex_lock(&w->mu);
    int n = 0;
    for (int i = 0; i < w->event_count; i++) {
        n += w->events[i].type == type;
    }
    pthread_mutex_unlock(&w->mu);
    return n;
}

const ac_event *world_last(world *w, ac_engine *e, uint16_t type) {
    ac_engine_flush_events(e);
    pthread_mutex_lock(&w->mu);
    const ac_event *found = NULL;
    for (int i = w->event_count - 1; i >= 0 && !found; i--) {
        if (w->events[i].type == type) {
            found = &w->events[i];
        }
    }
    pthread_mutex_unlock(&w->mu);
    return found;
}

void world_clear_events(world *w, ac_engine *e) {
    ac_engine_flush_events(e);
    pthread_mutex_lock(&w->mu);
    w->event_count = 0;
    pthread_mutex_unlock(&w->mu);
}

/* ---- Video sink ----------------------------------------------------------------------------------------- */

static int video_configure(void *ctx, int32_t codec, uint32_t width, uint32_t height) {
    world *w = ctx;
    pthread_mutex_lock(&w->mu);
    w->configure_calls++;
    w->last_codec = codec;
    w->last_w = width;
    w->last_h = height;
    int rc = w->configure_rc;
    pthread_mutex_unlock(&w->mu);
    return rc;
}

static int video_submit(void *ctx, const uint8_t *annexb, size_t len, int64_t pts_ns) {
    world *w = ctx;
    (void) annexb;
    pthread_mutex_lock(&w->mu);
    w->submit_calls++;
    w->last_pts = pts_ns;
    w->last_len = len;
    pthread_mutex_unlock(&w->mu);
    return AC_OK;
}

static void video_flush(void *ctx) {
    world *w = ctx;
    pthread_mutex_lock(&w->mu);
    w->flush_calls++;
    pthread_mutex_unlock(&w->mu);
}

static void video_stop_and_clear(void *ctx, int32_t reason) {
    world *w = ctx;
    pthread_mutex_lock(&w->mu);
    if (w->clear_calls < 64) {
        w->clear_reasons[w->clear_calls] = reason;
    }
    w->clear_calls++;
    pthread_mutex_unlock(&w->mu);
}

static void video_stats(void *ctx, ac_video_stats *out) {
    (void) ctx;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
}

/* ---- mDNS ----------------------------------------------------------------------------------------------- */

static int mdns_register(void *ctx, uint32_t token, const char *name, const char *regtype, uint16_t port,
                         const uint8_t *txt, size_t len) {
    world *w = ctx;
    (void) name;
    (void) txt;
    (void) len;
    w->mdns_register_calls++;
    w->mdns_last_token = token;
    w->mdns_last_port = port;
    snprintf(w->mdns_last_regtype, sizeof(w->mdns_last_regtype), "%s", regtype);
    return w->mdns_register_rc;
}

static void mdns_unregister(void *ctx, uint32_t token) {
    world *w = ctx;
    (void) token;
    w->mdns_unregister_calls++;
}

/* ---- Policy --------------------------------------------------------------------------------------------- */

static bool policy_admit(void *ctx, uint32_t request_id, const char *device_id, const char *name, const char *model,
                         uint32_t timeout_ms) {
    world *w = ctx;
    (void) device_id;
    (void) name;
    (void) model;
    pthread_mutex_lock(&w->mu);
    w->admit_calls++;
    w->admit_request_id = request_id;
    w->admit_timeout_ms = timeout_ms;
    bool answer = w->policy_answer;
    pthread_mutex_unlock(&w->mu);
    return answer;
}

/* ---- Backend -------------------------------------------------------------------------------------------- */

static int backend_start(void *ctx, ac_engine *engine, const ac_backend_params *p, void **handle, uint16_t *port) {
    world *w = ctx;
    w->start_calls++;
    if (w->start_rc != AC_OK) {
        return w->start_rc;
    }
    w->engine = engine;
    w->start_config = *p->config;
    snprintf(w->start_name, sizeof(w->start_name), "%s", p->config->name);
    snprintf(w->start_device_id, sizeof(w->start_device_id), "%s", p->config->device_id);
    snprintf(w->start_keyfile, sizeof(w->start_keyfile), "%s", p->config->keyfile_path);
    w->start_config.name = w->start_name;
    w->start_config.device_id = w->start_device_id;
    w->start_config.keyfile_path = w->start_keyfile;
    w->start_pin_code = p->pin_code;
    w->pin_code = -1; /* like UxPlay: no code until the engine shows one */
    *handle = w;
    *port = 7000;
    return AC_OK;
}

static void close_all(world *w) {
    while (w->stop_closes_connections && w->open_connections > 0) {
        w->open_connections--;
        w->cb.conn_destroy(w->cb.cls);
    }
}

static void backend_stop(void *ctx, void *handle) {
    world *w = ctx;
    CHECK(handle == w);
    w->stop_calls++;
    close_all(w);
}

static void backend_set_pin(void *ctx, void *handle, uint16_t code) {
    world *w = ctx;
    CHECK(handle == w);
    w->set_pin_calls++;
    w->pin_code = code == AC_BACKEND_NO_PIN ? -1 : code;
}

static void backend_disconnect(void *ctx, void *handle) {
    world *w = ctx;
    CHECK(handle == w);
    w->disconnect_calls++;
    close_all(w);
}

static int backend_republish(void *ctx, void *handle, const char *name) {
    world *w = ctx;
    CHECK(handle == w);
    w->republish_calls++;
    snprintf(w->republish_name, sizeof(w->republish_name), "%s", name);
    return AC_OK;
}

/* ---- World ---------------------------------------------------------------------------------------------- */

void make_temp_dir(char *out, size_t cap) {
    const char *base = getenv("TMPDIR");
    if (!base || !*base) {
        base = "/tmp";
    }
    snprintf(out, cap, "%s/aircast-core-XXXXXX", base);
    CHECK(mkdtemp(out) != NULL);
}

void remove_tree(const char *path) {
    DIR *d = opendir(path);
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d))) {
            if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) {
                continue;
            }
            char child[1024];
            snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
            struct stat st;
            if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
                remove_tree(child);
            } else {
                unlink(child);
            }
        }
        closedir(d);
    }
    rmdir(path);
}

void world_init(world *w) {
    memset(w, 0, sizeof(*w));
    pthread_mutex_init(&w->clock_state.mu, NULL);
    w->clock_state.mono_ms = 1000000;
    w->clock_state.wall_s = 1800000000; /* 2027-01-15, fixed */
    w->rng_state.state = 42;
    w->clock = (ac_clock){&w->clock_state, clock_mono, clock_wall};
    w->rng = (ac_rng){&w->rng_state, rng_next};
    w->ns_clock = (ac_ns_clock){&w->clock_state, clock_mono_ns, clock_real_ns};
    pthread_mutex_init(&w->mu, NULL);
    pthread_cond_init(&w->cv, NULL);
    w->pin_code = -1;
    w->stop_closes_connections = true;

    w->sink = (ac_event_sink){sizeof(ac_event_sink), w, sink_emit};
    w->video = (ac_video_sink){sizeof(ac_video_sink), w, video_configure, video_submit, video_flush,
                               video_stop_and_clear, video_stats, NULL};
    w->mdns = (ac_mdns_port){sizeof(ac_mdns_port), w, mdns_register, mdns_unregister};
    w->policy = (ac_policy){sizeof(ac_policy), w, policy_admit};
    w->backend = (ac_backend){w, backend_start, backend_stop, backend_set_pin, backend_disconnect,
                              backend_republish};
    w->ports = (ac_ports){sizeof(ac_ports), &w->sink, &w->mdns, &w->video, NULL, NULL, NULL, NULL};

    make_temp_dir(w->dir, sizeof(w->dir));
    snprintf(w->store_path, sizeof(w->store_path), "%s/paired.txt", w->dir);
    snprintf(w->keyfile_path, sizeof(w->keyfile_path), "%s/key.pem", w->dir);
    ac_config c;
    memset(&c, 0, sizeof(c));
    c.version = AC_CONFIG_VERSION;
    c.name = "Living room";
    c.device_id = "02:11:22:33:44:55";
    c.access_mode = AC_ACCESS_PIN;
    c.keyfile_path = w->keyfile_path;
    c.store_path = w->store_path;
    c.max_w = 1920;
    c.max_h = 1080;
    c.max_fps = 60;
    c.h265 = true;
    c.reset_timeout_s = 15;
    c.pair_expiry_days = 30;
    c.av_offset_ms = 0;
    c.takeover = false;
    uint16_t ports[AC_PORT_COUNT] = {7100, 7000, 7001, 7011, 6001, 6000};
    memcpy(c.ports, ports, sizeof(ports));
    c.log_level = AC_LOG_INFO;
    w->config = c;
}

ac_engine *world_engine(world *w, bool with_policy) {
    w->ports.policy = with_policy ? &w->policy : NULL;
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.backend = &w->backend;
    o.clock = &w->clock;
    o.rng = &w->rng;
    o.ns_clock = &w->ns_clock;
    o.no_ticker = true;
    o.ask_timeout_ms = 200;
    ac_engine *e = ac_create_ex(&w->config, &w->ports, &o);
    CHECK(e != NULL);
    ac_raop_fill_callbacks(&w->cb, e);
    return e;
}

void world_done(world *w, ac_engine *e) {
    ac_destroy(e);
    remove_tree(w->dir);
}

void world_connect(world *w) {
    w->open_connections++;
    w->cb.conn_init(w->cb.cls);
}

void world_disconnect(world *w) {
    CHECK(w->open_connections > 0);
    w->open_connections--;
    w->cb.conn_destroy(w->cb.cls);
}

int32_t world_session(world *w, ac_engine *e) {
    const ac_event *ev = world_last(w, e, AC_EV_CLIENT_CONNECTED);
    return ev ? ev->session : AC_SESSION_NONE;
}

void world_frame(world *w) {
    static unsigned char au[] = {0, 0, 0, 1, 0x65, 0x88, 0x84, 0x00};
    video_decode_struct d;
    memset(&d, 0, sizeof(d));
    d.data = au;
    d.data_len = (int) sizeof(au);
    d.nal_count = 1;
    d.ntp_time_local = 5000000000ull;
    d.ntp_time_remote = 7000000000ull;
    w->cb.video_process(w->cb.cls, NULL, &d);
}

static bool world_is_paired(ac_engine *e, const char *device_id, const char *pubkey_b64) {
    ac_paired_device all[16];
    size_t n = 0;
    if (ac_store_list(e, all, 16, &n) != AC_OK) {
        return false;
    }
    for (size_t i = 0; i < n && i < 16; i++) {
        if (strcmp(all[i].device_id, device_id) == 0 && strcmp(all[i].pubkey_b64, pubkey_b64) == 0) {
            return true;
        }
    }
    return false;
}

void world_pin_setup(world *w, const char *device_id, const char *pubkey_b64, const char *name) {
    bool admit = true; /* the connection proved the key it paired with the PIN (pair-verify) */
    w->cb.report_client_request(w->cb.cls, (char *) device_id, "iPhone15,2", (char *) name, pubkey_b64, &admit);
    CHECK(admit);
    w->cb.register_client(w->cb.cls, device_id, pubkey_b64, name);
}

void world_seed_paired(world *w, ac_engine *e, const char *device_id, const char *pubkey_b64, const char *name) {
    if (w->config.access_mode == AC_ACCESS_PIN && world_is_paired(e, device_id, pubkey_b64)) {
        return; /* already paired with that key */
    }
    if (w->config.access_mode != AC_ACCESS_PIN) {
        w->cb.register_client(w->cb.cls, device_id, pubkey_b64, name);
        return;
    }
    ac_engine_flush_events(e);
    pthread_mutex_lock(&w->mu);
    int before = w->event_count;
    pthread_mutex_unlock(&w->mu);
    world_connect(w);
    w->cb.display_pin(w->cb.cls, "0000");
    world_pin_setup(w, device_id, pubkey_b64, name);
    world_disconnect(w);
    ac_engine_flush_events(e);
    pthread_mutex_lock(&w->mu);
    w->event_count = before; /* the seed's own events are dropped, the test's earlier ones kept */
    pthread_mutex_unlock(&w->mu);
}

void world_stream(world *w, ac_engine *e) {
    if (w->config.access_mode == AC_ACCESS_PIN && !world_is_paired(e, "AA:BB:CC:DD:EE:01", "a2V5")) {
        world_seed_paired(w, e, "AA:BB:CC:DD:EE:01", "a2V5", "Phone");
    }
    world_connect(w);
    bool admit = true; /* the connection proved a paired key (pair-verify) */
    w->cb.report_client_request(w->cb.cls, "AA:BB:CC:DD:EE:01", "iPhone15,2", "Phone", "a2V5", &admit);
    CHECK(admit);
    float ws = 1920, hs = 1080, wv = 1920, hv = 1080;
    w->cb.video_report_size(w->cb.cls, &ws, &hs, &wv, &hv);
    CHECK_INT(w->cb.video_set_codec(w->cb.cls, VIDEO_CODEC_H264), 0);
    world_frame(w);
}
