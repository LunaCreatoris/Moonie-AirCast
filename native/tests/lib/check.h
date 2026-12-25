/*
 * Moonie AirCast: a few check macros for the native lib/ tests. A failed check prints where it failed and marks
 * the test as failed; the test goes on, so one run reports every failure. CHECK_DONE() ends main.
 */
#ifndef AIRCAST_TESTS_LIB_CHECK_H
#define AIRCAST_TESTS_LIB_CHECK_H

#include <stdio.h>
#include <string.h>

static int check_failures;

#define CHECK(cond)                                                                                 \
    do {                                                                                            \
        if (!(cond)) {                                                                              \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond);                \
            check_failures++;                                                                       \
        }                                                                                           \
    } while (0)

#define CHECK_INT(actual, expected)                                                                 \
    do {                                                                                            \
        long long check_a_ = (long long)(actual);                                                   \
        long long check_e_ = (long long)(expected);                                                 \
        if (check_a_ != check_e_) {                                                                 \
            fprintf(stderr, "%s:%d: %s is %lld, expected %lld\n", __FILE__, __LINE__, #actual,      \
                    check_a_, check_e_);                                                            \
            check_failures++;                                                                       \
        }                                                                                           \
    } while (0)

#define CHECK_STR(actual, expected)                                                                 \
    do {                                                                                            \
        const char *check_a_ = (actual);                                                            \
        const char *check_e_ = (expected);                                                          \
        if (check_a_ == NULL || strcmp(check_a_, check_e_) != 0) {                                  \
            fprintf(stderr, "%s:%d: %s is \"%s\", expected \"%s\"\n", __FILE__, __LINE__, #actual,  \
                    check_a_ ? check_a_ : "(null)", check_e_);                                      \
            check_failures++;                                                                       \
        }                                                                                           \
    } while (0)

#define CHECK_DONE()                                                                                \
    do {                                                                                            \
        if (check_failures) {                                                                       \
            fprintf(stderr, "%d check(s) failed\n", check_failures);                                \
            return 1;                                                                               \
        }                                                                                           \
        return 0;                                                                                   \
    } while (0)

#endif /* AIRCAST_TESTS_LIB_CHECK_H */
