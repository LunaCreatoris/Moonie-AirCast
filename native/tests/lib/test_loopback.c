/*
 * Moonie AirCast: loopback test of the real UxPlay lib/ on the host.
 *
 * The server runs on a system-chosen port with the dns_sd shim bound to a fake mDNS port and fake sinks
 * (uxplay_harness). A client on 127.0.0.1 then checks that:
 *   - both services were published through the shim, on the port in use;
 *   - GET /info returns a valid binary plist describing this receiver;
 *   - GET /info with the txtAirPlay qualifier returns the published TXT record;
 *   - POST /pair-pin-start calls display_pin with a 4-digit PIN (what the core turns into PIN_SHOWN).
 */
#include <ctype.h>
#include <plist/plist.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "uxplay_harness.h"

static plist_t dict_item(plist_t dict, const char *key, plist_type type) {
    plist_t item = plist_dict_get_item(dict, key);
    return item != NULL && plist_get_node_type(item) == type ? item : NULL;
}

static void check_string_item(plist_t dict, const char *key, const char *expected) {
    plist_t item = dict_item(dict, key, PLIST_STRING);
    CHECK(item != NULL);
    if (item != NULL) {
        char *value = NULL;
        plist_get_string_val(item, &value);
        CHECK_STR(value, expected);
        free(value);
    }
}

static void test_services_published(uxplay_harness *harness) {
    const fake_mdns_service *airplay = fake_mdns_find(&harness->mdns, "_airplay._tcp");
    const fake_mdns_service *raop = fake_mdns_find(&harness->mdns, "_raop._tcp");
    CHECK(airplay != NULL && raop != NULL);
    if (airplay != NULL && raop != NULL) {
        CHECK_INT(airplay->port, harness->port);
        CHECK_INT(raop->port, harness->port);
        CHECK_STR(airplay->name, "AirCast Test");
        CHECK(airplay->txt_len > 0 && raop->txt_len > 0);
    }
}

static void test_get_info(uxplay_harness *harness) {
    int status = 0;
    char *body = NULL;
    size_t body_len = 0;
    char content_type[128];
    CHECK_INT(uxplay_harness_request(harness->port, "GET /info RTSP/1.0\r\nCSeq: 1\r\n\r\n", NULL, 0, &status,
                                     &body, &body_len, content_type, sizeof(content_type)),
              0);
    CHECK_INT(status, 200);
    CHECK_STR(content_type, "application/x-apple-binary-plist");
    CHECK(body_len > 8 && memcmp(body, "bplist00", 8) == 0);

    plist_t root = NULL;
    if (body_len > 0) {
        plist_from_bin(body, (uint32_t)body_len, &root);
    }
    CHECK(root != NULL && plist_get_node_type(root) == PLIST_DICT);
    if (root != NULL && plist_get_node_type(root) == PLIST_DICT) {
        check_string_item(root, "name", "AirCast Test");
        check_string_item(root, "deviceID", "02:00:00:aa:bb:cc");
        check_string_item(root, "macAddress", "02:00:00:aa:bb:cc");
        check_string_item(root, "model", "AppleTV3,2");
        plist_t pk = dict_item(root, "pk", PLIST_DATA);
        CHECK(pk != NULL);
        if (pk != NULL) {
            char *data = NULL;
            uint64_t len = 0;
            plist_get_data_val(pk, &data, &len);
            CHECK_INT(len, 32);
            free(data);
        }
        plist_t features = dict_item(root, "features", PLIST_UINT);
        CHECK(features != NULL);
        if (features != NULL) {
            uint64_t value = 0;
            plist_get_uint_val(features, &value);
            CHECK_INT(value & 0xFFFFFFFFu, 0x5A7FFEE6u);
        }
        CHECK(dict_item(root, "displays", PLIST_ARRAY) != NULL);
    }
    plist_free(root);
    free(body);
}

static void test_get_info_txt_airplay(uxplay_harness *harness) {
    /* The first /info request of an iOS client asks for the TXT record, as a binary plist qualifier. */
    plist_t request = plist_new_dict();
    plist_t qualifier = plist_new_array();
    plist_array_append_item(qualifier, plist_new_string("txtAirPlay"));
    plist_dict_set_item(request, "qualifier", qualifier);
    char *request_body = NULL;
    uint32_t request_len = 0;
    plist_to_bin(request, &request_body, &request_len);
    plist_free(request);

    char head[256];
    snprintf(head, sizeof(head),
             "GET /info RTSP/1.0\r\nCSeq: 2\r\nContent-Type: application/x-apple-binary-plist\r\n"
             "Content-Length: %u\r\n\r\n",
             request_len);
    int status = 0;
    char *body = NULL;
    size_t body_len = 0;
    char content_type[128];
    CHECK_INT(uxplay_harness_request(harness->port, head, request_body, request_len, &status, &body, &body_len,
                                     content_type, sizeof(content_type)),
              0);
    free(request_body);
    CHECK_INT(status, 200);

    plist_t root = NULL;
    if (body_len > 0) {
        plist_from_bin(body, (uint32_t)body_len, &root);
    }
    plist_t txt = root ? dict_item(root, "txtAirPlay", PLIST_DATA) : NULL;
    CHECK(txt != NULL);
    const fake_mdns_service *airplay = fake_mdns_find(&harness->mdns, "_airplay._tcp");
    if (txt != NULL && airplay != NULL) {
        char *data = NULL;
        uint64_t len = 0;
        plist_get_data_val(txt, &data, &len);
        CHECK_INT(len, airplay->txt_len);
        CHECK(len == airplay->txt_len && memcmp(data, airplay->txt, airplay->txt_len) == 0);
        free(data);
    }
    plist_free(root);
    free(body);
}

static void test_pair_pin_start(uxplay_harness *harness) {
    int status = 0;
    char *body = NULL;
    size_t body_len = 0;
    char content_type[128];
    CHECK_INT(uxplay_harness_request(harness->port,
                                     "POST /pair-pin-start RTSP/1.0\r\nCSeq: 3\r\nContent-Length: 0\r\n\r\n", NULL,
                                     0, &status, &body, &body_len, content_type, sizeof(content_type)),
              0);
    CHECK_INT(status, 200);
    free(body);
    CHECK(uxplay_harness_wait_pins(harness, 1, 10000));
    pthread_mutex_lock(&harness->lock);
    CHECK_INT(harness->pins_shown, 1);
    CHECK_INT(strlen(harness->pin), 4);
    for (const char *c = harness->pin; *c != '\0'; c++) {
        CHECK(isdigit((unsigned char)*c));
    }
    pthread_mutex_unlock(&harness->lock);
}

/*
 * lib/ calls video_flush when ANY connection closes (raop.c conn_destroy), also a short GET /info one that never
 * streamed: the engine and the video sink rely on this (a flush never ends the mirror, see ac_raop_adapter.h).
 */
static void test_every_connection_close_flushes_video(uxplay_harness *harness) {
    pthread_mutex_lock(&harness->lock);
    int before = harness->video_flushes;
    pthread_mutex_unlock(&harness->lock);
    int status = 0;
    char *body = NULL;
    size_t body_len = 0;
    char content_type[128];
    CHECK_INT(uxplay_harness_request(harness->port, "GET /info RTSP/1.0\r\nCSeq: 9\r\n\r\n", NULL, 0, &status,
                                     &body, &body_len, content_type, sizeof(content_type)),
              0);
    CHECK_INT(status, 200);
    free(body);
    CHECK(uxplay_harness_wait_flushes(harness, before + 1, 10000));
}

int main(void) {
    /* The key file lives in this test's own scratch folder (its working directory). */
    unlink("loopback-key.pem");
    uxplay_harness harness;
    if (uxplay_harness_start(&harness, 1, "loopback-key.pem") != 0) {
        uxplay_harness_stop(&harness);
        return 1;
    }
    CHECK(access("loopback-key.pem", F_OK) == 0);
    test_services_published(&harness);
    test_get_info(&harness);
    test_get_info_txt_airplay(&harness);
    test_pair_pin_start(&harness);
    test_every_connection_close_flushes_video(&harness);
    uxplay_harness_stop(&harness);
    unlink("loopback-key.pem");
    CHECK_DONE();
}
