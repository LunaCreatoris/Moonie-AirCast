/* Every UxPlay callback mapping (raop_callbacks_t -> engine -> ports and events), with a fake backend. */
#include "ac_pin.h"
#include "check.h"
#include "fakes.h"
#include "logger.h"

static world g_w;
static ac_engine *g_e;

static void setup(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, true);
    CHECK_INT(ac_start(g_e), AC_OK);
}

static void teardown(void) {
    world_done(&g_w, g_e);
}

static void every_callback_is_filled(void) {
    setup();
    raop_callbacks_t *c = &g_w.cb;
    CHECK(c->cls == g_e);
    void *all[] = {
        (void *) c->audio_process, (void *) c->video_process, (void *) c->video_pause, (void *) c->video_resume,
        (void *) c->conn_feedback, (void *) c->conn_reset, (void *) c->video_reset, (void *) c->conn_init,
        (void *) c->conn_destroy, (void *) c->audio_flush, (void *) c->video_flush,
        (void *) c->audio_set_client_volume, (void *) c->audio_set_volume, (void *) c->audio_set_metadata,
        (void *) c->audio_set_coverart, (void *) c->audio_stop_coverart_rendering,
        (void *) c->audio_set_progress, (void *) c->audio_get_format,
        (void *) c->video_report_size, (void *) c->mirror_video_running, (void *) c->report_client_request,
        (void *) c->display_pin, (void *) c->pin_entry_failed, (void *) c->register_client, (void *) c->check_register, (void *) c->passwd,
        (void *) c->video_set_codec,
    };
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        CHECK(all[i] != NULL);
    }
    /* No video a client sends is taken (lib/ ignores those requests), and no remote control. */
    void *unused[] = {
        (void *) c->on_video_play, (void *) c->on_video_scrub, (void *) c->on_video_rate, (void *) c->on_video_stop,
        (void *) c->on_video_acquire_playback_info, (void *) c->on_video_playlist_remove,
        (void *) c->audio_remote_control_id, (void *) c->export_dacp,
    };
    for (size_t i = 0; i < sizeof(unused) / sizeof(unused[0]); i++) {
        CHECK(unused[i] == NULL);
    }
    teardown();
}

/*
 * Each UxPlay reset type is mapped one by one: the mirror ending clears it, whatever the reason,
 * the types of the videos a client sends do nothing (none is taken), and an unknown one clears the mirror.
 */
static void reset_types_map_one_by_one(void) {
    CHECK_INT(ac_raop_reset_kind(RESET_TYPE_NOHOLD), AC_RESET_NOHOLD);
    CHECK_INT(ac_raop_reset_kind(RESET_TYPE_RTP_SHUTDOWN), AC_RESET_RTP_SHUTDOWN);
    CHECK_INT(ac_raop_reset_kind(RESET_TYPE_RTP_TO_HLS_TEARDOWN), AC_RESET_RTP_SHUTDOWN);
    CHECK_INT(ac_raop_reset_kind(RESET_TYPE_HLS_SHUTDOWN), AC_RESET_NONE);
    CHECK_INT(ac_raop_reset_kind(RESET_TYPE_HLS_EOS), AC_RESET_NONE);
    CHECK_INT(ac_raop_reset_kind(RESET_TYPE_ON_VIDEO_PLAY), AC_RESET_NONE);
    CHECK_INT(ac_raop_reset_kind((reset_type_t) 99), AC_RESET_RTP_SHUTDOWN);
}

static void log_levels_map_from_uxplay(void) {
    CHECK_INT(ac_raop_log_level(LOGGER_EMERG), AC_LOG_ERROR);
    CHECK_INT(ac_raop_log_level(LOGGER_CRIT), AC_LOG_ERROR);
    CHECK_INT(ac_raop_log_level(LOGGER_ERR), AC_LOG_ERROR);
    CHECK_INT(ac_raop_log_level(LOGGER_WARNING), AC_LOG_WARN);
    CHECK_INT(ac_raop_log_level(LOGGER_NOTICE), AC_LOG_INFO);
    CHECK_INT(ac_raop_log_level(LOGGER_INFO), AC_LOG_INFO);
    CHECK_INT(ac_raop_log_level(LOGGER_DEBUG), AC_LOG_DEBUG);
    CHECK_INT(ac_raop_log_level(LOGGER_DEBUG_DATA), AC_LOG_DEBUG);
}

static int g_log_count;
static int32_t g_log_level;
static char g_log_text[128];

static void record_log(int32_t level, const char *message) {
    g_log_count++;
    g_log_level = level;
    ac_text_copy(g_log_text, sizeof(g_log_text), message);
}

static void backend_log_reaches_the_handler(void) {
    setup();
    g_log_count = 0;
    ac_core_log(g_e, AC_LOG_INFO, "dropped: no handler yet");
    CHECK_INT(g_log_count, 0);
    ac_core_set_log_handler(record_log);
    ac_core_log(g_e, AC_LOG_DEBUG, "httpd request received");
    CHECK_INT(g_log_count, 1);
    CHECK_INT(g_log_level, AC_LOG_DEBUG);
    CHECK_STR(g_log_text, "httpd request received");
    ac_core_log(g_e, AC_LOG_INFO, NULL); /* a NULL line is skipped, never passed on */
    CHECK_INT(g_log_count, 1);
    ac_core_set_log_handler(NULL);
    ac_core_log(g_e, AC_LOG_ERROR, "dropped again");
    CHECK_INT(g_log_count, 1);
    teardown();
}

static void start_gives_pin_and_reports_port(void) {
    setup();
    CHECK_INT(g_w.start_calls, 1);
    CHECK(g_w.start_pin_code >= 0 && g_w.start_pin_code <= 9999);
    CHECK_STR(g_w.start_config.name, "Living room");
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_STARTED);
    CHECK(ev);
    CHECK_INT(ev->i0, 7000);
    CHECK_INT(ev->version, AC_EVENT_VERSION);
    CHECK_INT(ev->session, AC_SESSION_NONE);
    teardown();
}

static void video_set_codec_configures_the_sink(void) {
    setup();
    float ws = 1170, hs = 2532, wv = 886, hv = 1920;
    g_w.cb.video_report_size(g_w.cb.cls, &ws, &hs, &wv, &hv);
    CHECK_INT(g_w.configure_calls, 0); /* no codec yet */
    CHECK_INT(g_w.cb.video_set_codec(g_w.cb.cls, VIDEO_CODEC_H265), 0);
    CHECK_INT(g_w.configure_calls, 1);
    CHECK_INT(g_w.last_codec, AC_CODEC_H265);
    CHECK_INT(g_w.last_w, 886);
    CHECK_INT(g_w.last_h, 1920);
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_VIDEO_CONFIGURED);
    CHECK(ev);
    CHECK_INT(ev->i0, AC_CODEC_H265);
    CHECK_INT(ev->i1, (886 << 16) | 1920);

    /* rotation: a new size reconfigures */
    float w2 = 1920, h2 = 886;
    g_w.cb.video_report_size(g_w.cb.cls, &ws, &hs, &w2, &h2);
    CHECK_INT(g_w.configure_calls, 2);
    CHECK_INT(g_w.last_w, 1920);
    /* same size again: nothing */
    g_w.cb.video_report_size(g_w.cb.cls, &ws, &hs, &w2, &h2);
    CHECK_INT(g_w.configure_calls, 2);
    /* zero stream size: the source size is used */
    float z = 0;
    g_w.cb.video_report_size(g_w.cb.cls, &ws, &hs, &z, &z);
    CHECK_INT(g_w.last_w, 1170);
    CHECK_INT(g_w.last_h, 2532);
    teardown();
}

static void video_set_codec_failures_return_minus_one(void) {
    setup();
    CHECK_INT(g_w.cb.video_set_codec(g_w.cb.cls, VIDEO_CODEC_UNKNOWN), -1);
    CHECK_INT(g_w.configure_calls, 0);
    g_w.configure_rc = AC_ERR_UNSUPPORTED;
    CHECK_INT(g_w.cb.video_set_codec(g_w.cb.cls, VIDEO_CODEC_H264), -1);
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_ERROR);
    CHECK(ev);
    CHECK_INT(ev->i0, AC_ERR_UNSUPPORTED);
    /* a sink that never configured owes no clear */
    g_w.cb.mirror_video_running(g_w.cb.cls, false);
    CHECK_INT(g_w.clear_calls, 0);
    teardown();
}

static void video_process_submits_and_starts_once(void) {
    setup();
    world_frame(&g_w); /* before any codec: dropped */
    CHECK_INT(g_w.submit_calls, 0);
    CHECK_INT(g_w.cb.video_set_codec(g_w.cb.cls, VIDEO_CODEC_H264), 0);
    world_frame(&g_w);
    world_frame(&g_w);
    CHECK_INT(g_w.submit_calls, 2);
    CHECK_INT(g_w.last_len, 8);
    CHECK_INT(g_w.last_pts, 5000000000ll); /* ntp_time_local */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_VIDEO_STARTED), 1);

    unsigned char au[] = {0, 0, 0, 1, 0x41};
    video_decode_struct d;
    memset(&d, 0, sizeof(d));
    d.data = au;
    d.data_len = 5;
    d.ntp_time_remote = 123;
    g_w.cb.video_process(g_w.cb.cls, NULL, &d);
    CHECK_INT(g_w.last_pts, 123); /* no local time: the remote one */
    d.data_len = 0;
    g_w.cb.video_process(g_w.cb.cls, NULL, &d);
    g_w.cb.video_process(g_w.cb.cls, NULL, NULL);
    CHECK_INT(g_w.submit_calls, 3);
    teardown();
}

static void video_flush_pause_resume(void) {
    setup();
    g_w.cb.video_flush(g_w.cb.cls);
    CHECK_INT(g_w.flush_calls, 0); /* nothing configured */
    CHECK_INT(g_w.cb.video_set_codec(g_w.cb.cls, VIDEO_CODEC_H264), 0);
    g_w.cb.video_flush(g_w.cb.cls);
    CHECK_INT(g_w.flush_calls, 1);
    g_w.cb.video_pause(g_w.cb.cls);
    world_advance_ms(&g_w, 60000);
    ac_engine_tick(g_e);
    CHECK_INT(g_w.clear_calls, 0); /* paused: the watchdog waits */
    g_w.cb.video_resume(g_w.cb.cls);
    world_advance_ms(&g_w, 14999);
    ac_engine_tick(g_e);
    CHECK_INT(g_w.clear_calls, 0);
    world_advance_ms(&g_w, 1);
    ac_engine_tick(g_e);
    CHECK_INT(g_w.clear_calls, 1);
    teardown();
}

/*
 * UxPlay's conn_destroy (lib/raop.c) calls conn_destroy, then video_flush, for EVERY connection: also another
 * device probing GET /info, or a Mac's short pair-pin-start connection, while a mirror runs. The client sends one
 * IDR per stream, so that close must not end the stream: only P slices follow and every one reaches the sink. The
 * flush goes to the sink, whose flush only resets the render timeline. The real end still stops and clears.
 */
static void second_connection_close_keeps_the_mirror(void) {
    setup();
    world_stream(&g_w, g_e); /* the mirror: its connection, H.264, one IDR */
    CHECK_INT(g_w.submit_calls, 1);

    world_connect(&g_w);                /* a second client connects ... */
    world_disconnect(&g_w);             /* ... and closes: raop.c conn_destroy */
    g_w.cb.video_flush(g_w.cb.cls);     /* then its video_flush */
    unsigned char p_slice[] = {0, 0, 0, 1, 0x41, 0x9a, 0x02, 0x03};
    video_decode_struct d;
    memset(&d, 0, sizeof(d));
    d.data = p_slice;
    d.data_len = (int) sizeof(p_slice);
    for (int k = 1; k <= 3; k++) {
        d.ntp_time_local = 5000000000ull + (uint64_t) k * 16666667ull;
        g_w.cb.video_process(g_w.cb.cls, NULL, &d);
        CHECK_INT(g_w.submit_calls, 1 + k);
        CHECK_INT(g_w.last_len, sizeof(p_slice));
    }
    CHECK_INT(g_w.flush_calls, 1);
    CHECK_INT(g_w.clear_calls, 0);
    CHECK_INT(g_w.configure_calls, 1); /* no restart either */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_VIDEO_STOPPED), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CONN_CLOSED), 0);

    /* The mirror's own end still stops and clears, once. */
    g_w.cb.mirror_video_running(g_w.cb.cls, false);
    CHECK_INT(g_w.clear_calls, 1);
    CHECK_INT(g_w.clear_reasons[0], AC_STOP_MIRROR_STOPPED);
    world_disconnect(&g_w);
    g_w.cb.video_flush(g_w.cb.cls);
    CHECK_INT(g_w.clear_calls, 1);
    CHECK_INT(g_w.flush_calls, 1); /* nothing left to flush */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_VIDEO_STOPPED), 1);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CONN_CLOSED), 1);
    teardown();
}

/*
 * *admit is read first: lib/ (native/patches 0007) sets it when the connection proved a paired key. In PIN mode a
 * client that did not is refused and opens no session.
 */
static void report_client_request_admits_and_opens_a_session(void) {
    setup();
    world_connect(&g_w);
    bool admit = false; /* no pair-verify on this connection */
    g_w.cb.report_client_request(g_w.cb.cls, "AA:BB:CC:DD:EE:01", "iPhone15,2", "Ann's phone", NULL, &admit);
    CHECK(!admit);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);
    g_w.cb.display_pin(g_w.cb.cls, "0000"); /* the code the client then proved */
    admit = true; /* proved a paired key: the one a PIN pairing on this connection just delivered */
    g_w.cb.report_client_request(g_w.cb.cls, "AA:BB:CC:DD:EE:01", "iPhone15,2", "Ann's phone", "a2V5", &admit);
    CHECK(admit);
    g_w.cb.register_client(g_w.cb.cls, "AA:BB:CC:DD:EE:01", "a2V5", "Ann's phone"); /* the lib, after SETUP */
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_CLIENT_CONNECTED);
    CHECK(ev);
    CHECK_STR(ev->s0, "Ann's phone");
    CHECK_STR(ev->s1, "iPhone15,2");
    CHECK_INT(ev->session, 1);
    /* missing fields from the client's plist are empty, not a crash (another client, its own new pairing) */
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    g_w.cb.report_client_request(g_w.cb.cls, NULL, NULL, NULL, "b3Ro", &admit);
    CHECK(admit);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CONN_CLOSED), 1); /* session 1 taken over by session 2 */
    CHECK_INT(world_last(&g_w, g_e, AC_EV_CLIENT_CONNECTED)->session, 2);
    teardown();
}

/*
 * A wrong code and the brake are told apart on the wire: CLIENT_REJECTED(WRONG_PIN) carries i1 = 0 for a wrong
 * code that leaves pairing open (the next pair-pin-start shows a new code) and i1 = 1 once pairing is braked, so
 * the app shows its brake card only for the brake. A request while braked is refused as braked too.
 */
static void wrong_code_and_brake_differ_on_the_wire(void) {
    setup();
    world_connect(&g_w);
    for (int i = 1; i < (int) AC_PIN_BRAKE_AFTER; i++) {
        g_w.cb.display_pin(g_w.cb.cls, "0000");
        g_w.cb.pin_entry_failed(g_w.cb.cls);
        const ac_event *ev = world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED);
        CHECK(ev);
        CHECK_INT(ev->i0, AC_REJECT_WRONG_PIN);
        CHECK_INT(ev->i1, 0); /* wrong, not braked */
    }
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    g_w.cb.pin_entry_failed(g_w.cb.cls); /* the last wrong code brakes */
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED);
    CHECK_INT(ev->i0, AC_REJECT_WRONG_PIN);
    CHECK_INT(ev->i1, 1);
    g_w.cb.display_pin(g_w.cb.cls, "0000"); /* asked again while braked */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_REJECTED), (int) AC_PIN_BRAKE_AFTER + 1);
    ev = world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED);
    CHECK_INT(ev->i0, AC_REJECT_WRONG_PIN);
    CHECK_INT(ev->i1, 1);
    teardown();
}

static void display_pin_sets_the_lib_code_and_shows_it(void) {
    setup();
    world_connect(&g_w);
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_PIN_SHOWN);
    CHECK(ev);
    CHECK_INT(ev->i0, g_w.pin_code); /* the code shown is the code the lib requires */
    CHECK(ev->i0 >= 0 && ev->i0 <= 9999);
    CHECK_INT(ev->i1, 0);
    int32_t first = ev->i0;
    g_w.cb.display_pin(g_w.cb.cls, "0000"); /* asked again: wrong code */
    ev = world_last(&g_w, g_e, AC_EV_PIN_SHOWN);
    CHECK(ev->i0 != first);
    CHECK_INT(ev->i0, g_w.pin_code);
    CHECK_INT(ev->i1, 1);
    teardown();
}

/*
 * A wrong code typed (lib/ checked the proof and refused it): the code goes off the screen and out of the lib, the
 * client is told it was wrong, and the next pair-pin-start shows a new code without counting the same entry twice.
 * Three wrong codes brake pairing: no code, in the lib or on screen, even for a new pair-pin-start.
 */
static void pin_entry_failed_counts_a_wrong_code(void) {
    setup();
    world_connect(&g_w);
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    int32_t first = world_last(&g_w, g_e, AC_EV_PIN_SHOWN)->i0;
    CHECK_INT(g_w.pin_code, first);
    g_w.cb.pin_entry_failed(g_w.cb.cls);
    CHECK_INT(g_w.pin_code, -1);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 1);
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED);
    CHECK(ev);
    CHECK_INT(ev->i0, AC_REJECT_WRONG_PIN);
    g_w.cb.display_pin(g_w.cb.cls, "0000"); /* the client asks again */
    ev = world_last(&g_w, g_e, AC_EV_PIN_SHOWN);
    CHECK(ev->i0 != first);
    CHECK_INT(ev->i1, 1); /* one wrong entry so far, not two */
    CHECK_INT(g_w.pin_code, ev->i0);
    g_w.cb.pin_entry_failed(g_w.cb.cls);
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    g_w.cb.pin_entry_failed(g_w.cb.cls); /* third wrong code: braked */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_REJECTED), 3);
    CHECK_INT(g_w.pin_code, -1);
    g_w.cb.display_pin(g_w.cb.cls, "0000"); /* braked: nothing shown, nothing to enter */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_SHOWN), 3);
    CHECK_INT(g_w.pin_code, -1);
    teardown();
}

/*
 * The sequence a Mac sends (seen on the box): GET /info and POST /pair-pin-start on one connection, which it
 * closes at once, then it shows its password prompt; the typed code arrives later on a new connection. Closing the
 * pair-pin-start connection must leave the code on screen and keep the code the lib requires.
 */
static void pin_stays_when_the_pin_start_connection_closes(void) {
    setup();
    world_connect(&g_w);
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_PIN_SHOWN);
    CHECK(ev);
    int32_t shown = ev->i0;
    world_disconnect(&g_w); /* the last connection closes while the user reads the code */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 0);
    CHECK_INT(g_w.pin_code, shown);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_SHOWN), 1);
    world_connect(&g_w); /* the code typed, on a new connection */
    world_pin_setup(&g_w, "AA:BB:CC:DD:EE:01", "cGstb25l", "Ann's Mac");
    CHECK(world_last(&g_w, g_e, AC_EV_CLIENT_PAIRED));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 1);
    teardown();
}

static void register_client_stores_pairs_and_clears_pin(void) {
    setup();
    world_connect(&g_w);
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    int32_t shown = world_last(&g_w, g_e, AC_EV_PIN_SHOWN)->i0;
    world_pin_setup(&g_w, "AA:BB:CC:DD:EE:01", "cGstb25l", "Ann's phone");
    CHECK_INT(world_count(&g_w, g_e, AC_EV_PIN_CLEARED), 1);
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_CLIENT_PAIRED);
    CHECK(ev);
    CHECK_STR(ev->s0, "Ann's phone");
    CHECK_STR(ev->s1, "AA:BB:CC:DD:EE:01");
    CHECK(g_w.pin_code != shown); /* the used code is not kept */
    ac_paired_device out[2];
    size_t n = 0;
    CHECK_INT(ac_store_list(g_e, out, 2, &n), AC_OK);
    CHECK_INT(n, 1);
    CHECK_STR(out[0].pubkey_b64, "cGstb25l");
    CHECK_INT(out[0].paired_at, 1800000000);
    CHECK_INT(out[0].expires_at, 1800000000 + 30 * 86400);
    CHECK(!out[0].blocked);
    /* incomplete data from the lib is ignored */
    g_w.cb.register_client(g_w.cb.cls, NULL, "key", "x");
    g_w.cb.register_client(g_w.cb.cls, "id", NULL, "x");
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 1);
    teardown();
}

/*
 * PIN mode: register_client stores only the pairing whose SETUP the engine admitted with the code, once. A call
 * with no such SETUP, with another key or device id, or a second time, stores nothing.
 */
static void register_client_needs_the_admitted_pin_setup(void) {
    setup();
    world_connect(&g_w);
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    g_w.cb.register_client(g_w.cb.cls, "AA:BB:CC:DD:EE:01", "cGstb25l", "Ann's phone"); /* no SETUP */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 0);
    bool admit = true;
    g_w.cb.report_client_request(g_w.cb.cls, "AA:BB:CC:DD:EE:01", "iPhone15,2", "Ann's phone", "cGstb25l", &admit);
    CHECK(admit);
    g_w.cb.register_client(g_w.cb.cls, "AA:BB:CC:DD:EE:01", "b3RoZXI", "Ann's phone");    /* another key */
    g_w.cb.register_client(g_w.cb.cls, "AA:BB:CC:DD:EE:02", "cGstb25l", "Ann's phone");   /* another id */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 0);
    g_w.cb.register_client(g_w.cb.cls, "AA:BB:CC:DD:EE:01", "cGstb25l", "Ann's phone");
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 1);
    ac_store_remove(g_e, "AA:BB:CC:DD:EE:01");
    g_w.cb.register_client(g_w.cb.cls, "AA:BB:CC:DD:EE:01", "cGstb25l", "Ann's phone"); /* used once */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 1);
    size_t n = 9;
    CHECK_INT(ac_store_list(g_e, NULL, 0, &n), AC_OK);
    CHECK_INT(n, 0);
    teardown();
}

/* PIN mode: a SETUP whose code was cancelled, or expired past the grace, is refused cleanly at SETUP. */
static bool fresh_setup(const char *key) {
    bool admit = true; /* the lib: this connection paired key with the PIN */
    g_w.cb.report_client_request(g_w.cb.cls, "AA:BB:CC:DD:EE:01", "iPhone15,2", "Ann's phone", key, &admit);
    if (admit) {
        g_w.cb.register_client(g_w.cb.cls, "AA:BB:CC:DD:EE:01", key, "Ann's phone");
    }
    return admit;
}

static void setup_after_a_cancel_or_an_expiry_is_refused(void) {
    setup();
    world_connect(&g_w);
    g_w.cb.display_pin(g_w.cb.cls, "0000");
    CHECK_INT(ac_pin_cancel(g_e), AC_OK);
    CHECK(!fresh_setup("cGstb25l"));
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED);
    CHECK(ev);
    CHECK_INT(ev->i0, AC_REJECT_DENIED);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);

    g_w.cb.display_pin(g_w.cb.cls, "0000");
    world_advance_ms(&g_w, AC_PIN_LIFETIME_MS);
    ac_engine_tick(g_e);
    world_advance_ms(&g_w, AC_PIN_PROOF_GRACE_MS);
    CHECK(!fresh_setup("dHdv"));
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 0);

    g_w.cb.display_pin(g_w.cb.cls, "0000");
    world_advance_ms(&g_w, AC_PIN_LIFETIME_MS);
    ac_engine_tick(g_e);
    world_advance_ms(&g_w, AC_PIN_PROOF_GRACE_MS - 1);
    CHECK(fresh_setup("dGhyZWU")); /* typed just before the end, SETUP within the grace */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_CONNECTED), 1);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CLIENT_PAIRED), 1);
    size_t n = 9;
    CHECK_INT(ac_store_list(g_e, NULL, 0, &n), AC_OK);
    CHECK_INT(n, 1);
    teardown();
}

static void pairing_forever_when_expiry_is_zero(void) {
    world_init(&g_w);
    g_w.config.pair_expiry_days = 0;
    g_e = world_engine(&g_w, true);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "x");
    ac_paired_device out[1];
    size_t n = 0;
    CHECK_INT(ac_store_list(g_e, out, 1, &n), AC_OK);
    CHECK_INT(out[0].expires_at, 0);
    teardown();
}

/* A paired client comes back: pair-verify names its key (check_register), then SETUP with the key proved. */
static bool use(const char *pubkey_b64) {
    if (!g_w.cb.check_register(g_w.cb.cls, pubkey_b64)) {
        return false;
    }
    bool admit = true;
    g_w.cb.report_client_request(g_w.cb.cls, "AA:BB:CC:DD:EE:01", "iPhone15,2", "Ann's phone", pubkey_b64, &admit);
    return admit;
}

static int64_t stored_expiry(int64_t *paired_at) {
    ac_paired_device out[1];
    size_t n = 0;
    CHECK_INT(ac_store_list(g_e, out, 1, &n), AC_OK);
    CHECK_INT(n, 1);
    if (paired_at) {
        *paired_at = out[0].paired_at;
    }
    return out[0].expires_at;
}

/* A pairing expires after pair_expiry_days without use, not pair_expiry_days after pairing. */
static void pairing_expires_from_the_last_use(void) {
    setup();
    const int64_t t0 = 1800000000;
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "Ann's phone");
    world_set_wall(&g_w, t0 + 20 * 86400); /* used at day 20 */
    CHECK(use("a2V5"));
    int64_t paired_at = 0;
    CHECK_INT(stored_expiry(&paired_at), t0 + 50 * 86400);
    CHECK_INT(paired_at, t0); /* the pairing time does not move */
    world_set_wall(&g_w, t0 + 45 * 86400); /* past 30 days from pairing, 25 from the last use */
    CHECK(use("a2V5"));
    CHECK_INT(stored_expiry(NULL), t0 + 75 * 86400);
    world_set_wall(&g_w, t0 + 75 * 86400); /* 30 days without use: the PIN is needed again */
    CHECK(!use("a2V5"));
    CHECK_INT(world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED)->i0, AC_REJECT_EXPIRED);
    CHECK_INT(stored_expiry(NULL), t0 + 75 * 86400); /* a refused use does not extend it */
    teardown();
}

/* Unused for longer than pair_expiry_days after the last use: expired. */
static void pairing_unused_too_long_expires(void) {
    setup();
    const int64_t t0 = 1800000000;
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "Ann's phone");
    world_set_wall(&g_w, t0 + 20 * 86400);
    CHECK(use("a2V5"));
    CHECK(stored_expiry(NULL) > t0 + 45 * 86400); /* still valid at day 45 without another use */
    world_set_wall(&g_w, t0 + 51 * 86400); /* 31 days after the last use */
    CHECK(!use("a2V5"));
    CHECK_INT(world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED)->i0, AC_REJECT_EXPIRED);
    teardown();
}

/* A blocked device is refused and its expiry is left alone. */
static void blocked_use_does_not_extend(void) {
    setup();
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "Ann's phone");
    CHECK_INT(ac_store_set_blocked(g_e, "AA:BB:CC:DD:EE:01", true), AC_OK);
    world_set_wall(&g_w, 1800000000 + 10 * 86400);
    CHECK(!use("a2V5"));
    CHECK_INT(stored_expiry(NULL), 1800000000 + 30 * 86400);
    teardown();
}

/* Forever (0): a use keeps the pairing without an expiry. */
static void forever_pairing_stays_forever_after_use(void) {
    world_init(&g_w);
    g_w.config.pair_expiry_days = 0;
    g_e = world_engine(&g_w, true);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "x");
    world_set_wall(&g_w, 1800000000 + 400 * 86400);
    CHECK(use("a2V5"));
    CHECK_INT(stored_expiry(NULL), 0);
    teardown();
}

static void check_register_known_unknown_blocked_expired(void) {
    setup();
    CHECK(!g_w.cb.check_register(g_w.cb.cls, "bm9ib2R5")); /* unknown key */
    CHECK(!g_w.cb.check_register(g_w.cb.cls, NULL));
    world_seed_paired(&g_w, g_e, "AA:BB:CC:DD:EE:01", "a2V5", "Ann's phone");
    CHECK(g_w.cb.check_register(g_w.cb.cls, "a2V5"));

    CHECK_INT(ac_store_set_blocked(g_e, "AA:BB:CC:DD:EE:01", true), AC_OK);
    CHECK(!g_w.cb.check_register(g_w.cb.cls, "a2V5"));
    const ac_event *ev = world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED);
    CHECK(ev);
    CHECK_INT(ev->i0, AC_REJECT_BLOCKED);
    CHECK_STR(ev->s1, "AA:BB:CC:DD:EE:01");
    CHECK_INT(ac_store_set_blocked(g_e, "AA:BB:CC:DD:EE:01", false), AC_OK);

    world_set_wall(&g_w, 1800000000 + 30 * 86400); /* the day it expires */
    CHECK(!g_w.cb.check_register(g_w.cb.cls, "a2V5"));
    ev = world_last(&g_w, g_e, AC_EV_CLIENT_REJECTED);
    CHECK_INT(ev->i0, AC_REJECT_EXPIRED);
    teardown();
}

static void audio_compression_types_map_to_codecs(void) {
    CHECK_INT(ac_raop_audio_codec(2), AC_AUDIO_ALAC);
    CHECK_INT(ac_raop_audio_codec(4), AC_AUDIO_AAC_LC);
    CHECK_INT(ac_raop_audio_codec(8), AC_AUDIO_AAC_ELD);
    CHECK_INT(ac_raop_audio_codec(0), 0);
    CHECK_INT(ac_raop_audio_codec(1), 0);
    CHECK_INT(ac_raop_audio_codec(3), 0);
    CHECK_INT(ac_raop_audio_codec(255), 0);
}

/* The audio callbacks with missing or empty arguments, and with no audio ports: nothing breaks, nothing plays. */
static void audio_callbacks_take_bad_input(void) {
    setup();
    world_stream(&g_w, g_e);
    g_w.cb.audio_process(g_w.cb.cls, NULL, NULL);
    audio_decode_struct d;
    memset(&d, 0, sizeof(d));
    g_w.cb.audio_process(g_w.cb.cls, NULL, &d);
    unsigned char unit[4] = {1, 2, 3, 4};
    d.data = unit;
    d.data_len = -1;
    g_w.cb.audio_process(g_w.cb.cls, NULL, &d);
    d.data_len = 4;
    d.ct = 8;
    g_w.cb.audio_process(g_w.cb.cls, NULL, &d); /* no PCM output: ignored */
    g_w.cb.audio_flush(g_w.cb.cls);
    CHECK(g_w.cb.audio_set_client_volume(g_w.cb.cls) == 0.0);
    g_w.cb.audio_set_volume(g_w.cb.cls, -10.0f);
    CHECK(g_w.cb.audio_set_client_volume(g_w.cb.cls) == -10.0);
    g_w.cb.audio_set_metadata(g_w.cb.cls, "x", 1); /* malformed DMAP: ignored */
    g_w.cb.audio_set_metadata(g_w.cb.cls, "x", -3);
    g_w.cb.audio_set_coverart(g_w.cb.cls, NULL, 12);
    g_w.cb.audio_set_progress(g_w.cb.cls, NULL, NULL, NULL);
    g_w.cb.audio_get_format(g_w.cb.cls, NULL, NULL, NULL, NULL, NULL);
    unsigned char ct = 8;
    g_w.cb.audio_get_format(g_w.cb.cls, &ct, NULL, NULL, NULL, NULL);
    CHECK_INT(ct, 8); /* the lib's values are read, never changed */
    g_w.cb.audio_stop_coverart_rendering(g_w.cb.cls);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STARTED), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_STOPPED), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_AUDIO_METADATA), 0); /* an empty track is no change */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_COVER_ART), 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ERROR), 0);
    CHECK_INT(g_w.clear_calls, 0);
    teardown();
}

static void passwd_and_unused_reset_types_are_inert(void) {
    setup();
    int len = 99;
    CHECK(g_w.cb.passwd(g_w.cb.cls, &len) == NULL);
    CHECK_INT(len, 0);
    g_w.cb.conn_feedback(g_w.cb.cls);
    g_w.cb.mirror_video_running(g_w.cb.cls, true);
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_ON_VIDEO_PLAY);
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_HLS_EOS);
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_HLS_SHUTDOWN);
    CHECK_INT(g_w.clear_calls, 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_ERROR), 0);
    teardown();
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"every_callback_is_filled", every_callback_is_filled},
        {"reset_types_map_one_by_one", reset_types_map_one_by_one},
        {"log_levels_map_from_uxplay", log_levels_map_from_uxplay},
        {"backend_log_reaches_the_handler", backend_log_reaches_the_handler},
        {"start_gives_pin_and_reports_port", start_gives_pin_and_reports_port},
        {"video_set_codec_configures_the_sink", video_set_codec_configures_the_sink},
        {"video_set_codec_failures_return_minus_one", video_set_codec_failures_return_minus_one},
        {"video_process_submits_and_starts_once", video_process_submits_and_starts_once},
        {"video_flush_pause_resume", video_flush_pause_resume},
        {"second_connection_close_keeps_the_mirror", second_connection_close_keeps_the_mirror},
        {"report_client_request_admits_and_opens_a_session", report_client_request_admits_and_opens_a_session},
        {"pin_entry_failed_counts_a_wrong_code", pin_entry_failed_counts_a_wrong_code},
        {"wrong_code_and_brake_differ_on_the_wire", wrong_code_and_brake_differ_on_the_wire},
        {"display_pin_sets_the_lib_code_and_shows_it", display_pin_sets_the_lib_code_and_shows_it},
        {"pin_stays_when_the_pin_start_connection_closes", pin_stays_when_the_pin_start_connection_closes},
        {"register_client_stores_pairs_and_clears_pin", register_client_stores_pairs_and_clears_pin},
        {"register_client_needs_the_admitted_pin_setup", register_client_needs_the_admitted_pin_setup},
        {"setup_after_a_cancel_or_an_expiry_is_refused", setup_after_a_cancel_or_an_expiry_is_refused},
        {"pairing_forever_when_expiry_is_zero", pairing_forever_when_expiry_is_zero},
        {"check_register_known_unknown_blocked_expired", check_register_known_unknown_blocked_expired},
        {"pairing_expires_from_the_last_use", pairing_expires_from_the_last_use},
        {"pairing_unused_too_long_expires", pairing_unused_too_long_expires},
        {"blocked_use_does_not_extend", blocked_use_does_not_extend},
        {"forever_pairing_stays_forever_after_use", forever_pairing_stays_forever_after_use},
        {"audio_compression_types_map_to_codecs", audio_compression_types_map_to_codecs},
        {"audio_callbacks_take_bad_input", audio_callbacks_take_bad_input},
        {"passwd_and_unused_reset_types_are_inert", passwd_and_unused_reset_types_are_inert},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
