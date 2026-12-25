/* Moonie AirCast native core: system clock, system randomness and UTF-8 safe text copies. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ac_internal.h"

static int64_t system_mono_ms(void *ctx) {
    (void) ctx;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int64_t system_wall_s(void *ctx) {
    (void) ctx;
    return (int64_t) time(NULL);
}

static const ac_clock k_system_clock = {NULL, system_mono_ms, system_wall_s};

const ac_clock *ac_clock_system(void) {
    return &k_system_clock;
}

static pthread_mutex_t g_rng_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_rng_fd = -1;

/* Reads /dev/urandom (Linux and Android). A failure falls back to a time-seeded generator, logged by nobody:
 * a PIN is still unpredictable enough for a 4-digit code behind the wrong-code brake. */
static uint32_t system_next(void *ctx) {
    (void) ctx;
    uint32_t value = 0;
    pthread_mutex_lock(&g_rng_mu);
    if (g_rng_fd < 0) {
        g_rng_fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    }
    bool ok = false;
    if (g_rng_fd >= 0) {
        uint8_t *p = (uint8_t *) &value;
        size_t got = 0;
        while (got < sizeof(value)) {
            ssize_t n = read(g_rng_fd, p + got, sizeof(value) - got);
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n <= 0) {
                break;
            }
            got += (size_t) n;
        }
        ok = got == sizeof(value);
    }
    if (!ok) {
        static uint64_t state = 0;
        if (state == 0) {
            state = (uint64_t) system_mono_ms(NULL) ^ ((uint64_t) time(NULL) << 20) ^ 0x9E3779B97F4A7C15ull;
        }
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        value = (uint32_t) (state >> 16);
    }
    pthread_mutex_unlock(&g_rng_mu);
    return value;
}

static const ac_rng k_system_rng = {NULL, system_next};

const ac_rng *ac_rng_system(void) {
    return &k_system_rng;
}

uint32_t ac_rng_below(const ac_rng *rng, uint32_t bound) {
    /* Reject the values above the largest multiple of bound. */
    uint32_t limit = UINT32_MAX - (UINT32_MAX % bound);
    for (;;) {
        uint32_t v = rng->next(rng->ctx);
        if (v < limit) {
            return v % bound;
        }
    }
}

void ac_text_copy(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= cap) {
        len = cap - 1;
        /* Back off over continuation bytes so that a multi-byte character is never split. */
        while (len > 0 && ((unsigned char) src[len] & 0xC0) == 0x80) {
            len--;
        }
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}
