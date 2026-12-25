/*
 * Moonie AirCast native core: the protocol backend over UxPlay's lib/ (raop_* and dnssd_*).
 *
 * The dns_sd shim publishes through the engine's own mDNS port (ac_core_mdns_port), bound with ac_dns_sd_bind for
 * as long as the backend runs (one engine per process). Startup follows UxPlay's start_dnssd and
 * start_raop_server: dnssd_init, raop_init, raop_init2, display plist, ports, raop_set_dnssd, raop_start_httpd,
 * raop_set_port, then the RAOP and AirPlay services. Shutdown: raop_destroy, unregister, dnssd_destroy, unbind.
 * No video a client sends is received: features bits 0 (video) and 4 (HTTP Live Streams), which UxPlay's -hls
 * option sets, stay cleared, and lib/ ignores the AirPlay video requests (raop_set_plist "hls" 0): raop.c
 * conn_request drops a request with no CSeq, and native/patches 0012 every HTTP/1.1 one, CSeq or not, so a sender
 * keeps mirroring its screen (tests/core/test_no_sent_video.c).
 */
#include <stdlib.h>
#include <string.h>

#include "ac_internal.h"
#include "ac_raop_adapter.h"
#include "aircast/dns_sd_shim.h"
#include "dnssd.h"
#include "raop.h"

/* UxPlay features bit 42: Supports Screen Multi Codec (H.265). */
#define FEATURE_SCREEN_MULTI_CODEC 42
/* UxPlay features bits 0 (Video) and 4 (VideoHTTPLiveStreams), set by its -hls option (uxplay.cpp): always off. */
#define FEATURE_VIDEO 0
#define FEATURE_VIDEO_HLS 4

typedef struct uxplay_handle {
    raop_t *raop;
    dnssd_t *dnssd;
    unsigned short raop_port;
    unsigned char pin_pw;
    char hw_addr[6];
} uxplay_handle;

static int parse_mac(const char *id, char out[6]) {
    for (int i = 0; i < 6; i++) {
        unsigned v = 0;
        for (int j = 0; j < 2; j++) {
            char c = id[i * 3 + j];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (unsigned) (c - '0');
            else if (c >= 'a' && c <= 'f') v |= (unsigned) (c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (unsigned) (c - 'A' + 10);
            else return -1;
        }
        out[i] = (char) v;
    }
    return 0;
}

static void log_cb(void *cls, int level, const char *msg) {
    ac_core_log(cls, ac_raop_log_level(level), msg);
}

static int to_raop_log_level(int32_t level) {
    switch (level) {
    case AC_LOG_ERROR: return LOGGER_ERR;
    case AC_LOG_WARN: return LOGGER_WARNING;
    case AC_LOG_INFO: return LOGGER_INFO;
    default: return LOGGER_DEBUG;
    }
}

static void destroy_handle(uxplay_handle *h) {
    if (h->raop) {
        raop_destroy(h->raop);
    }
    if (h->dnssd) {
        dnssd_unregister_raop(h->dnssd);
        dnssd_unregister_airplay(h->dnssd);
        dnssd_destroy(h->dnssd);
    }
    ac_dns_sd_bind(NULL);
    free(h);
}

static int register_services(uxplay_handle *h) {
    if (dnssd_register_raop(h->dnssd, h->raop_port) != 0) {
        return AC_ERR_NETWORK;
    }
    if (dnssd_register_airplay(h->dnssd, h->raop_port) != 0) {
        return AC_ERR_NETWORK;
    }
    return AC_OK;
}

static int ux_start(void *ctx, ac_engine *engine, const ac_backend_params *p, void **handle, uint16_t *http_port) {
    (void) ctx;
    const ac_config *c = p->config;
    uxplay_handle *h = calloc(1, sizeof(*h));
    if (!h) {
        return AC_ERR_NOMEM;
    }
    if (parse_mac(c->device_id, h->hw_addr) != 0) {
        free(h);
        return AC_ERR_INVALID;
    }
    if (ac_dns_sd_bind(ac_core_mdns_port(engine)) != AC_OK) {
        free(h);
        return AC_ERR_INVALID;
    }
    int err = 0;
    h->pin_pw = p->pin_code >= 0 ? 1 : 0; /* UxPlay pin_pw 1: PIN pairing on first access */
    h->dnssd = dnssd_init(c->name, (int) strlen(c->name), h->hw_addr, (int) sizeof(h->hw_addr), &err, h->pin_pw);
    if (err || !h->dnssd) {
        h->dnssd = NULL;
        destroy_handle(h);
        return AC_ERR_NETWORK;
    }
    dnssd_set_airplay_features(h->dnssd, FEATURE_SCREEN_MULTI_CODEC, c->h265 ? 1 : 0);
    dnssd_set_airplay_features(h->dnssd, FEATURE_VIDEO, 0);
    dnssd_set_airplay_features(h->dnssd, FEATURE_VIDEO_HLS, 0);

    raop_callbacks_t cbs;
    ac_raop_fill_callbacks(&cbs, engine);
    h->raop = raop_init(&cbs);
    if (!h->raop) {
        destroy_handle(h);
        return AC_ERR_NOMEM;
    }
    raop_set_log_callback(h->raop, log_cb, engine);
    raop_set_log_level(h->raop, to_raop_log_level(c->log_level));
    if (raop_init2(h->raop, c->takeover ? 1 : 0, c->device_id, c->keyfile_path) != 0) {
        /* raop_init2 failed before owning anything but the raop struct (UxPlay frees it the same way). */
        free(h->raop);
        h->raop = NULL;
        destroy_handle(h);
        return AC_ERR_IO;
    }
    raop_set_plist(h->raop, "width", (int) c->max_w);
    raop_set_plist(h->raop, "height", (int) c->max_h);
    raop_set_plist(h->raop, "refreshRate", (int) c->max_fps);
    raop_set_plist(h->raop, "maxFPS", (int) c->max_fps);
    if (p->pin_code >= 0) {
        raop_set_plist(h->raop, "pin", 0); /* PIN mode, and no code until the engine shows one */
    }
    raop_set_plist(h->raop, "hls", 0);
    unsigned short tcp[3] = {c->ports[AC_PORT_TCP_0], c->ports[AC_PORT_TCP_1], c->ports[AC_PORT_TCP_2]};
    unsigned short udp[3] = {c->ports[AC_PORT_UDP_0], c->ports[AC_PORT_UDP_1], c->ports[AC_PORT_UDP_2]};
    raop_set_tcp_ports(h->raop, tcp);
    raop_set_udp_ports(h->raop, udp);
    raop_set_dnssd(h->raop, h->dnssd);
    h->raop_port = raop_get_port(h->raop);
    if (raop_start_httpd(h->raop, &h->raop_port) < 0) {
        destroy_handle(h);
        return AC_ERR_NETWORK;
    }
    raop_set_port(h->raop, h->raop_port);
    int rc = register_services(h);
    if (rc != AC_OK) {
        destroy_handle(h);
        return rc;
    }
    *handle = h;
    *http_port = h->raop_port;
    return AC_OK;
}

static void ux_stop(void *ctx, void *handle) {
    (void) ctx;
    if (handle) {
        destroy_handle(handle);
    }
}

static void ux_set_pin(void *ctx, void *handle, uint16_t code) {
    (void) ctx;
    uxplay_handle *h = handle;
    if (h && h->raop) {
        /* > 9999: the lib uses this code, not its own; 0: no code (pair-setup-pin answers 403) */
        raop_set_plist(h->raop, "pin", code <= 9999 ? 10000 + (int) code : 0);
    }
}

static void ux_disconnect(void *ctx, void *handle) {
    (void) ctx;
    uxplay_handle *h = handle;
    if (h && h->raop) {
        raop_remove_known_connections(h->raop);
    }
}

static int ux_republish(void *ctx, void *handle, const char *name) {
    (void) ctx;
    uxplay_handle *h = handle;
    if (!h || !h->dnssd) {
        return AC_ERR_STATE;
    }
    /* dnssd keeps the name from dnssd_init: a new name needs a new dnssd. */
    int err = 0;
    uint64_t features = dnssd_get_airplay_features(h->dnssd);
    dnssd_t *fresh = dnssd_init(name, (int) strlen(name), h->hw_addr, (int) sizeof(h->hw_addr), &err, h->pin_pw);
    if (err || !fresh) {
        return AC_ERR_NETWORK;
    }
    for (int bit = 0; bit < 64; bit++) {
        dnssd_set_airplay_features(fresh, bit, (int) ((features >> bit) & 1u));
    }
    dnssd_unregister_raop(h->dnssd);
    dnssd_unregister_airplay(h->dnssd);
    raop_set_dnssd(h->raop, fresh);
    dnssd_destroy(h->dnssd);
    h->dnssd = fresh;
    return register_services(h);
}

static const ac_backend k_uxplay = {NULL, ux_start, ux_stop, ux_set_pin, ux_disconnect, ux_republish};

const ac_backend *ac_backend_default(void) {
    return &k_uxplay;
}
