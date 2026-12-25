/* Moonie AirCast native core tests: a minimal check harness. A failed check prints its place and exits 1. */
#ifndef AIRCAST_TESTS_CHECK_H
#define AIRCAST_TESTS_CHECK_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                                                          \
    do {                                                                                                     \
        if (!(cond)) {                                                                                       \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);                         \
            exit(1);                                                                                         \
        }                                                                                                    \
    } while (0)

#define CHECK_INT(actual, expected)                                                                          \
    do {                                                                                                     \
        long long a_ = (long long) (actual), e_ = (long long) (expected);                                    \
        if (a_ != e_) {                                                                                      \
            fprintf(stderr, "%s:%d: %s is %lld, expected %lld\n", __FILE__, __LINE__, #actual, a_, e_);      \
            exit(1);                                                                                         \
        }                                                                                                    \
    } while (0)

#define CHECK_STR(actual, expected)                                                                          \
    do {                                                                                                     \
        const char *a_ = (actual), *e_ = (expected);                                                         \
        if (strcmp(a_, e_) != 0) {                                                                           \
            fprintf(stderr, "%s:%d: %s is \"%s\", expected \"%s\"\n", __FILE__, __LINE__, #actual, a_, e_);  \
            exit(1);                                                                                         \
        }                                                                                                    \
    } while (0)

/*
 * A case that cannot run on this host says why and returns: SKIP_CASE("reason"). run_cases then exits with
 * CHECK_SKIP_CODE, which CTest reports as skipped (SKIP_RETURN_CODE), never as passed or failed.
 */
#define CHECK_SKIP_CODE 77

static inline int *check_skipped_flag(void) {
    static int skipped;
    return &skipped;
}

#define SKIP_CASE(reason)                                                                                    \
    do {                                                                                                     \
        fprintf(stderr, "skipped: %s\n", reason);                                                            \
        *check_skipped_flag() = 1;                                                                           \
        return;                                                                                              \
    } while (0)

typedef struct test_case {
    const char *name;
    void (*fn)(void);
} test_case;

/* Runs every case, or only the one named by argv[1]. */
static inline int run_cases(const test_case *cases, int argc, char **argv) {
    int ran = 0;
    for (const test_case *c = cases; c->name; c++) {
        if (argc > 1 && strcmp(argv[1], c->name) != 0) {
            continue;
        }
        fprintf(stderr, "== %s\n", c->name);
        c->fn();
        ran++;
    }
    if (ran == 0) {
        fprintf(stderr, "no test case named %s\n", argc > 1 ? argv[1] : "(none)");
        return 1;
    }
    if (*check_skipped_flag()) {
        fprintf(stderr, "%d case(s) ran, at least one skipped\n", ran);
        return CHECK_SKIP_CODE;
    }
    fprintf(stderr, "%d case(s) passed\n", ran);
    return 0;
}

#endif /* AIRCAST_TESTS_CHECK_H */
