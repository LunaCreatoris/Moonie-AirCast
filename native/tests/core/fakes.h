/*
 * Moonie AirCast native core tests: fakes for every port and for the protocol backend, a virtual clock and a
 * seeded random generator. One `world` holds them all and builds an engine on top.
 */
#ifndef AIRCAST_TESTS_FAKES_H
#define AIRCAST_TESTS_FAKES_H

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "ac_internal.h"
#include "ac_raop_adapter.h"
#include "aircast/aircast.h"

#define MAX_RECORDED 1024

typedef struct fake_clock {
    pthread_mutex_t mu;
    int64_t mono_ms;
    int64_t wall_s;
} fake_clock;

typedef struct fake_rng {
    uint64_t state;
} fake_rng;

typedef struct world {
    fake_clock clock_state;
    fake_rng rng_state;
    ac_clock clock;
    ac_rng rng;
    ac_ns_clock ns_clock; /* the same virtual time in ns, for the media clock (realtime = monotonic + a constant) */

    /* Event sink: records every event; may be held to fill the queue. */
    pthread_mutex_t mu;
    pthread_cond_t cv;
    ac_event events[MAX_RECORDED];
    int event_count;
    bool hold_sink;   /* emit blocks while true */
    bool sink_waiting; /* emit is blocked on hold_sink */

    /* Video sink. */
    int configure_calls;
    int configure_rc;
    int32_t last_codec;
    uint32_t last_w, last_h;
    int submit_calls;
    int64_t last_pts;
    size_t last_len;
    int flush_calls;
    int clear_calls;
    int32_t clear_reasons[64];

    /* mDNS port. */
    int mdns_register_calls;
    int mdns_register_rc;
    uint32_t mdns_last_token;
    char mdns_last_regtype[64];
    uint16_t mdns_last_port;
    int mdns_unregister_calls;

    /* Backend. */
    int start_calls;
    int start_rc;
    int stop_calls;
    int disconnect_calls;
    int republish_calls;
    char republish_name[AC_NAME_MAX];
    int set_pin_calls;
    int32_t pin_code; /* the code the lib holds (set_pin), -1 none (from start, or AC_BACKEND_NO_PIN) */
    int32_t start_pin_code; /* ac_backend_params.pin_code: -1 when not in PIN mode */
    ac_config start_config; /* its strings point to the copies below: the engine's are valid during start only */
    char start_name[AC_NAME_MAX];
    char start_device_id[AC_DEVICE_ID_MAX];
    char start_keyfile[512];
    ac_engine *engine;
    bool stop_closes_connections; /* like UxPlay: stop calls conn_destroy for each open connection */
    int open_connections;

    /* Policy. */
    int admit_calls;
    uint32_t admit_request_id;
    uint32_t admit_timeout_ms;
    bool policy_answer; /* what the synchronous policy hook returns */

    ac_event_sink sink;
    ac_video_sink video;
    ac_mdns_port mdns;
    ac_policy policy;
    ac_backend backend;
    ac_ports ports;
    ac_config config;
    char store_path[512];
    char keyfile_path[512];
    char dir[256];
    raop_callbacks_t cb;
} world;

/* Sets up the fakes, a temporary folder for the store and a default PIN config (does not create an engine). */
void world_init(world *w);
/* Creates the engine (no ticker thread, virtual clock), fills w->cb. with_policy: give the policy port. */
ac_engine *world_engine(world *w, bool with_policy);
/* Destroys the engine (if any) and removes the temporary folder. */
void world_done(world *w, ac_engine *e);

void world_advance_ms(world *w, int64_t ms);
void world_set_wall(world *w, int64_t s);

/* Waits until every event was delivered, then counts or finds them. */
int world_count(world *w, ac_engine *e, uint16_t type);
const ac_event *world_last(world *w, ac_engine *e, uint16_t type);
void world_clear_events(world *w, ac_engine *e);

/* Holds or releases the event sink. */
void world_hold_sink(world *w, bool hold);
/* Waits until the dispatcher is blocked inside a held sink. */
void world_wait_sink_blocked(world *w);

/* Shortcuts through the UxPlay callbacks. */
void world_connect(world *w); /* conn_init */
void world_disconnect(world *w); /* conn_destroy */
/*
 * The lib's SETUP on a connection that paired pubkey_b64 with the PIN (the code on screen was proved): the request
 * (checked admitted), then register_client, in that order, like the lib.
 */
void world_pin_setup(world *w, const char *device_id, const char *pubkey_b64, const char *name);
/*
 * A device paired earlier: stores device_id with pubkey_b64. Outside PIN mode through register_client alone; in PIN
 * mode through a whole PIN pairing on its own connection (conn_init, a code shown, world_pin_setup, conn_destroy).
 * The seed's own events are dropped (the test's earlier ones are kept); its other traces stay: the code was used
 * (a new one drawn, set_pin called), one session number was taken.
 */
void world_seed_paired(world *w, ac_engine *e, const char *device_id, const char *pubkey_b64, const char *name);
/*
 * In PIN mode, world_seed_paired of AA:BB:CC:DD:EE:01 with key a2V5 when not paired yet (it takes a session
 * number: see world_session). Then conn_init, an admitted SETUP proving that key, and a configured H.264 1920x1080
 * stream with one frame.
 */
void world_stream(world *w, ac_engine *e);
void world_frame(world *w);
/* The session of the last client admitted (AC_EV_CLIENT_CONNECTED), AC_SESSION_NONE when none. */
int32_t world_session(world *w, ac_engine *e);

/* Makes a unique temporary folder; returns its path in out. */
void make_temp_dir(char *out, size_t cap);
void remove_tree(const char *path);

#endif /* AIRCAST_TESTS_FAKES_H */
