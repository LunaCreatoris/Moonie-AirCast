/* Moonie AirCast: a minimal UxPlay server for the lib/ tests. See uxplay_harness.h. */
#define _GNU_SOURCE /* strcasestr */
#include "uxplay_harness.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "aircast/dns_sd_shim.h"
#include "logger.h"

static const char harness_name[] = "AirCast Test";
static const char harness_hw_addr[6] = {0x02, 0x00, 0x00, (char)0xAA, (char)0xBB, (char)0xCC};
static const char harness_device_id[] = "02:00:00:AA:BB:CC";

/* ---- Fake sinks: the raop callbacks ----------------------------------------------------------------------- */

static void on_audio_process(void *cls, raop_ntp_t *ntp, audio_decode_struct *data) {
    (void)cls;
    (void)ntp;
    (void)data;
}

static void on_video_process(void *cls, raop_ntp_t *ntp, video_decode_struct *data) {
    (void)cls;
    (void)ntp;
    (void)data;
}

/* GET /info calls this one unconditionally. */
static double on_audio_set_client_volume(void *cls) {
    (void)cls;
    return 0.0;
}

static void on_display_pin(void *cls, char *pin) {
    uxplay_harness *harness = cls;
    pthread_mutex_lock(&harness->lock);
    snprintf(harness->pin, sizeof(harness->pin), "%s", pin);
    harness->pins_shown++;
    pthread_cond_broadcast(&harness->changed);
    pthread_mutex_unlock(&harness->lock);
}

static bool on_check_register(void *cls, const char *pk_str) {
    uxplay_harness *harness = cls;
    pthread_mutex_lock(&harness->lock);
    harness->check_register_calls++;
    bool known = harness->known_key[0] != '\0' && strcmp(harness->known_key, pk_str) == 0;
    pthread_mutex_unlock(&harness->lock);
    return known;
}

static void on_report_client_request(void *cls, char *deviceid, char *model, char *name, const char *pk_str,
                                     bool *admit) {
    uxplay_harness *harness = cls;
    (void)model;
    (void)name;
    pthread_mutex_lock(&harness->lock);
    harness->client_requests++;
    harness->last_request_proved = *admit;
    snprintf(harness->last_request_key, sizeof(harness->last_request_key), "%s", pk_str ? pk_str : "");
    snprintf(harness->last_request_device, sizeof(harness->last_request_device), "%s", deviceid ? deviceid : "");
    pthread_mutex_unlock(&harness->lock);
    *admit = true;
}

static void on_register_client(void *cls, const char *device_id, const char *pk_str, const char *name) {
    uxplay_harness *harness = cls;
    (void)device_id;
    (void)name;
    pthread_mutex_lock(&harness->lock);
    harness->registrations++;
    snprintf(harness->registered_key, sizeof(harness->registered_key), "%s", pk_str);
    pthread_mutex_unlock(&harness->lock);
}

static void on_pin_entry_failed(void *cls) {
    uxplay_harness *harness = cls;
    pthread_mutex_lock(&harness->lock);
    harness->pin_failures++;
    pthread_mutex_unlock(&harness->lock);
}

static void on_conn_init(void *cls) {
    uxplay_harness *harness = cls;
    pthread_mutex_lock(&harness->lock);
    harness->conn_inits++;
    pthread_mutex_unlock(&harness->lock);
}

static void on_conn_destroy(void *cls) {
    uxplay_harness *harness = cls;
    pthread_mutex_lock(&harness->lock);
    harness->conn_destroys++;
    pthread_mutex_unlock(&harness->lock);
}

static void on_video_flush(void *cls) {
    uxplay_harness *harness = cls;
    pthread_mutex_lock(&harness->lock);
    harness->video_flushes++;
    pthread_cond_broadcast(&harness->changed);
    pthread_mutex_unlock(&harness->lock);
}

/* lib/ asserts that a log callback is set before it logs anything at or above the level in use. */
static void on_log(void *cls, int level, const char *msg) {
    uxplay_harness *harness = cls;
    fprintf(stderr, "lib/ [%d] %s\n", level, msg);
    if (level <= LOGGER_ERR) {
        pthread_mutex_lock(&harness->lock);
        snprintf(harness->last_error, sizeof(harness->last_error), "%s", msg);
        pthread_mutex_unlock(&harness->lock);
    }
}

/* ---- Server ----------------------------------------------------------------------------------------------- */

int uxplay_harness_start(uxplay_harness *harness, int pin_pw, const char *keyfile) {
    memset(harness, 0, sizeof(*harness));
    pthread_mutex_init(&harness->lock, NULL);
    pthread_cond_init(&harness->changed, NULL);
    fake_mdns_init(&harness->mdns);
    if (ac_dns_sd_bind(&harness->mdns.port) != AC_OK) {
        fprintf(stderr, "harness: cannot bind the dns_sd shim\n");
        return -1;
    }

    int error = 0;
    harness->dnssd = dnssd_init(harness_name, (int)strlen(harness_name), harness_hw_addr,
                                (int)sizeof(harness_hw_addr), &error, (unsigned char)pin_pw);
    if (harness->dnssd == NULL) {
        fprintf(stderr, "harness: dnssd_init failed (%d)\n", error);
        return -1;
    }

    raop_callbacks_t callbacks;
    memset(&callbacks, 0, sizeof(callbacks));
    callbacks.cls = harness;
    callbacks.audio_process = on_audio_process;
    callbacks.video_process = on_video_process;
    callbacks.audio_set_client_volume = on_audio_set_client_volume;
    callbacks.display_pin = on_display_pin;
    callbacks.conn_init = on_conn_init;
    callbacks.conn_destroy = on_conn_destroy;
    callbacks.video_flush = on_video_flush;
    callbacks.check_register = on_check_register;
    callbacks.report_client_request = on_report_client_request;
    callbacks.register_client = on_register_client;
    callbacks.pin_entry_failed = on_pin_entry_failed;
    harness->raop = raop_init(&callbacks);
    if (harness->raop == NULL) {
        fprintf(stderr, "harness: raop_init failed\n");
        return -1;
    }
    raop_set_log_callback(harness->raop, on_log, harness);
    raop_set_log_level(harness->raop, LOGGER_WARNING);
    if (raop_init2(harness->raop, 0, harness_device_id, keyfile) != 0) {
        fprintf(stderr, "harness: raop_init2 failed\n");
        return -1;
    }
    unsigned short tcp[2] = {0, 0};
    unsigned short udp[3] = {0, 0, 0};
    if (pin_pw) {
        raop_set_plist(harness->raop, "pin", 0); /* PIN mode, as the engine sets it: no PIN before a pair-pin-start */
    }
    raop_set_tcp_ports(harness->raop, tcp);
    raop_set_udp_ports(harness->raop, udp);
    raop_set_dnssd(harness->raop, harness->dnssd);

    unsigned short port = 0;
    if (raop_start_httpd(harness->raop, &port) < 0 || port == 0) {
        fprintf(stderr, "harness: raop_start_httpd failed\n");
        return -1;
    }
    harness->port = port;
    raop_set_port(harness->raop, port);
    if (dnssd_register_raop(harness->dnssd, port) != 0 || dnssd_register_airplay(harness->dnssd, port) != 0) {
        fprintf(stderr, "harness: mDNS registration failed\n");
        return -1;
    }
    return 0;
}

void uxplay_harness_stop(uxplay_harness *harness) {
    if (harness->raop != NULL) {
        raop_destroy(harness->raop); /* stops the HTTP server and joins its thread */
        harness->raop = NULL;
    }
    if (harness->dnssd != NULL) {
        dnssd_unregister_raop(harness->dnssd);
        dnssd_unregister_airplay(harness->dnssd);
        dnssd_destroy(harness->dnssd);
        harness->dnssd = NULL;
    }
    ac_dns_sd_bind(NULL);
    fake_mdns_destroy(&harness->mdns);
    pthread_cond_destroy(&harness->changed);
    pthread_mutex_destroy(&harness->lock);
}

/* Waits until *counter reaches count, under the harness lock; false after timeout_ms. */
static bool wait_count(uxplay_harness *harness, const int *counter, int count, int timeout_ms) {
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += timeout_ms / 1000;
    deadline.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&harness->lock);
    while (*counter < count) {
        if (pthread_cond_timedwait(&harness->changed, &harness->lock, &deadline) == ETIMEDOUT) {
            break;
        }
    }
    bool reached = *counter >= count;
    pthread_mutex_unlock(&harness->lock);
    return reached;
}

bool uxplay_harness_wait_pins(uxplay_harness *harness, int count, int timeout_ms) {
    return wait_count(harness, &harness->pins_shown, count, timeout_ms);
}

bool uxplay_harness_wait_flushes(uxplay_harness *harness, int count, int timeout_ms) {
    return wait_count(harness, &harness->video_flushes, count, timeout_ms);
}

/* ---- Client ----------------------------------------------------------------------------------------------- */

static int send_all(int fd, const void *data, size_t len) {
    const char *at = data;
    while (len > 0) {
        ssize_t sent = send(fd, at, len, 0);
        if (sent <= 0) {
            return -1;
        }
        at += sent;
        len -= (size_t)sent;
    }
    return 0;
}

int uxplay_harness_connect(unsigned short port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    struct timeval timeout = {10, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

bool uxplay_harness_source_available(const char *source) {
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    if (inet_pton(AF_INET, source, &addr.sin_addr) != 1) {
        return false;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return false;
    }
    bool ok = bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0;
    close(fd);
    return ok;
}

int uxplay_harness_exchange(int fd, const char *request_head, const void *body, size_t body_len, int *status,
                            char **body_out, size_t *body_out_len, char *content_type, size_t content_type_size) {
    *body_out = NULL;
    *body_out_len = 0;
    if (content_type_size > 0) {
        content_type[0] = '\0';
    }
    if (send_all(fd, request_head, strlen(request_head)) != 0 ||
        (body_len > 0 && send_all(fd, body, body_len) != 0)) {
        return -1;
    }

    size_t capacity = 65536;
    char *buffer = malloc(capacity + 1);
    size_t len = 0;
    size_t header_end = 0;
    size_t content_length = 0;
    int result = -1;
    while (buffer != NULL) {
        if (len == capacity) {
            break;
        }
        ssize_t got = recv(fd, buffer + len, capacity - len, 0);
        if (got <= 0) {
            break;
        }
        len += (size_t)got;
        buffer[len] = '\0';
        if (header_end == 0) {
            char *end = strstr(buffer, "\r\n\r\n");
            if (end == NULL) {
                continue;
            }
            header_end = (size_t)(end - buffer) + 4;
            *end = '\0';
            const char *length = strcasestr(buffer, "\r\nContent-Length:");
            content_length = length ? (size_t)strtoul(length + 17, NULL, 10) : 0;
            const char *type = strcasestr(buffer, "\r\nContent-Type:");
            if (type != NULL && content_type_size > 0) {
                type += 15;
                while (*type == ' ') type++;
                size_t n = strcspn(type, "\r");
                if (n >= content_type_size) n = content_type_size - 1;
                memcpy(content_type, type, n);
                content_type[n] = '\0';
            }
            if (sscanf(buffer, "%*s %d", status) != 1) {
                break;
            }
        }
        if (header_end != 0 && len >= header_end + content_length) {
            *body_out = malloc(content_length + 1);
            if (*body_out != NULL) {
                memcpy(*body_out, buffer + header_end, content_length);
                (*body_out)[content_length] = '\0';
                *body_out_len = content_length;
                result = 0;
            }
            break;
        }
    }
    free(buffer);
    return result;
}

int uxplay_harness_request(unsigned short port, const char *request_head, const void *body, size_t body_len,
                           int *status, char **body_out, size_t *body_out_len, char *content_type,
                           size_t content_type_size) {
    *body_out = NULL;
    *body_out_len = 0;
    if (content_type_size > 0) {
        content_type[0] = '\0';
    }
    int fd = uxplay_harness_connect(port);
    if (fd < 0) {
        return -1;
    }
    int result = uxplay_harness_exchange(fd, request_head, body, body_len, status, body_out, body_out_len,
                                         content_type, content_type_size);
    close(fd);
    return result;
}
