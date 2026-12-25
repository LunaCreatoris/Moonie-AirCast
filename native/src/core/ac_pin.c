/* Moonie AirCast native core: the PIN rules. See ac_pin.h. */
#include "ac_pin.h"

#include <string.h>

static void draw(ac_pin_state *s, const ac_rng *rng, int64_t now_ms) {
    uint16_t previous = s->code;
    uint16_t code;
    do {
        code = (uint16_t) ac_rng_below(rng, 10000);
    } while (code == previous && s->drawn_at_ms >= 0); /* a new code is always a different one */
    s->code = code;
    s->drawn_at_ms = now_ms;
}

void ac_pin_init(ac_pin_state *s, const ac_rng *rng, int64_t now_ms) {
    memset(s, 0, sizeof(*s));
    s->drawn_at_ms = -1;
    draw(s, rng, now_ms);
}

static ac_pin_step step(ac_pin_outcome outcome, bool set_code, const ac_pin_state *s, bool was_shown) {
    ac_pin_step st = {outcome, set_code, s->code, s->wrong, was_shown};
    return st;
}

static int64_t brake_length(uint32_t brakes) {
    int64_t ms = AC_PIN_BRAKE_MS;
    for (uint32_t i = 0; i < brakes && ms < AC_PIN_BRAKE_MAX_MS; i++) {
        ms *= 2;
    }
    return ms > AC_PIN_BRAKE_MAX_MS ? AC_PIN_BRAKE_MAX_MS : ms;
}

/* One wrong code: count it, draw a new code, brake when there were too many. Returns true when braked. */
static bool count_wrong(ac_pin_state *s, const ac_rng *rng, int64_t now_ms) {
    s->wrong++;
    s->shown = false;
    s->pair_until_ms = 0;
    draw(s, rng, now_ms);
    if (s->wrong >= AC_PIN_BRAKE_AFTER) {
        s->brake_until_ms = now_ms + brake_length(s->brakes);
        s->brakes++;
        s->wrong = 0;
        return true;
    }
    return false;
}

ac_pin_step ac_pin_request(ac_pin_state *s, const ac_rng *rng, int64_t now_ms) {
    bool was_shown = s->shown;
    if (now_ms < s->brake_until_ms) {
        s->shown = false;
        s->pair_until_ms = 0;
        draw(s, rng, now_ms); /* nothing shown, and the lib gets no code */
        return step(AC_PIN_BRAKED, true, s, was_shown);
    }
    if (s->shown) {
        if (count_wrong(s, rng, now_ms)) {
            return step(AC_PIN_BRAKED, true, s, was_shown);
        }
    } else if (now_ms - s->drawn_at_ms >= AC_PIN_LIFETIME_MS) {
        draw(s, rng, now_ms);
    }
    s->shown = true;
    s->drawn_at_ms = now_ms; /* the lifetime counts from when the code is shown */
    s->pair_until_ms = now_ms + AC_PIN_LIFETIME_MS + AC_PIN_PROOF_GRACE_MS;
    return step(AC_PIN_SHOW, true, s, was_shown);
}

ac_pin_step ac_pin_wrong(ac_pin_state *s, const ac_rng *rng, int64_t now_ms) {
    bool was_shown = s->shown;
    bool braked = count_wrong(s, rng, now_ms);
    return step(braked ? AC_PIN_BRAKED : AC_PIN_WRONG, true, s, was_shown);
}

ac_pin_step ac_pin_paired(ac_pin_state *s, const ac_rng *rng, int64_t now_ms) {
    bool was_shown = s->shown;
    s->shown = false;
    s->pair_until_ms = 0; /* a code is used once */
    s->wrong = 0;
    s->brakes = 0;
    s->brake_until_ms = 0;
    draw(s, rng, now_ms); /* a code is used once */
    return step(was_shown ? AC_PIN_CLEAR : AC_PIN_NONE, true, s, was_shown);
}

ac_pin_step ac_pin_cancelled(ac_pin_state *s, const ac_rng *rng, int64_t now_ms) {
    s->pair_until_ms = 0; /* the user refused the code, also one past its end whose proof is still in flight */
    if (!s->shown) {
        return step(AC_PIN_NONE, false, s, false);
    }
    s->shown = false;
    draw(s, rng, now_ms);
    return step(AC_PIN_CLEAR, true, s, true);
}

ac_pin_step ac_pin_tick(ac_pin_state *s, const ac_rng *rng, int64_t now_ms) {
    if (now_ms - s->drawn_at_ms < AC_PIN_LIFETIME_MS) {
        return step(AC_PIN_NONE, false, s, s->shown);
    }
    bool was_shown = s->shown;
    s->shown = false;
    draw(s, rng, now_ms);
    return step(was_shown ? AC_PIN_CLEAR : AC_PIN_NONE, true, s, was_shown);
}

bool ac_pin_may_pair(const ac_pin_state *s, int64_t now_ms) {
    return now_ms < s->pair_until_ms;
}

int64_t ac_pin_ms_left(const ac_pin_state *s, int64_t now_ms) {
    if (!s->shown) {
        return 0;
    }
    int64_t left = s->drawn_at_ms + AC_PIN_LIFETIME_MS - now_ms;
    return left > 0 ? left : 0;
}
