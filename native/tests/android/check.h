/*
 * Minimal test harness for the Android adapter tests. Each test binary holds a table of named cases; CTest runs
 * one case per process (`test_x <case>`), so cases are isolated and run in parallel. With no argument, a binary
 * runs every case in turn.
 */
#ifndef AIRCAST_TESTS_ANDROID_CHECK_H
#define AIRCAST_TESTS_ANDROID_CHECK_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct test_case {
    const char *name;
    void (*run)(void);
} test_case;

/* Called before exiting on a failure (for example to dump the fake NDK call log); may be NULL. */
extern void (*check_on_failure)(void);

#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);   \
            if (check_on_failure) {                                                    \
                check_on_failure();                                                    \
            }                                                                          \
            exit(1);                                                                   \
        }                                                                              \
    } while (0)

#define CHECK_EQ_INT(a, b)                                                                                  \
    do {                                                                                                    \
        long long check_a_ = (long long)(a);                                                                \
        long long check_b_ = (long long)(b);                                                                \
        if (check_a_ != check_b_) {                                                                         \
            fprintf(stderr, "%s:%d: CHECK failed: %s == %s (%lld != %lld)\n", __FILE__, __LINE__, #a, #b,   \
                    check_a_, check_b_);                                                                    \
            if (check_on_failure) {                                                                         \
                check_on_failure();                                                                         \
            }                                                                                               \
            exit(1);                                                                                        \
        }                                                                                                   \
    } while (0)

#define CHECK_EQ_STR(a, b)                                                                              \
    do {                                                                                                \
        const char *check_a_ = (a);                                                                     \
        const char *check_b_ = (b);                                                                     \
        if (strcmp(check_a_, check_b_) != 0) {                                                          \
            fprintf(stderr, "%s:%d: CHECK failed: %s == %s (\"%s\" != \"%s\")\n", __FILE__, __LINE__, #a, \
                    #b, check_a_, check_b_);                                                            \
            if (check_on_failure) {                                                                     \
                check_on_failure();                                                                     \
            }                                                                                           \
            exit(1);                                                                                    \
        }                                                                                               \
    } while (0)

/* Defines main() over a table of cases. */
#define CHECK_MAIN(cases)                                                                     \
    void (*check_on_failure)(void);                                                           \
    int main(int argc, char **argv) {                                                         \
        size_t n = sizeof(cases) / sizeof((cases)[0]);                                        \
        int ran = 0;                                                                          \
        for (size_t i = 0; i < n; i++) {                                                      \
            if (argc < 2 || strcmp(argv[1], (cases)[i].name) == 0) {                          \
                (cases)[i].run();                                                             \
                ran++;                                                                        \
            }                                                                                 \
        }                                                                                     \
        if (ran == 0) {                                                                       \
            fprintf(stderr, "no test case named %s\n", argc > 1 ? argv[1] : "(none)");        \
            return 2;                                                                         \
        }                                                                                     \
        return 0;                                                                             \
    }

#endif
