/*
 * Moonie AirCast breaker, round 3: the 8 MiB request body cap native/patches 0010 put in lib/http_request.c
 * (on_body), against chunked bodies and pipelined requests. httpd reads a connection 1024 bytes at a time and
 * feeds every byte of a read to the same http_request_t. A failing case is a reproduction of a hole; a
 * "Pin (passes)" case records an angle that found nothing.
 */
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "http_request.h"

#define MIB (1024 * 1024)

/* Feeds a chunked POST of body_len bytes in chunks of chunk_len bytes, then the last chunk. */
static http_request_t *post_chunked(size_t body_len, size_t chunk_len) {
    http_request_t *request = http_request_init();
    CHECK(request != NULL);
    const char head[] = "POST /action HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n";
    http_request_add_data(request, head, (int) strlen(head));
    static char piece[64 * 1024 + 32];
    for (size_t sent = 0; sent < body_len && !http_request_has_error(request);) {
        size_t len = body_len - sent < chunk_len ? body_len - sent : chunk_len;
        int n = snprintf(piece, sizeof(piece), "%zx\r\n", len);
        memset(piece + n, 'x', len);
        memcpy(piece + n + len, "\r\n", 2);
        http_request_add_data(request, piece, (int) (n + len + 2));
        sent += len;
    }
    if (!http_request_has_error(request)) {
        http_request_add_data(request, "0\r\n\r\n", 5);
    }
    return request;
}

/* Pin (passes): a chunked body of exactly 8 MiB is read whole; one byte more is a parse error. */
static void chunked_body_at_the_cap(void) {
    http_request_t *request = post_chunked(8 * MIB, 64 * 1024);
    CHECK(!http_request_has_error(request));
    CHECK(http_request_is_complete(request));
    int len = 0;
    CHECK(http_request_get_data(request, &len) != NULL);
    CHECK_INT(len, 8 * MIB);
    http_request_destroy(request);

    request = post_chunked(8 * MIB + 1, 64 * 1024 - 7); /* the cap falls inside a chunk */
    CHECK(http_request_has_error(request));
    CHECK(!http_request_is_complete(request));
    http_request_destroy(request);
}

/*
 * Expected: the cap bounds one request's body. Two requests pipelined on one connection, the first with a body
 * just under the cap and the second with a small one, arrive in the same 1024-byte read; the first request is
 * complete and must be served. Observed: llhttp goes on parsing the second message into the same
 * http_request_t, and on_body adds its body to the first one's datalen (datalen is never reset at a new
 * message), so the sum passes 8 MiB: has_error, httpd closes the connection and the complete first request
 * is never answered. Low severity: pipelining was already broken upstream (the second request's bytes are folded
 * into the first one), the cap only turns it into a dropped request.
 */
static void pipelined_request_is_not_counted_in_the_first_ones_cap(void) {
    http_request_t *request = http_request_init();
    CHECK(request != NULL);
    char head[96];
    int n = snprintf(head, sizeof(head), "POST /action HTTP/1.1\r\nContent-Length: %d\r\n\r\n", 8 * MIB - 10);
    http_request_add_data(request, head, n);
    static char piece[64 * 1024];
    memset(piece, 'x', sizeof(piece));
    size_t first = 8 * MIB - 10;
    size_t sent = 0;
    /* all but the last 10 bytes of the first body */
    while (sent + sizeof(piece) <= first - 10) {
        http_request_add_data(request, piece, (int) sizeof(piece));
        sent += sizeof(piece);
    }
    http_request_add_data(request, piece, (int) (first - 10 - sent));
    /* one read: the end of the first body, then a whole second request */
    char last[128];
    memset(last, 'x', 10);
    const char second[] = "POST /action HTTP/1.1\r\nContent-Length: 20\r\n\r\nyyyyyyyyyyyyyyyyyyyy";
    memcpy(last + 10, second, strlen(second));
    http_request_add_data(request, last, (int) (10 + strlen(second)));
    CHECK(http_request_is_complete(request));
    CHECK(!http_request_has_error(request));
    http_request_destroy(request);
}

/* Runs the case named by argv[1], or every case. */
int main(int argc, char **argv) {
    bool any = argc < 2;
    if (any || !strcmp(argv[1], "chunked_body_at_the_cap")) {
        chunked_body_at_the_cap();
    }
    if (any || !strcmp(argv[1], "pipelined_request_is_not_counted_in_the_first_ones_cap")) {
        pipelined_request_is_not_counted_in_the_first_ones_cap();
    }
    CHECK_DONE();
}
