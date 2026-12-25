/*
 * The bounded event queue: order, overflow counted, reserved slots for PIN_SHOWN, PIN_CLEARED, CLIENT_PAIRED and the
 * VIDEO and AUDIO STOPPED events.
 */
#include "ac_queue.h"
#include "check.h"

static ac_event ev(uint16_t type, int32_t i0) {
    ac_event e;
    memset(&e, 0, sizeof(e));
    e.type = type;
    e.version = AC_EVENT_VERSION;
    e.i0 = i0;
    return e;
}

static void fifo_order(void) {
    ac_queue q;
    CHECK(ac_queue_init(&q, 8, 2));
    for (int i = 0; i < 5; i++) {
        ac_event e = ev(AC_EV_CLIENT_CONNECTED, i);
        CHECK(ac_queue_push(&q, &e));
    }
    for (int i = 0; i < 5; i++) {
        ac_event out;
        CHECK(ac_queue_pop(&q, &out));
        CHECK_INT(out.i0, i);
        ac_queue_done(&q);
    }
    CHECK_INT(ac_queue_dropped(&q), 0);
    ac_queue_destroy(&q);
}

static void ordinary_overflow_is_dropped_and_counted(void) {
    ac_queue q;
    CHECK(ac_queue_init(&q, 8, 2));
    for (int i = 0; i < 6; i++) {
        ac_event e = ev(AC_EV_ERROR, i);
        CHECK(ac_queue_push(&q, &e));
    }
    ac_event e = ev(AC_EV_ERROR, 99);
    CHECK(!ac_queue_push(&q, &e)); /* the last 2 slots are reserved */
    CHECK(!ac_queue_push(&q, &e));
    CHECK_INT(ac_queue_dropped(&q), 2);
    CHECK_INT(ac_queue_count(&q), 6);
    ac_queue_destroy(&q);
}

static void reserved_types_use_reserved_slots(void) {
    ac_queue q;
    CHECK(ac_queue_init(&q, 8, 2));
    for (int i = 0; i < 6; i++) {
        ac_event e = ev(AC_EV_ERROR, i);
        CHECK(ac_queue_push(&q, &e));
    }
    ac_event pin = ev(AC_EV_PIN_SHOWN, 1234);
    ac_event stop = ev(AC_EV_VIDEO_STOPPED, AC_STOP_WATCHDOG);
    CHECK(ac_queue_push(&q, &pin));
    CHECK(ac_queue_push(&q, &stop));
    CHECK_INT(ac_queue_dropped(&q), 0);
    CHECK_INT(ac_queue_count(&q), 8);
    ac_queue_destroy(&q);
}

static void full_queue_evicts_oldest_ordinary_for_reserved(void) {
    ac_queue q;
    CHECK(ac_queue_init(&q, 8, 2));
    for (int i = 0; i < 6; i++) {
        ac_event e = ev(AC_EV_ERROR, i);
        CHECK(ac_queue_push(&q, &e));
    }
    for (int i = 0; i < 2; i++) {
        ac_event pin = ev(AC_EV_PIN_SHOWN, i);
        CHECK(ac_queue_push(&q, &pin));
    }
    ac_event stop = ev(AC_EV_VIDEO_STOPPED, AC_STOP_CONN_RESET);
    CHECK(ac_queue_push(&q, &stop)); /* evicts ERROR 0 */
    CHECK_INT(ac_queue_dropped(&q), 1);
    ac_event out;
    CHECK(ac_queue_pop(&q, &out));
    CHECK_INT(out.type, AC_EV_ERROR);
    CHECK_INT(out.i0, 1);
    ac_queue_done(&q);
    /* the rest keeps its order, the reserved events last */
    int seen_pin = 0, seen_stop = 0;
    while (ac_queue_count(&q) > 0) {
        CHECK(ac_queue_pop(&q, &out));
        seen_pin += out.type == AC_EV_PIN_SHOWN;
        seen_stop += out.type == AC_EV_VIDEO_STOPPED;
        ac_queue_done(&q);
    }
    CHECK_INT(seen_pin, 2);
    CHECK_INT(seen_stop, 1);
    CHECK_INT(out.type, AC_EV_VIDEO_STOPPED);
    ac_queue_destroy(&q);
}

static void queue_full_of_reserved_replaces_oldest_same_type(void) {
    ac_queue q;
    CHECK(ac_queue_init(&q, 4, 1));
    ac_event stop = ev(AC_EV_VIDEO_STOPPED, 1);
    CHECK(ac_queue_push(&q, &stop));
    for (int i = 0; i < 3; i++) {
        ac_event pin = ev(AC_EV_PIN_SHOWN, i);
        CHECK(ac_queue_push(&q, &pin));
    }
    ac_event pin = ev(AC_EV_PIN_SHOWN, 7);
    CHECK(ac_queue_push(&q, &pin)); /* the oldest PIN_SHOWN (0) goes; the VIDEO_STOPPED stays */
    CHECK_INT(ac_queue_dropped(&q), 1);
    int pins[4], n = 0;
    bool stop_seen = false;
    ac_event out;
    while (ac_queue_count(&q) > 0) {
        CHECK(ac_queue_pop(&q, &out));
        if (out.type == AC_EV_PIN_SHOWN) {
            pins[n++] = out.i0;
        } else {
            stop_seen = out.type == AC_EV_VIDEO_STOPPED;
        }
        ac_queue_done(&q);
    }
    CHECK(stop_seen);
    CHECK_INT(n, 3);
    CHECK_INT(pins[0], 1);
    CHECK_INT(pins[2], 7);
    ac_queue_destroy(&q);
}

/* The events that end a shown code are reserved too: a full queue of ordinary events never drops them. */
static void pin_cleared_and_client_paired_are_reserved(void) {
    CHECK(ac_event_is_reserved(AC_EV_PIN_CLEARED));
    CHECK(ac_event_is_reserved(AC_EV_CLIENT_PAIRED));
    CHECK(!ac_event_is_reserved(AC_EV_CLIENT_CONNECTED));
    ac_queue q;
    CHECK(ac_queue_init(&q, 8, 2));
    for (int i = 0; i < 6; i++) {
        ac_event e = ev(AC_EV_ERROR, i);
        CHECK(ac_queue_push(&q, &e));
    }
    ac_event shown = ev(AC_EV_PIN_SHOWN, 1);
    ac_event paired = ev(AC_EV_CLIENT_PAIRED, 0);
    ac_event cleared = ev(AC_EV_PIN_CLEARED, 0);
    CHECK(ac_queue_push(&q, &shown));
    CHECK(ac_queue_push(&q, &paired));
    CHECK(ac_queue_push(&q, &cleared)); /* evicts ERROR 0 */
    CHECK_INT(ac_queue_dropped(&q), 1);
    uint16_t last[3] = {0, 0, 0};
    ac_event out;
    while (ac_queue_count(&q) > 0) {
        CHECK(ac_queue_pop(&q, &out));
        last[0] = last[1];
        last[1] = last[2];
        last[2] = out.type;
        ac_queue_done(&q);
    }
    CHECK_INT(last[0], AC_EV_PIN_SHOWN);
    CHECK_INT(last[1], AC_EV_CLIENT_PAIRED);
    CHECK_INT(last[2], AC_EV_PIN_CLEARED);
    ac_queue_destroy(&q);
}

/* A queue full of reserved events with no PIN_CLEARED: a new PIN_CLEARED takes the place of a PIN_SHOWN. */
static void pin_cleared_replaces_pin_shown_when_full_of_reserved(void) {
    ac_queue q;
    CHECK(ac_queue_init(&q, 4, 1));
    ac_event stop = ev(AC_EV_VIDEO_STOPPED, 1);
    ac_event paired = ev(AC_EV_CLIENT_PAIRED, 0);
    ac_event shown = ev(AC_EV_PIN_SHOWN, 5);
    CHECK(ac_queue_push(&q, &stop));
    CHECK(ac_queue_push(&q, &paired));
    CHECK(ac_queue_push(&q, &shown));
    CHECK(ac_queue_push(&q, &stop));
    ac_event cleared = ev(AC_EV_PIN_CLEARED, 0);
    CHECK(ac_queue_push(&q, &cleared));
    CHECK_INT(ac_queue_dropped(&q), 1);
    int stops = 0, pairs = 0, shows = 0, clears = 0;
    ac_event out;
    while (ac_queue_count(&q) > 0) {
        CHECK(ac_queue_pop(&q, &out));
        stops += out.type == AC_EV_VIDEO_STOPPED;
        pairs += out.type == AC_EV_CLIENT_PAIRED;
        shows += out.type == AC_EV_PIN_SHOWN;
        clears += out.type == AC_EV_PIN_CLEARED;
        ac_queue_done(&q);
    }
    CHECK_INT(stops, 2);
    CHECK_INT(pairs, 1);
    CHECK_INT(shows, 0);
    CHECK_INT(clears, 1);
    CHECK_INT(out.type, AC_EV_PIN_CLEARED);
    ac_queue_destroy(&q);
}

/*
 * The end of an audio stream is reserved like VIDEO_STOPPED: a queue full of ordinary events never drops either
 * (an AUDIO_STOPPED lost on overflow left the platform's audio state playing).
 */
static void audio_and_video_stops_are_reserved(void) {
    CHECK(ac_event_is_reserved(AC_EV_AUDIO_STOPPED));
    CHECK(ac_event_is_reserved(AC_EV_VIDEO_STOPPED));
    CHECK(!ac_event_is_reserved(AC_EV_AUDIO_METADATA));
    CHECK(!ac_event_is_reserved(AC_EV_AUDIO_PROGRESS));
    ac_queue q;
    CHECK(ac_queue_init(&q, 8, 3));
    for (int i = 0; i < 5; i++) {
        ac_event e = ev(AC_EV_AUDIO_PROGRESS, i);
        CHECK(ac_queue_push(&q, &e));
    }
    ac_event more = ev(AC_EV_AUDIO_PROGRESS, 9);
    CHECK(!ac_queue_push(&q, &more)); /* ordinary events are full */
    ac_event audio = ev(AC_EV_AUDIO_STOPPED, AC_STOP_WATCHDOG);
    ac_event video = ev(AC_EV_VIDEO_STOPPED, AC_STOP_MIRROR_STOPPED);
    ac_event audio2 = ev(AC_EV_AUDIO_STOPPED, AC_STOP_CONN_RESET);
    CHECK(ac_queue_push(&q, &audio));
    CHECK(ac_queue_push(&q, &video));
    CHECK(ac_queue_push(&q, &audio2));
    ac_event video2 = ev(AC_EV_VIDEO_STOPPED, AC_STOP_WATCHDOG);
    CHECK(ac_queue_push(&q, &video2)); /* full: the oldest ordinary event goes */
    CHECK_INT(ac_queue_dropped(&q), 2);
    int audios = 0, videos = 0;
    ac_event out;
    while (ac_queue_count(&q) > 0) {
        CHECK(ac_queue_pop(&q, &out));
        audios += out.type == AC_EV_AUDIO_STOPPED;
        videos += out.type == AC_EV_VIDEO_STOPPED;
        ac_queue_done(&q);
    }
    CHECK_INT(audios, 2);
    CHECK_INT(videos, 2);
    CHECK_INT(out.type, AC_EV_VIDEO_STOPPED);
    CHECK_INT(out.i0, AC_STOP_WATCHDOG);
    ac_queue_destroy(&q);
}

static void close_wakes_consumer_and_drops_later_pushes(void) {
    ac_queue q;
    CHECK(ac_queue_init(&q, 4, 1));
    ac_event e = ev(AC_EV_STARTED, 1);
    CHECK(ac_queue_push(&q, &e));
    ac_queue_close(&q);
    CHECK(!ac_queue_push(&q, &e));
    ac_event out;
    CHECK(ac_queue_pop(&q, &out)); /* drains what was queued before the close */
    ac_queue_done(&q);
    CHECK(!ac_queue_pop(&q, &out));
    ac_queue_destroy(&q);
}

/*
 * A full queue of entries that are each the newest of their type takes the next one in a margin slot rather than
 * evicting one: a capacity of 2 holds one of each of the five reserved types, nothing dropped.
 */
static void newest_of_each_type_takes_a_margin_slot(void) {
    static const uint16_t types[] = {
        AC_EV_PIN_SHOWN, AC_EV_PIN_CLEARED, AC_EV_CLIENT_PAIRED, AC_EV_VIDEO_STOPPED, AC_EV_AUDIO_STOPPED,
    };
    ac_queue q;
    CHECK(ac_queue_init(&q, 2, 1));
    for (int i = 0; i < 5; i++) {
        ac_event e = ev(types[i], i);
        CHECK(ac_queue_push(&q, &e));
    }
    CHECK_INT(ac_queue_count(&q), 5);
    CHECK_INT(ac_queue_dropped(&q), 0);
    /* Ordinary events stay out of the margin. */
    ac_event ordinary = ev(AC_EV_CONN_CLOSED, 0);
    CHECK(!ac_queue_push(&q, &ordinary));
    CHECK_INT(ac_queue_dropped(&q), 1);
    /* A newer entry of a queued type replaces its older one: the margin does not grow. */
    ac_event stop = ev(AC_EV_VIDEO_STOPPED, 9);
    CHECK(ac_queue_push(&q, &stop));
    CHECK_INT(ac_queue_count(&q), 5);
    CHECK_INT(ac_queue_dropped(&q), 2);
    const uint16_t order[] = {AC_EV_PIN_SHOWN, AC_EV_PIN_CLEARED, AC_EV_CLIENT_PAIRED, AC_EV_AUDIO_STOPPED,
                              AC_EV_VIDEO_STOPPED};
    for (int i = 0; i < 5; i++) {
        ac_event out;
        CHECK(ac_queue_pop(&q, &out));
        CHECK_INT(out.type, order[i]);
        ac_queue_done(&q);
    }
    ac_queue_destroy(&q);
}

static void init_refuses_bad_sizes(void) {
    ac_queue q;
    CHECK(!ac_queue_init(&q, 2, 2));
    CHECK(!ac_queue_init(&q, 4, 0));
    CHECK(!ac_queue_init(&q, AC_QUEUE_CAPACITY_MAX + 1, 1));
    CHECK(ac_queue_init(&q, AC_QUEUE_CAPACITY_MAX, 1));
    CHECK_INT(q.capacity, AC_QUEUE_CAPACITY_MAX + AC_QUEUE_MARGIN);
    ac_queue_destroy(&q);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"fifo_order", fifo_order},
        {"ordinary_overflow_is_dropped_and_counted", ordinary_overflow_is_dropped_and_counted},
        {"reserved_types_use_reserved_slots", reserved_types_use_reserved_slots},
        {"full_queue_evicts_oldest_ordinary_for_reserved", full_queue_evicts_oldest_ordinary_for_reserved},
        {"queue_full_of_reserved_replaces_oldest_same_type", queue_full_of_reserved_replaces_oldest_same_type},
        {"pin_cleared_and_client_paired_are_reserved", pin_cleared_and_client_paired_are_reserved},
        {"pin_cleared_replaces_pin_shown_when_full_of_reserved",
         pin_cleared_replaces_pin_shown_when_full_of_reserved},
        {"audio_and_video_stops_are_reserved", audio_and_video_stops_are_reserved},
        {"close_wakes_consumer_and_drops_later_pushes", close_wakes_consumer_and_drops_later_pushes},
        {"newest_of_each_type_takes_a_margin_slot", newest_of_each_type_takes_a_margin_slot},
        {"init_refuses_bad_sizes", init_refuses_bad_sizes},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
