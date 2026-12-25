/* The PIN rules on a virtual clock: 4 digits, a new code per wrong entry (refused or asked again) and after 60 s,
 * the brake. */
#include "ac_pin.h"
#include "check.h"
#include "fakes.h"

static world g_w;

static void setup(void) {
    world_init(&g_w);
}

static void teardown(void) {
    remove_tree(g_w.dir);
}

static void codes_have_four_digits_and_cover_the_range(void) {
    setup();
    ac_pin_state s;
    ac_pin_init(&s, &g_w.rng, 0);
    bool low = false, high = false;
    for (int i = 0; i < 20000; i++) {
        ac_pin_step st = ac_pin_paired(&s, &g_w.rng, i);
        CHECK(st.code <= 9999);
        low = low || st.code < 1000; /* leading zeros are codes too (shown as 0123) */
        high = high || st.code >= 9000;
    }
    CHECK(low && high);
    teardown();
}

static void request_shows_the_code_given_to_the_lib(void) {
    setup();
    ac_pin_state s;
    ac_pin_init(&s, &g_w.rng, 0);
    uint16_t initial = s.code;
    ac_pin_step st = ac_pin_request(&s, &g_w.rng, 1000);
    CHECK_INT(st.outcome, AC_PIN_SHOW);
    CHECK(st.set_code);
    CHECK_INT(st.code, initial); /* never shown before: still fresh */
    CHECK_INT(st.wrong, 0);
    CHECK_INT(ac_pin_ms_left(&s, 1000), AC_PIN_LIFETIME_MS);
    CHECK_INT(ac_pin_ms_left(&s, 31000), 30000);
    teardown();
}

static void each_wrong_code_draws_a_new_one(void) {
    setup();
    ac_pin_state s;
    ac_pin_init(&s, &g_w.rng, 0);
    ac_pin_step first = ac_pin_request(&s, &g_w.rng, 0);
    ac_pin_step second = ac_pin_request(&s, &g_w.rng, 5000); /* asked again: the entry was wrong */
    CHECK_INT(second.outcome, AC_PIN_SHOW);
    CHECK(second.code != first.code);
    CHECK_INT(second.wrong, 1);
    CHECK(second.was_shown);
    ac_pin_step third = ac_pin_request(&s, &g_w.rng, 9000);
    CHECK_INT(third.outcome, AC_PIN_SHOW);
    CHECK(third.code != second.code);
    CHECK_INT(third.wrong, 2);
    teardown();
}

static void brake_after_three_wrong_codes_and_doubles(void) {
    setup();
    ac_pin_state s;
    ac_pin_init(&s, &g_w.rng, 0);
    int64_t t = 0;
    ac_pin_request(&s, &g_w.rng, t);
    ac_pin_request(&s, &g_w.rng, t += 1000);
    ac_pin_request(&s, &g_w.rng, t += 1000);
    ac_pin_step braked = ac_pin_request(&s, &g_w.rng, t += 1000); /* third wrong */
    CHECK_INT(braked.outcome, AC_PIN_BRAKED);
    CHECK(braked.set_code); /* the lib's code goes: no entry can succeed */
    CHECK(braked.was_shown);
    CHECK(!s.shown);
    int64_t brake_start = t;
    ac_pin_step during = ac_pin_request(&s, &g_w.rng, brake_start + AC_PIN_BRAKE_MS - 1);
    CHECK_INT(during.outcome, AC_PIN_BRAKED);
    CHECK(!during.was_shown);
    ac_pin_step after = ac_pin_request(&s, &g_w.rng, t = brake_start + AC_PIN_BRAKE_MS);
    CHECK_INT(after.outcome, AC_PIN_SHOW);
    CHECK_INT(after.wrong, 0);
    /* three more wrong codes: the brake doubles */
    ac_pin_request(&s, &g_w.rng, t += 1000);
    ac_pin_request(&s, &g_w.rng, t += 1000);
    braked = ac_pin_request(&s, &g_w.rng, t += 1000);
    CHECK_INT(braked.outcome, AC_PIN_BRAKED);
    CHECK_INT(s.brake_until_ms - t, 2 * AC_PIN_BRAKE_MS);
    teardown();
}

/*
 * A proof the lib refused is a wrong code: the code goes (off the screen and out of the lib), a new one is drawn,
 * and it counts towards the brake like a repeated request does, mixed in any order.
 */
static void refused_entry_is_a_wrong_code(void) {
    setup();
    ac_pin_state s;
    ac_pin_init(&s, &g_w.rng, 0);
    ac_pin_step shown = ac_pin_request(&s, &g_w.rng, 0);
    ac_pin_step wrong = ac_pin_wrong(&s, &g_w.rng, 1000);
    CHECK_INT(wrong.outcome, AC_PIN_WRONG);
    CHECK(wrong.set_code);
    CHECK(wrong.was_shown);
    CHECK_INT(wrong.wrong, 1);
    CHECK(!s.shown);
    CHECK(s.code != shown.code);
    ac_pin_step again = ac_pin_request(&s, &g_w.rng, 2000); /* the client asks again: not a second wrong entry */
    CHECK_INT(again.outcome, AC_PIN_SHOW);
    CHECK_INT(again.wrong, 1);
    CHECK_INT(ac_pin_request(&s, &g_w.rng, 3000).wrong, 2); /* asked again with a code shown: wrong */
    ac_pin_step braked = ac_pin_wrong(&s, &g_w.rng, 4000);   /* third wrong */
    CHECK_INT(braked.outcome, AC_PIN_BRAKED);
    CHECK(braked.set_code);
    CHECK_INT(s.brake_until_ms, 4000 + AC_PIN_BRAKE_MS);
    ac_pin_step late = ac_pin_wrong(&s, &g_w.rng, 5000); /* a proof checked while braked still counts */
    CHECK_INT(late.outcome, AC_PIN_WRONG);
    CHECK(!late.was_shown);
    teardown();
}

static void brake_is_capped(void) {
    setup();
    ac_pin_state s;
    ac_pin_init(&s, &g_w.rng, 0);
    int64_t t = 0;
    for (int round = 0; round < 10; round++) {
        t = s.brake_until_ms > t ? s.brake_until_ms : t;
        ac_pin_request(&s, &g_w.rng, t);
        ac_pin_request(&s, &g_w.rng, t += 1);
        ac_pin_request(&s, &g_w.rng, t += 1);
        CHECK_INT(ac_pin_request(&s, &g_w.rng, t += 1).outcome, AC_PIN_BRAKED);
        CHECK(s.brake_until_ms - t <= AC_PIN_BRAKE_MAX_MS);
    }
    CHECK_INT(s.brake_until_ms - t, AC_PIN_BRAKE_MAX_MS);
    teardown();
}

static void pairing_resets_wrong_and_uses_the_code_once(void) {
    setup();
    ac_pin_state s;
    ac_pin_init(&s, &g_w.rng, 0);
    ac_pin_request(&s, &g_w.rng, 0);
    ac_pin_step shown = ac_pin_request(&s, &g_w.rng, 100);
    CHECK_INT(shown.wrong, 1);
    ac_pin_step paired = ac_pin_paired(&s, &g_w.rng, 200);
    CHECK_INT(paired.outcome, AC_PIN_CLEAR);
    CHECK(paired.code != shown.code);
    CHECK_INT(paired.wrong, 0);
    CHECK_INT(s.brakes, 0);
    ac_pin_step next = ac_pin_request(&s, &g_w.rng, 300);
    CHECK_INT(next.wrong, 0);
    CHECK(next.code != shown.code);
    teardown();
}

static void code_expires_after_sixty_seconds(void) {
    setup();
    ac_pin_state s;
    ac_pin_init(&s, &g_w.rng, 0);
    ac_pin_step shown = ac_pin_request(&s, &g_w.rng, 10000);
    CHECK_INT(ac_pin_tick(&s, &g_w.rng, 10000 + AC_PIN_LIFETIME_MS - 1).outcome, AC_PIN_NONE);
    ac_pin_step expired = ac_pin_tick(&s, &g_w.rng, 10000 + AC_PIN_LIFETIME_MS);
    CHECK_INT(expired.outcome, AC_PIN_CLEAR);
    CHECK(expired.set_code);
    CHECK(expired.code != shown.code);
    CHECK_INT(ac_pin_ms_left(&s, 10000 + AC_PIN_LIFETIME_MS), 0);
    /* not a wrong code: the next request starts at 0 */
    CHECK_INT(ac_pin_request(&s, &g_w.rng, 80000).wrong, 0);
    /* a code never shown is still redrawn after its lifetime, silently */
    ac_pin_paired(&s, &g_w.rng, 90000);
    uint16_t hidden = s.code;
    ac_pin_step silent = ac_pin_tick(&s, &g_w.rng, 90000 + AC_PIN_LIFETIME_MS);
    CHECK_INT(silent.outcome, AC_PIN_NONE);
    CHECK(silent.set_code);
    CHECK(silent.code != hidden);
    teardown();
}

static void cancel_takes_the_code_away_and_is_no_wrong_entry(void) {
    setup();
    ac_pin_state s;
    ac_pin_init(&s, &g_w.rng, 0);
    ac_pin_request(&s, &g_w.rng, 0);
    ac_pin_step shown = ac_pin_request(&s, &g_w.rng, 100); /* one wrong entry so far */
    CHECK_INT(shown.wrong, 1);
    ac_pin_step cancelled = ac_pin_cancelled(&s, &g_w.rng, 200);
    CHECK_INT(cancelled.outcome, AC_PIN_CLEAR);
    CHECK(cancelled.set_code);
    CHECK(cancelled.was_shown);
    CHECK(cancelled.code != shown.code); /* the refused code never comes back */
    CHECK(!s.shown);
    CHECK_INT(ac_pin_ms_left(&s, 200), 0);
    CHECK_INT(s.wrong, 1); /* not counted, not reset */
    CHECK_INT(s.brake_until_ms, 0);
    /* nothing on screen: nothing to do, and the lib's code is left alone */
    ac_pin_step again = ac_pin_cancelled(&s, &g_w.rng, 300);
    CHECK_INT(again.outcome, AC_PIN_NONE);
    CHECK(!again.set_code);
    CHECK(!again.was_shown);
    CHECK_INT(again.code, cancelled.code);
    /* the next request shows the new code, as a request that follows no code on screen */
    ac_pin_step next = ac_pin_request(&s, &g_w.rng, 400);
    CHECK_INT(next.outcome, AC_PIN_SHOW);
    CHECK_INT(next.code, cancelled.code);
    CHECK_INT(next.wrong, 1);
    teardown();
}

/*
 * A proof the lib accepted pairs only while its code may: on screen, or past its end by less than the grace, and
 * nothing done to it since. Each other step voids it.
 */
static void a_proof_pairs_only_while_its_code_may(void) {
    setup();
    ac_pin_state s;
    ac_pin_init(&s, &g_w.rng, 0);
    CHECK(!ac_pin_may_pair(&s, 0)); /* never shown */
    ac_pin_request(&s, &g_w.rng, 0);
    CHECK(ac_pin_may_pair(&s, 0));
    CHECK(ac_pin_may_pair(&s, AC_PIN_LIFETIME_MS - 1));
    /* the end of its life (the tick clears it): a proof in flight still pairs within the grace */
    ac_pin_step st = ac_pin_tick(&s, &g_w.rng, AC_PIN_LIFETIME_MS);
    CHECK_INT(st.outcome, AC_PIN_CLEAR);
    CHECK(ac_pin_may_pair(&s, AC_PIN_LIFETIME_MS + AC_PIN_PROOF_GRACE_MS - 1));
    CHECK(!ac_pin_may_pair(&s, AC_PIN_LIFETIME_MS + AC_PIN_PROOF_GRACE_MS));
    /* a late tick does not stretch it either: the grace counts from the end of the lifetime */
    ac_pin_init(&s, &g_w.rng, 0);
    ac_pin_request(&s, &g_w.rng, 0);
    CHECK(!ac_pin_may_pair(&s, AC_PIN_LIFETIME_MS + AC_PIN_PROOF_GRACE_MS));
    teardown();
}

static void cancel_wrong_brake_and_pairing_void_the_proof(void) {
    setup();
    ac_pin_state s;
    ac_pin_init(&s, &g_w.rng, 0);
    ac_pin_request(&s, &g_w.rng, 0);
    ac_pin_cancelled(&s, &g_w.rng, 10);
    CHECK(!ac_pin_may_pair(&s, 10));

    ac_pin_request(&s, &g_w.rng, 20);
    ac_pin_tick(&s, &g_w.rng, 20 + AC_PIN_LIFETIME_MS); /* expired, within the grace */
    CHECK(ac_pin_may_pair(&s, 21 + AC_PIN_LIFETIME_MS));
    ac_pin_step st = ac_pin_cancelled(&s, &g_w.rng, 21 + AC_PIN_LIFETIME_MS); /* nothing on screen */
    CHECK_INT(st.outcome, AC_PIN_NONE);
    CHECK(!st.set_code);
    CHECK(!ac_pin_may_pair(&s, 21 + AC_PIN_LIFETIME_MS)); /* but the proof in flight is refused too */

    int64_t t = 200000;
    ac_pin_request(&s, &g_w.rng, t);
    ac_pin_wrong(&s, &g_w.rng, t);
    CHECK(!ac_pin_may_pair(&s, t));

    ac_pin_request(&s, &g_w.rng, t);
    ac_pin_paired(&s, &g_w.rng, t);
    CHECK(!ac_pin_may_pair(&s, t)); /* used once */

    ac_pin_request(&s, &g_w.rng, t);
    ac_pin_request(&s, &g_w.rng, t);
    ac_pin_request(&s, &g_w.rng, t);
    st = ac_pin_request(&s, &g_w.rng, t); /* the third wrong in a row: braked */
    CHECK_INT(st.outcome, AC_PIN_BRAKED);
    CHECK(!ac_pin_may_pair(&s, t));
    st = ac_pin_request(&s, &g_w.rng, t + 1); /* asked while braked */
    CHECK_INT(st.outcome, AC_PIN_BRAKED);
    CHECK(!ac_pin_may_pair(&s, t + 1));
    teardown();
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"codes_have_four_digits_and_cover_the_range", codes_have_four_digits_and_cover_the_range},
        {"request_shows_the_code_given_to_the_lib", request_shows_the_code_given_to_the_lib},
        {"each_wrong_code_draws_a_new_one", each_wrong_code_draws_a_new_one},
        {"brake_after_three_wrong_codes_and_doubles", brake_after_three_wrong_codes_and_doubles},
        {"refused_entry_is_a_wrong_code", refused_entry_is_a_wrong_code},
        {"brake_is_capped", brake_is_capped},
        {"pairing_resets_wrong_and_uses_the_code_once", pairing_resets_wrong_and_uses_the_code_once},
        {"code_expires_after_sixty_seconds", code_expires_after_sixty_seconds},
        {"cancel_takes_the_code_away_and_is_no_wrong_entry", cancel_takes_the_code_away_and_is_no_wrong_entry},
        {"a_proof_pairs_only_while_its_code_may", a_proof_pairs_only_while_its_code_may},
        {"cancel_wrong_brake_and_pairing_void_the_proof", cancel_wrong_brake_and_pairing_void_the_proof},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
