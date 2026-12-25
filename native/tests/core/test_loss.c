/* Every way a stream ends gives exactly one stop_and_clear and one VIDEO_STOPPED, with its reason. */
#include "check.h"
#include "fakes.h"

static world g_w;
static ac_engine *g_e;

static void setup(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, true);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_stream(&g_w, g_e);
    CHECK_INT(g_w.submit_calls, 1);
}

static void teardown(void) {
    world_done(&g_w, g_e);
}

/* Exactly one clear with reason, one VIDEO_STOPPED with the same reason. */
static void expect_one_clear(int32_t reason) {
    CHECK_INT(g_w.clear_calls, 1);
    CHECK_INT(g_w.clear_reasons[0], reason);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_VIDEO_STOPPED), 1);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_VIDEO_STOPPED)->i0, reason);
}

static void video_reset_rtp_shutdown(void) {
    setup();
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_RTP_SHUTDOWN);
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_RTP_SHUTDOWN);
    expect_one_clear(AC_STOP_VIDEO_RESET);
    teardown();
}

/* The mirror ends because the client would send a video (this receiver takes none): one clear, VIDEO_RESET. The
 * reset types of a sent video touch nothing, never the mirror. */
static void video_reset_hls_types(void) {
    setup();
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_RTP_TO_HLS_TEARDOWN);
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_RTP_TO_HLS_TEARDOWN);
    expect_one_clear(AC_STOP_VIDEO_RESET);
    teardown();
    reset_type_t types[] = {RESET_TYPE_HLS_SHUTDOWN, RESET_TYPE_HLS_EOS, RESET_TYPE_ON_VIDEO_PLAY};
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        setup();
        g_w.cb.video_reset(g_w.cb.cls, types[i]);
        CHECK_INT(g_w.clear_calls, 0);
        CHECK_INT(world_count(&g_w, g_e, AC_EV_VIDEO_STOPPED), 0);
        teardown();
    }
}

static void takeover_nohold(void) {
    setup();
    /* UxPlay order for nohold: the new connection is open, the old ones are removed, then video_reset. */
    world_connect(&g_w);
    world_disconnect(&g_w);
    CHECK_INT(g_w.clear_calls, 0); /* a connection is still open */
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_NOHOLD);
    expect_one_clear(AC_STOP_TAKEOVER);
    teardown();
}

static void last_connection_closed(void) {
    setup();
    world_connect(&g_w); /* a second connection (e.g. /info from another device) */
    world_disconnect(&g_w);
    CHECK_INT(g_w.clear_calls, 0);
    world_disconnect(&g_w);
    expect_one_clear(AC_STOP_CONN_DESTROY);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CONN_CLOSED), 1);
    CHECK_INT(world_last(&g_w, g_e, AC_EV_CONN_CLOSED)->session, world_session(&g_w, g_e));
    teardown();
}

static void conn_reset_clears_then_disconnects(void) {
    setup();
    g_w.cb.conn_reset(g_w.cb.cls, 1);
    expect_one_clear(AC_STOP_CONN_RESET);
    CHECK_INT(g_w.disconnect_calls, 0); /* never from the backend's own thread */
    ac_engine_tick(g_e);
    CHECK_INT(g_w.disconnect_calls, 1);
    CHECK_INT(g_w.clear_calls, 1); /* the connections it drops add no clear */
    ac_engine_tick(g_e);
    CHECK_INT(g_w.disconnect_calls, 1);
    teardown();
}

static void mirror_stopped(void) {
    setup();
    g_w.cb.mirror_video_running(g_w.cb.cls, false);
    expect_one_clear(AC_STOP_MIRROR_STOPPED);
    teardown();
}

static void mirror_thread_exit_sequence_gives_one_clear(void) {
    setup();
    /* raop_rtp_mirror's thread exit: mirror_video_running(false), conn_reset, video_reset, then the
     * connections are dropped and close. */
    g_w.cb.mirror_video_running(g_w.cb.cls, false);
    g_w.cb.conn_reset(g_w.cb.cls, 1);
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_RTP_SHUTDOWN);
    ac_engine_tick(g_e); /* drops the connections: conn_destroy for the last one */
    CHECK_INT(g_w.open_connections, 0);
    expect_one_clear(AC_STOP_MIRROR_STOPPED);
    teardown();
}

static void watchdog_without_frames(void) {
    setup();
    world_advance_ms(&g_w, 14999);
    ac_engine_tick(g_e);
    CHECK_INT(g_w.clear_calls, 0);
    world_frame(&g_w); /* frames keep it alive */
    world_advance_ms(&g_w, 14999);
    ac_engine_tick(g_e);
    CHECK_INT(g_w.clear_calls, 0);
    world_advance_ms(&g_w, 1);
    ac_engine_tick(g_e);
    expect_one_clear(AC_STOP_WATCHDOG);
    world_advance_ms(&g_w, 60000);
    ac_engine_tick(g_e);
    world_disconnect(&g_w); /* the later loss of the connection owes nothing more */
    expect_one_clear(AC_STOP_WATCHDOG);
    teardown();
}

/* AirPlay mirroring sends frames only when the screen changes: a static desktop sends none for minutes while the
 * client keeps the session alive with POST /feedback every 2 s. The watchdog must keep the last picture then, and
 * clear only once the session itself goes quiet. */
static void watchdog_keeps_static_screen_while_feedback_comes(void) {
    setup();
    for (int i = 0; i < 15; i++) { /* 30 s of a static screen, feedback every 2 s */
        world_advance_ms(&g_w, 2000);
        g_w.cb.conn_feedback(g_w.cb.cls);
        ac_engine_tick(g_e);
    }
    CHECK_INT(g_w.clear_calls, 0);
    world_advance_ms(&g_w, 14999); /* feedback stops: the session is dead after reset_timeout */
    ac_engine_tick(g_e);
    CHECK_INT(g_w.clear_calls, 0);
    world_advance_ms(&g_w, 1);
    ac_engine_tick(g_e);
    expect_one_clear(AC_STOP_WATCHDOG);
    teardown();
}

static void watchdog_then_frames_configure_again(void) {
    setup();
    world_advance_ms(&g_w, 15000);
    ac_engine_tick(g_e);
    expect_one_clear(AC_STOP_WATCHDOG);
    int configured = g_w.configure_calls;
    world_frame(&g_w);
    CHECK_INT(g_w.configure_calls, configured + 1);
    CHECK_INT(g_w.last_codec, AC_CODEC_H264);
    CHECK_INT(g_w.last_w, 1920);
    CHECK_INT(g_w.submit_calls, 2);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_VIDEO_STARTED), 2);
    world_disconnect(&g_w);
    CHECK_INT(g_w.clear_calls, 2); /* a new stream, a new clear */
    CHECK_INT(g_w.clear_reasons[1], AC_STOP_CONN_DESTROY);
    teardown();
}

static void watchdog_disabled_and_changed_at_once(void) {
    setup();
    ac_config c = g_w.config;
    c.reset_timeout_s = 0;
    CHECK_INT(ac_reconfigure(g_e, &c), AC_OK);
    CHECK_INT(g_w.stop_calls, 0); /* applies at once, no restart */
    world_advance_ms(&g_w, 3600000);
    ac_engine_tick(g_e);
    CHECK_INT(g_w.clear_calls, 0);
    c.reset_timeout_s = 5;
    CHECK_INT(ac_reconfigure(g_e, &c), AC_OK);
    ac_engine_tick(g_e);
    expect_one_clear(AC_STOP_WATCHDOG);
    teardown();
}

static void local_disconnect(void) {
    setup();
    CHECK_INT(ac_disconnect(g_e, 99), AC_ERR_NOT_FOUND);
    CHECK_INT(g_w.clear_calls, 0);
    CHECK_INT(ac_disconnect(g_e, world_session(&g_w, g_e)), AC_OK);
    CHECK_INT(g_w.disconnect_calls, 1);
    expect_one_clear(AC_STOP_LOCAL_DISCONNECT); /* the connection the backend then closes adds nothing */
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CONN_CLOSED), 1);
    teardown();
}

static void disconnect_every_session(void) {
    setup();
    CHECK_INT(ac_disconnect(g_e, AC_SESSION_NONE), AC_OK);
    expect_one_clear(AC_STOP_LOCAL_DISCONNECT);
    teardown();
}

static void engine_stop(void) {
    setup();
    ac_stop(g_e);
    expect_one_clear(AC_STOP_ENGINE_STOPPED);
    CHECK_INT(g_w.stop_calls, 1);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_CONN_CLOSED), 1);
    ac_stop(g_e); /* twice is harmless */
    CHECK_INT(g_w.stop_calls, 1);
    CHECK_INT(ac_disconnect(g_e, AC_SESSION_NONE), AC_ERR_STATE);
    teardown();
}

static void destroy_while_streaming(void) {
    setup();
    ac_engine_flush_events(g_e);
    ac_destroy(g_e); /* stops: one clear */
    CHECK_INT(g_w.clear_calls, 1);
    CHECK_INT(g_w.clear_reasons[0], AC_STOP_ENGINE_STOPPED);
    int stopped = 0;
    for (int i = 0; i < g_w.event_count; i++) {
        stopped += g_w.events[i].type == AC_EV_VIDEO_STOPPED;
    }
    CHECK_INT(stopped, 1); /* delivered before the dispatcher ends */
    remove_tree(g_w.dir);
}

static void no_stream_no_clear(void) {
    world_init(&g_w);
    g_e = world_engine(&g_w, true);
    CHECK_INT(ac_start(g_e), AC_OK);
    world_connect(&g_w);
    g_w.cb.video_reset(g_w.cb.cls, RESET_TYPE_RTP_SHUTDOWN);
    g_w.cb.mirror_video_running(g_w.cb.cls, false);
    g_w.cb.conn_reset(g_w.cb.cls, 1);
    world_disconnect(&g_w);
    world_advance_ms(&g_w, 60000);
    ac_engine_tick(g_e);
    ac_stop(g_e);
    CHECK_INT(g_w.clear_calls, 0);
    CHECK_INT(world_count(&g_w, g_e, AC_EV_VIDEO_STOPPED), 0);
    teardown();
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"video_reset_rtp_shutdown", video_reset_rtp_shutdown},
        {"video_reset_hls_types", video_reset_hls_types},
        {"takeover_nohold", takeover_nohold},
        {"last_connection_closed", last_connection_closed},
        {"conn_reset_clears_then_disconnects", conn_reset_clears_then_disconnects},
        {"mirror_stopped", mirror_stopped},
        {"mirror_thread_exit_sequence_gives_one_clear", mirror_thread_exit_sequence_gives_one_clear},
        {"watchdog_without_frames", watchdog_without_frames},
        {"watchdog_keeps_static_screen_while_feedback_comes", watchdog_keeps_static_screen_while_feedback_comes},
        {"watchdog_then_frames_configure_again", watchdog_then_frames_configure_again},
        {"watchdog_disabled_and_changed_at_once", watchdog_disabled_and_changed_at_once},
        {"local_disconnect", local_disconnect},
        {"disconnect_every_session", disconnect_every_session},
        {"engine_stop", engine_stop},
        {"destroy_while_streaming", destroy_while_streaming},
        {"no_stream_no_clear", no_stream_no_clear},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
