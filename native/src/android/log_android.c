/* Logging to logcat; see log_android.h. */
#include "log_android.h"

#include <ctype.h>
#include <stdatomic.h>
#include <stdbool.h>

#include <android/log.h>
#include <sys/system_properties.h>

#include "aircast/aircast.h"

static atomic_int g_level = AC_LOG_INFO;

static int32_t clamp_level(int32_t level) {
    if (level < AC_LOG_ERROR) {
        return AC_LOG_ERROR;
    }
    if (level > AC_LOG_DEBUG) {
        return AC_LOG_DEBUG;
    }
    return level;
}

void ac_android_log_set_level(int32_t level) {
    atomic_store(&g_level, clamp_level(level));
}

int32_t ac_android_log_level(void) {
    return atomic_load(&g_level);
}

static bool same_word(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != *b) {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

int32_t ac_android_log_parse_level(const char *text) {
    static const char *const names[] = {"error", "warn", "info", "debug"};
    if (!text || !text[0]) {
        return -1;
    }
    if (text[0] >= '0' && text[0] <= '3' && text[1] == '\0') {
        return text[0] - '0';
    }
    for (int32_t i = 0; i < (int32_t)(sizeof names / sizeof names[0]); i++) {
        if (same_word(text, names[i])) {
            return i;
        }
    }
    return -1;
}

int32_t ac_android_log_effective_level(int32_t requested) {
    char value[PROP_VALUE_MAX];
    value[0] = '\0';
    __system_property_get(AC_ANDROID_LOG_PROPERTY, value);
    int32_t forced = ac_android_log_parse_level(value);
    return forced >= 0 ? forced : clamp_level(requested);
}

void ac_android_log_backend_line(int32_t level, const char *message) {
    if (message) {
        ac_android_log(level, "uxplay: %s", message);
    }
}

static int priority(int32_t level) {
    switch (clamp_level(level)) {
    case AC_LOG_ERROR:
        return ANDROID_LOG_ERROR;
    case AC_LOG_WARN:
        return ANDROID_LOG_WARN;
    case AC_LOG_INFO:
        return ANDROID_LOG_INFO;
    default:
        return ANDROID_LOG_DEBUG;
    }
}

void ac_android_vlog(int32_t level, const char *fmt, va_list ap) {
    if (clamp_level(level) > atomic_load(&g_level)) {
        return;
    }
    __android_log_vprint(priority(level), AC_ANDROID_LOG_TAG, fmt, ap);
}

void ac_android_log(int32_t level, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    ac_android_vlog(level, fmt, ap);
    va_end(ap);
}
