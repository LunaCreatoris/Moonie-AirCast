/*
 * No video a client sends: the engine over the real UxPlay lib/ (with native/patches) on 127.0.0.1 never offers to
 * play a video an app hands over (AirPlay video, HLS), so a sender such as a video app in full screen keeps
 * mirroring its screen instead.
 *   - The AirPlay TXT record leaves out the features that offer it: bit 0 (video), bit 4 (HTTP Live Streams), and
 *     bits 33 (video play queue) and 34 (play from the cloud), in every access mode.
 *   - lib/ answers none of the AirPlay video requests (no CSeq, an X-Apple-Session-ID), while RTSP still answers.
 */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "check.h"
#include "fakes.h"
#include "uxplay_harness.h"

static world g_w;
static ac_engine *g_e;
static uint16_t g_port;

#define SID "4D2A6B71-6C3E-4F0E-9B65-1A3C5D7E9F01"

/* The features a receiver sets to take the videos a client sends (UxPlay's -hls option, uxplay.cpp). */
#define FEATURE_VIDEO (1ull << 0)
#define FEATURE_VIDEO_HLS (1ull << 4)
#define FEATURE_VIDEO_PLAY_QUEUE (1ull << 33)
#define FEATURE_PLAY_FROM_CLOUD (1ull << 34)

/* ---- mDNS port that keeps the AirPlay TXT record ------------------------------------------------------------ */

static pthread_mutex_t g_txt_mu = PTHREAD_MUTEX_INITIALIZER;
static uint8_t g_txt[1024];
static size_t g_txt_len;

static int mdns_register(void *ctx, uint32_t token, const char *name, const char *regtype, uint16_t port,
                         const uint8_t *txt, size_t len) {
    (void) ctx;
    (void) token;
    (void) name;
    (void) port;
    if (strcmp(regtype, "_airplay._tcp") == 0 && len <= sizeof(g_txt)) {
        pthread_mutex_lock(&g_txt_mu);
        memcpy(g_txt, txt, len);
        g_txt_len = len;
        pthread_mutex_unlock(&g_txt_mu);
    }
    return AC_OK;
}

static void mdns_unregister(void *ctx, uint32_t token) {
    (void) ctx;
    (void) token;
}

/* The 64 published AirPlay features ("features=0x<low>,0x<high>" in the TXT record). */
static uint64_t published_features(void) {
    pthread_mutex_lock(&g_txt_mu);
    char text[1100];
    size_t n = g_txt_len < sizeof(text) - 1 ? g_txt_len : sizeof(text) - 1;
    for (size_t i = 0; i < n; i++) {
        text[i] = g_txt[i] ? (char) g_txt[i] : ' '; /* the record's length bytes */
    }
    text[n] = '\0';
    pthread_mutex_unlock(&g_txt_mu);
    const char *f = strstr(text, "features=");
    CHECK(f != NULL);
    char *end = NULL;
    uint64_t low = strtoull(f + strlen("features="), &end, 16);
    CHECK(end != NULL && *end == ',');
    uint64_t high = strtoull(end + 1, NULL, 16);
    return (high << 32) | (low & 0xFFFFFFFFull);
}

/* ---- Engine ------------------------------------------------------------------------------------------------- */

static void start_engine(int32_t access_mode) {
    signal(SIGPIPE, SIG_IGN);
    world_init(&g_w);
    memset(g_w.config.ports, 0, sizeof(g_w.config.ports)); /* system-chosen: tests run in parallel */
    g_w.config.access_mode = access_mode;
    g_w.config.name = "No Sent Video";
    pthread_mutex_lock(&g_txt_mu);
    g_txt_len = 0;
    pthread_mutex_unlock(&g_txt_mu);
    g_w.mdns = (ac_mdns_port){sizeof(ac_mdns_port), NULL, mdns_register, mdns_unregister};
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

/* One request on fd; the status, or -1 when no answer comes (lib/ ignores the request). */
static int request(int fd, const char *head) {
    int status = 0;
    char *body = NULL;
    size_t body_len = 0;
    int rc = uxplay_harness_exchange(fd, head, NULL, 0, &status, &body, &body_len, NULL, 0);
    free(body);
    return rc == 0 ? status : -1;
}

/* An AirPlay video request as a sending app makes it: HTTP/1.1, a session id, no CSeq. */
static int video_request(const char *method_url) {
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    struct timeval short_wait = {1, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &short_wait, sizeof(short_wait));
    char head[512];
    snprintf(head, sizeof(head),
             "%s HTTP/1.1\r\nX-Apple-Session-ID: " SID "\r\nUser-Agent: AirPlay/690.7.1\r\nContent-Length: 0\r\n\r\n",
             method_url);
    int status = request(fd, head);
    close(fd);
    return status;
}

/*
 * The same AirPlay video request with a CSeq header: lib/ skips its "hls" gate for any request with a CSeq (raop.c
 * conn_request) and routes every HTTP/1.1 one to the AirPlay video handlers. No session id: a CSeq connection has
 * none, so one would be refused before any handler. body may be NULL (no body at all).
 */
static int cseq_video_request(const char *method_url, const char *body, size_t body_len) {
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    struct timeval short_wait = {1, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &short_wait, sizeof(short_wait));
    char head[512];
    snprintf(head, sizeof(head),
             "%s HTTP/1.1\r\nCSeq: 1\r\nUser-Agent: AirPlay/690.7.1\r\nContent-Length: %zu\r\n\r\n", method_url,
             body ? body_len : (size_t) 0);
    int status = 0;
    char *answer = NULL;
    size_t answer_len = 0;
    int rc = uxplay_harness_exchange(fd, head, (const uint8_t *) body, body ? body_len : 0, &status, &answer,
                                     &answer_len, NULL, 0);
    free(answer);
    close(fd);
    return rc == 0 ? status : -1;
}

/* The receiver still answers RTSP on a new connection: it did not crash. */
static void check_receiver_alive(void) {
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    CHECK_INT(request(fd, "OPTIONS * RTSP/1.0\r\nCSeq: 2\r\n\r\n"), 200);
    close(fd);
}

/* ---- Cases -------------------------------------------------------------------------------------------------- */

static void features_leave_out_sent_video(void) {
    const int32_t modes[] = {AC_ACCESS_OPEN, AC_ACCESS_PIN, AC_ACCESS_ASK};
    for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
        start_engine(modes[i]);
        uint64_t features = published_features();
        CHECK_INT(features & FEATURE_VIDEO, 0);
        CHECK_INT(features & FEATURE_VIDEO_HLS, 0);
        CHECK_INT(features & FEATURE_VIDEO_PLAY_QUEUE, 0);
        CHECK_INT(features & FEATURE_PLAY_FROM_CLOUD, 0);
        CHECK(features & (1ull << 7)); /* screen mirroring stays offered */
        world_done(&g_w, g_e);
    }
}

static void video_requests_get_no_answer(void) {
    start_engine(AC_ACCESS_OPEN);
    CHECK_INT(video_request("GET /server-info"), -1);
    CHECK_INT(video_request("POST /reverse"), -1);
    CHECK_INT(video_request("POST /play"), -1);
    CHECK_INT(video_request("GET /playback-info"), -1);
    CHECK_INT(video_request("POST /stop"), -1);
    /* the receiver itself still answers: RTSP carries a CSeq */
    int fd = uxplay_harness_connect(g_port);
    CHECK(fd >= 0);
    CHECK_INT(request(fd, "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n\r\n"), 200);
    close(fd);
    world_done(&g_w, g_e);
}

/*
 * Audit 2026-12-22: with a CSeq header an AirPlay video request passes lib/'s "hls" gate. /server-info then answers
 * 200 with features 0x27F (video and HTTP Live Streams offered again) and the MAC address, /reverse turns the
 * connection into the reverse channel (101), /getProperty and /setProperty answer 200, all before any pairing and in
 * every access mode. None may be answered: the receiver takes no video a client sends (native/patches 0012 ignores
 * every HTTP/1.1 request, CSeq or not).
 */
static void cseq_video_requests_get_no_answer(void) {
    start_engine(AC_ACCESS_PIN);
    static const uint8_t fp_body[16] = {0x46, 0x50, 0x4c, 0x59, 0x03, 0x01, 0x01};
    const char *urls[] = {"GET /server-info", "POST /reverse", "POST /getProperty?playbackAccessLog",
                          "PUT /setProperty?forwardEndTime"};
    for (size_t i = 0; i < sizeof(urls) / sizeof(urls[0]); i++) {
        int status = cseq_video_request(urls[i], NULL, 0);
        if (!(status == -1 || status >= 400)) {
            fprintf(stderr, "%s answered %d\n", urls[i], status);
        }
        CHECK(status == -1 || status >= 400);
    }
    int status = cseq_video_request("POST /fp-setup2", (const char *) fp_body, sizeof(fp_body));
    CHECK(status == -1 || status >= 400);
    check_receiver_alive();
    world_done(&g_w, g_e);
}

/*
 * Audit 2026-12-22: POST /fp-setup2 with a CSeq and no body, from anyone on the network before any pairing, in
 * every access mode: http_handler_fpsetup2 reads byte 4 of a body that is not there (NULL, or shorter than five
 * bytes) and the receiver crashes.
 */
static void fp_setup2_without_body_does_not_crash(void) {
    start_engine(AC_ACCESS_PIN);
    cseq_video_request("POST /fp-setup2", NULL, 0);
    check_receiver_alive();
    cseq_video_request("POST /fp-setup2", "FPL", 3);
    check_receiver_alive();
    world_done(&g_w, g_e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"features_leave_out_sent_video", features_leave_out_sent_video},
        {"video_requests_get_no_answer", video_requests_get_no_answer},
        {"cseq_video_requests_get_no_answer", cseq_video_requests_get_no_answer},
        {"fp_setup2_without_body_does_not_crash", fp_setup2_without_body_does_not_crash},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
