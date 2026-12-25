/*
 * Moonie AirCast native core: saturating and checked 64-bit signed arithmetic for times.
 *
 * The sender stamps audio packets and video frames with its own times, so any of them may be crafted. Signed
 * overflow is undefined behaviour in C: every sum or difference that involves a time taken from the network goes
 * through these helpers instead of plain + and -.
 *   ac_sat_*      clamp the result to INT64_MIN..INT64_MAX. A saturated time is absurd by construction: the
 *                 callers' range checks (resync, re-anchor, "not trusted") then treat it as untrusted.
 *   ac_*_checked  report the overflow (false) instead, for callers that must refuse such a time outright.
 * Header only, no state; usable from C and C++ (GCC and Clang builtins). Also used by the Android adapters.
 */
#ifndef AIRCAST_CORE_SAT_H
#define AIRCAST_CORE_SAT_H

#include <stdbool.h>
#include <stdint.h>

/* a + b into *out; false (and *out saturated) when the exact sum does not fit. */
static inline bool ac_add64_checked(int64_t a, int64_t b, int64_t *out) {
    if (__builtin_add_overflow(a, b, out)) {
        *out = b > 0 ? INT64_MAX : INT64_MIN;
        return false;
    }
    return true;
}

/* a - b into *out; false (and *out saturated) when the exact difference does not fit. */
static inline bool ac_sub64_checked(int64_t a, int64_t b, int64_t *out) {
    if (__builtin_sub_overflow(a, b, out)) {
        *out = b < 0 ? INT64_MAX : INT64_MIN;
        return false;
    }
    return true;
}

static inline int64_t ac_sat_add64(int64_t a, int64_t b) {
    int64_t r;
    (void) ac_add64_checked(a, b, &r);
    return r;
}

static inline int64_t ac_sat_sub64(int64_t a, int64_t b) {
    int64_t r;
    (void) ac_sub64_checked(a, b, &r);
    return r;
}

/* a * b, clamped to INT64_MIN..INT64_MAX (for instance a decoder's microseconds back to nanoseconds). */
static inline int64_t ac_sat_mul64(int64_t a, int64_t b) {
    int64_t r;
    if (__builtin_mul_overflow(a, b, &r)) {
        return (a < 0) != (b < 0) ? INT64_MIN : INT64_MAX;
    }
    return r;
}

/* -a, with -INT64_MIN saturated to INT64_MAX. */
static inline int64_t ac_sat_neg64(int64_t a) {
    return a == INT64_MIN ? INT64_MAX : -a;
}

/* |a|, with |INT64_MIN| saturated to INT64_MAX. */
static inline int64_t ac_sat_abs64(int64_t a) {
    return a < 0 ? ac_sat_neg64(a) : a;
}

#endif /* AIRCAST_CORE_SAT_H */
