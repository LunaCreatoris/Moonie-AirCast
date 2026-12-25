/* Tests of the logcat logger (native/src/android/log_android.c) against the fake Android log. */
#include "aircast/aircast.h"
#include "check.h"
#include "fake_ndk.h"
#include "log_android.h"

static void test_priorities(void) {
    fake_reset();
    check_on_failure = fake_dump;
    ac_android_log_set_level(AC_LOG_DEBUG);
    ac_android_log(AC_LOG_ERROR, "e %d", 1);
    ac_android_log(AC_LOG_WARN, "w %s", "x");
    ac_android_log(AC_LOG_INFO, "i");
    ac_android_log(AC_LOG_DEBUG, "d");
    CHECK_EQ_STR(fake_line(0), "log 6 aircast: e 1");
    CHECK_EQ_STR(fake_line(1), "log 5 aircast: w x");
    CHECK_EQ_STR(fake_line(2), "log 4 aircast: i");
    CHECK_EQ_STR(fake_line(3), "log 3 aircast: d");
}

static void test_level_filter(void) {
    fake_reset();
    check_on_failure = fake_dump;
    CHECK_EQ_INT(ac_android_log_level(), AC_LOG_INFO); /* default */
    ac_android_log(AC_LOG_DEBUG, "hidden");
    CHECK_EQ_INT(fake_count(), 0);
    ac_android_log_set_level(AC_LOG_ERROR);
    ac_android_log(AC_LOG_WARN, "hidden");
    ac_android_log(AC_LOG_ERROR, "shown");
    CHECK_EQ_INT(fake_count(), 1);
    CHECK_EQ_STR(fake_line(0), "log 6 aircast: shown");
}

static void test_clamped(void) {
    fake_reset();
    ac_android_log_set_level(99);
    CHECK_EQ_INT(ac_android_log_level(), AC_LOG_DEBUG);
    ac_android_log_set_level(-4);
    CHECK_EQ_INT(ac_android_log_level(), AC_LOG_ERROR);
    /* Out-of-range message levels map to the nearest one. */
    ac_android_log(-1, "as error");
    CHECK_EQ_STR(fake_line(0), "log 6 aircast: as error");
    ac_android_log_set_level(AC_LOG_DEBUG);
    ac_android_log(12, "as debug");
    CHECK_EQ_STR(fake_line(1), "log 3 aircast: as debug");
}

static void test_parse_level(void) {
    CHECK_EQ_INT(ac_android_log_parse_level("error"), AC_LOG_ERROR);
    CHECK_EQ_INT(ac_android_log_parse_level("warn"), AC_LOG_WARN);
    CHECK_EQ_INT(ac_android_log_parse_level("Info"), AC_LOG_INFO);
    CHECK_EQ_INT(ac_android_log_parse_level("DEBUG"), AC_LOG_DEBUG);
    CHECK_EQ_INT(ac_android_log_parse_level("0"), AC_LOG_ERROR);
    CHECK_EQ_INT(ac_android_log_parse_level("3"), AC_LOG_DEBUG);
    CHECK_EQ_INT(ac_android_log_parse_level(NULL), -1);
    CHECK_EQ_INT(ac_android_log_parse_level(""), -1);
    CHECK_EQ_INT(ac_android_log_parse_level("4"), -1);
    CHECK_EQ_INT(ac_android_log_parse_level("33"), -1);
    CHECK_EQ_INT(ac_android_log_parse_level("debugx"), -1);
    CHECK_EQ_INT(ac_android_log_parse_level("deb"), -1);
    CHECK_EQ_INT(ac_android_log_parse_level("verbose"), -1);
}

static void test_property_overrides_level(void) {
    fake_reset();
    CHECK_EQ_INT(ac_android_log_effective_level(AC_LOG_INFO), AC_LOG_INFO); /* unset: the level asked for */
    CHECK_EQ_INT(ac_android_log_effective_level(9), AC_LOG_DEBUG);         /* clamped */
    fake_set_property(AC_ANDROID_LOG_PROPERTY, "debug");
    CHECK_EQ_INT(ac_android_log_effective_level(AC_LOG_ERROR), AC_LOG_DEBUG);
    fake_set_property(AC_ANDROID_LOG_PROPERTY, "error");
    CHECK_EQ_INT(ac_android_log_effective_level(AC_LOG_INFO), AC_LOG_ERROR);
    fake_set_property(AC_ANDROID_LOG_PROPERTY, "loud");
    CHECK_EQ_INT(ac_android_log_effective_level(AC_LOG_WARN), AC_LOG_WARN); /* unknown: ignored */
    fake_set_property(AC_ANDROID_LOG_PROPERTY, "");
    CHECK_EQ_INT(ac_android_log_effective_level(AC_LOG_INFO), AC_LOG_INFO);
}

static void test_backend_line(void) {
    fake_reset();
    check_on_failure = fake_dump;
    ac_android_log_set_level(AC_LOG_DEBUG);
    ac_android_log_backend_line(AC_LOG_DEBUG, "httpd request received, url = /info");
    ac_android_log_backend_line(AC_LOG_INFO, NULL); /* skipped */
    ac_android_log_set_level(AC_LOG_INFO);
    ac_android_log_backend_line(AC_LOG_DEBUG, "hidden");
    CHECK_EQ_INT(fake_count(), 1);
    CHECK_EQ_STR(fake_line(0), "log 3 aircast: uxplay: httpd request received, url = /info");
}

static const test_case cases[] = {
    {"priorities", test_priorities},
    {"level_filter", test_level_filter},
    {"clamped", test_clamped},
    {"parse_level", test_parse_level},
    {"property_overrides_level", test_property_overrides_level},
    {"backend_line", test_backend_line},
};

CHECK_MAIN(cases)
