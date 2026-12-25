/* Saturating and checked 64-bit time arithmetic (ac_sat.h): exact inside the range, clamped at both ends. */
#include <stdint.h>

#include "ac_sat.h"
#include "check.h"

static void add_exact_and_saturated(void) {
    CHECK_INT(ac_sat_add64(2, 3), 5);
    CHECK_INT(ac_sat_add64(-2, -3), -5);
    CHECK_INT(ac_sat_add64(INT64_MAX - 1, 1), INT64_MAX);
    CHECK_INT(ac_sat_add64(INT64_MAX, 1), INT64_MAX);
    CHECK_INT(ac_sat_add64(INT64_MAX, INT64_MAX), INT64_MAX);
    CHECK_INT(ac_sat_add64(INT64_MIN + 1, -1), INT64_MIN);
    CHECK_INT(ac_sat_add64(INT64_MIN, -1), INT64_MIN);
    CHECK_INT(ac_sat_add64(INT64_MIN, INT64_MIN), INT64_MIN);
    CHECK_INT(ac_sat_add64(INT64_MIN, INT64_MAX), -1);
    int64_t r = 0;
    CHECK(ac_add64_checked(INT64_MAX - 5, 5, &r));
    CHECK_INT(r, INT64_MAX);
    CHECK(!ac_add64_checked(INT64_MAX - 5, 6, &r));
    CHECK_INT(r, INT64_MAX);
    CHECK(!ac_add64_checked(INT64_MIN + 5, -6, &r));
    CHECK_INT(r, INT64_MIN);
}

static void sub_exact_and_saturated(void) {
    CHECK_INT(ac_sat_sub64(2, 3), -1);
    CHECK_INT(ac_sat_sub64(0, INT64_MAX), -INT64_MAX);
    CHECK_INT(ac_sat_sub64(0, INT64_MIN), INT64_MAX);
    CHECK_INT(ac_sat_sub64(-1, INT64_MIN), INT64_MAX);
    CHECK_INT(ac_sat_sub64(-2, INT64_MAX), INT64_MIN);
    CHECK_INT(ac_sat_sub64(INT64_MIN, 1), INT64_MIN);
    CHECK_INT(ac_sat_sub64(INT64_MAX, -1), INT64_MAX);
    CHECK_INT(ac_sat_sub64(INT64_MAX, INT64_MIN), INT64_MAX);
    CHECK_INT(ac_sat_sub64(INT64_MIN, INT64_MAX), INT64_MIN);
    CHECK_INT(ac_sat_sub64(INT64_MIN, INT64_MIN), 0);
    int64_t r = 0;
    CHECK(ac_sub64_checked(-1, INT64_MAX, &r));
    CHECK_INT(r, INT64_MIN);
    CHECK(!ac_sub64_checked(-2, INT64_MAX, &r));
    CHECK_INT(r, INT64_MIN);
    CHECK(!ac_sub64_checked(1, INT64_MIN, &r));
    CHECK_INT(r, INT64_MAX);
}

static void mul_exact_and_saturated(void) {
    CHECK_INT(ac_sat_mul64(-7, 1000), -7000);
    CHECK_INT(ac_sat_mul64(INT64_MAX / 1000, 1000), INT64_MAX / 1000 * 1000);
    CHECK_INT(ac_sat_mul64(INT64_MAX / 1000 + 1, 1000), INT64_MAX);
    CHECK_INT(ac_sat_mul64(INT64_MIN / 1000 - 1, 1000), INT64_MIN);
    CHECK_INT(ac_sat_mul64(INT64_MIN, -1), INT64_MAX);
    CHECK_INT(ac_sat_mul64(INT64_MIN, 1), INT64_MIN);
    CHECK_INT(ac_sat_mul64(INT64_MAX, -2), INT64_MIN);
    CHECK_INT(ac_sat_mul64(INT64_MIN, 0), 0);
}

static void neg_and_abs(void) {
    CHECK_INT(ac_sat_neg64(5), -5);
    CHECK_INT(ac_sat_neg64(INT64_MAX), -INT64_MAX);
    CHECK_INT(ac_sat_neg64(INT64_MIN), INT64_MAX);
    CHECK_INT(ac_sat_neg64(INT64_MIN + 1), INT64_MAX);
    CHECK_INT(ac_sat_abs64(-5), 5);
    CHECK_INT(ac_sat_abs64(0), 0);
    CHECK_INT(ac_sat_abs64(INT64_MIN), INT64_MAX);
    CHECK_INT(ac_sat_abs64(INT64_MAX), INT64_MAX);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"add_exact_and_saturated", add_exact_and_saturated},
        {"sub_exact_and_saturated", sub_exact_and_saturated},
        {"mul_exact_and_saturated", mul_exact_and_saturated},
        {"neg_and_abs", neg_and_abs},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
