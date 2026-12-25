/*
 * UxPlay's lib/http_request.c as native/patches 0010 leaves it: a request body is accepted up to 8 MiB, a longer
 * one is a parse error (the connection is then closed by httpd). Requests are read before any pairing.
 */
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "http_request.h"

#define MIB (1024 * 1024)

/* Feeds a POST with the given Content-Length and that many body bytes, in 64 KiB pieces. */
static http_request_t *post(size_t body_len) {
    http_request_t *request = http_request_init();
    CHECK(request != NULL);
    char head[160];
    int n = snprintf(head, sizeof(head), "POST /action HTTP/1.1\r\nContent-Length: %zu\r\n\r\n", body_len);
    http_request_add_data(request, head, n);
    static char piece[64 * 1024];
    memset(piece, 'x', sizeof(piece));
    for (size_t sent = 0; sent < body_len && !http_request_has_error(request);) {
        size_t len = body_len - sent < sizeof(piece) ? body_len - sent : sizeof(piece);
        http_request_add_data(request, piece, (int) len);
        sent += len;
    }
    return request;
}

static void body_up_to_the_cap_is_read(void) {
    http_request_t *request = post(8 * MIB);
    CHECK(!http_request_has_error(request));
    CHECK(http_request_is_complete(request));
    int len = 0;
    const char *data = http_request_get_data(request, &len);
    CHECK(data != NULL);
    CHECK_INT(len, 8 * MIB);
    http_request_destroy(request);
}

static void body_past_the_cap_is_an_error(void) {
    http_request_t *request = post(8 * MIB + 1);
    CHECK(http_request_has_error(request));
    CHECK(!http_request_is_complete(request));
    http_request_destroy(request);
}

static void huge_content_length_stops_at_the_cap(void) {
    /* A client announcing 2 GiB never makes the receiver hold more than the cap. */
    http_request_t *request = http_request_init();
    CHECK(request != NULL);
    const char head[] = "POST /action HTTP/1.1\r\nContent-Length: 2147483648\r\n\r\n";
    http_request_add_data(request, head, (int) strlen(head));
    static char piece[64 * 1024];
    memset(piece, 'x', sizeof(piece));
    size_t sent = 0;
    while (!http_request_has_error(request) && sent <= 16 * MIB) {
        http_request_add_data(request, piece, (int) sizeof(piece));
        sent += sizeof(piece);
    }
    CHECK(http_request_has_error(request));
    CHECK(sent <= 8 * MIB + sizeof(piece));
    http_request_destroy(request);
}

int main(void) {
    body_up_to_the_cap_is_read();
    body_past_the_cap_is_an_error();
    huge_content_length_stops_at_the_cap();
    CHECK_DONE();
}
