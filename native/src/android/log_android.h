/*
 * Logging for the Android adapters and the JNI bridge: writes to logcat under the tag "aircast", dropping
 * messages above the level set (ac_log_level values from aircast.h).
 */
#ifndef AIRCAST_ANDROID_LOG_ANDROID_H
#define AIRCAST_ANDROID_LOG_ANDROID_H

#include <stdarg.h>
#include <stdint.h>

#define AC_ANDROID_LOG_TAG "aircast"

/*
 * System property that overrides the log level at engine start, without a rebuild:
 *   adb shell setprop debug.aircast.log debug   (then restart the receiver)
 * Values: error, warn, info, debug (any case) or 0..3. Unset, empty or unknown: the level the app asked for.
 */
#define AC_ANDROID_LOG_PROPERTY "debug.aircast.log"

/* Sets the most verbose level written (default AC_LOG_INFO). Out-of-range values are clamped. */
void ac_android_log_set_level(int32_t level);
int32_t ac_android_log_level(void);

/* The ac_log_level named by text (see AC_ANDROID_LOG_PROPERTY), or -1 for NULL, empty or unknown text. */
int32_t ac_android_log_parse_level(const char *text);

/* The level to run at: AC_ANDROID_LOG_PROPERTY when it holds a valid level, else requested (clamped). */
int32_t ac_android_log_effective_level(int32_t requested);

/* Writes one line of the protocol backend (UxPlay) with an "uxplay: " prefix; an ac_core_log_handler. */
void ac_android_log_backend_line(int32_t level, const char *message);

/* Writes one message at an ac_log_level. Thread-safe. */
void ac_android_log(int32_t level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void ac_android_vlog(int32_t level, const char *fmt, va_list ap) __attribute__((format(printf, 2, 0)));

#endif
