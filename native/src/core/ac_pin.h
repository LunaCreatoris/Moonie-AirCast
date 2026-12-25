/*
 * Moonie AirCast native core: the PIN rules of access mode PIN, as a pure state machine (time passed in).
 *
 * - Each pairing request shows a 4-digit code (0000..9999), drawn at random.
 * - A code expires AC_PIN_LIFETIME_MS after it was drawn when nobody pairs with it: it is redrawn, and a code on
 *   screen is cleared (the next request shows the new one).
 * - The lib holds a code only while it is on screen, and takes it away at the first entry (native/patches 0008):
 *   one entry per code shown. Every other step takes the lib's code away.
 * - A wrong entry is a proof the lib checked and refused (ac_pin_wrong), or a new request while a code is on
 *   screen (the client gave up on that code and asks again). Each wrong code draws a new one. Closing every
 *   connection does not touch the code: a client closes the pair-pin-start connection at once and sends the
 *   typed code on a new connection.
 * - After AC_PIN_BRAKE_AFTER wrong codes in a row, pairing is braked: requests get no code on screen and the lib
 *   none either (every entry is refused before any proof is checked) for AC_PIN_BRAKE_MS, doubled at each new
 *   brake up to AC_PIN_BRAKE_MAX_MS. A successful pairing resets the counters.
 * - The lib checks a code at pair-setup-pin, but the engine records the pairing only at SETUP, a few round trips
 *   later. A proof pairs only while its code still may (ac_pin_may_pair): the code is on screen, or it expired less
 *   than AC_PIN_PROOF_GRACE_MS ago (a right code typed just before the end) and nothing happened to it since. A
 *   Cancel, a wrong entry, a brake, a new request or a pairing voids it at once.
 */
#ifndef AIRCAST_CORE_PIN_H
#define AIRCAST_CORE_PIN_H

#include <stdbool.h>
#include <stdint.h>

#include "ac_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AC_PIN_LIFETIME_MS 60000
#define AC_PIN_BRAKE_AFTER 3u
#define AC_PIN_BRAKE_MS 30000
#define AC_PIN_BRAKE_MAX_MS 300000
/* How long after its expiry a code proved while it was on screen may still pair at SETUP. */
#define AC_PIN_PROOF_GRACE_MS 5000

typedef struct ac_pin_state {
    uint16_t code;        /* the current code (the lib holds it only while shown) */
    int64_t drawn_at_ms;  /* when code was drawn */
    bool shown;           /* code is on screen, waiting for an entry */
    uint32_t wrong;       /* wrong codes in a row */
    uint32_t brakes;      /* brakes since the last successful pairing */
    int64_t brake_until_ms;
    int64_t pair_until_ms; /* a proof of the last code shown pairs before this time (0: it pairs no more) */
} ac_pin_state;

typedef enum ac_pin_outcome {
    AC_PIN_NONE = 0,    /* nothing to show or clear */
    AC_PIN_SHOW = 1,    /* show code (wrong tries so far in wrong) */
    AC_PIN_CLEAR = 2,   /* take the code off the screen */
    AC_PIN_BRAKED = 3,  /* refuse: too many wrong codes; nothing on screen */
    AC_PIN_WRONG = 4    /* refuse: a wrong code; the code on screen, if any, goes */
} ac_pin_outcome;

/*
 * What to do after a step. set_code: the lib's code changes, to code when outcome is AC_PIN_SHOW, else to none.
 * was_shown: a code was on screen before the step.
 */
typedef struct ac_pin_step {
    ac_pin_outcome outcome;
    bool set_code;
    uint16_t code;
    uint32_t wrong;
    bool was_shown;
} ac_pin_step;

void ac_pin_init(ac_pin_state *s, const ac_rng *rng, int64_t now_ms);

/* A client asked to pair (pair-pin-start). */
ac_pin_step ac_pin_request(ac_pin_state *s, const ac_rng *rng, int64_t now_ms);

/* The lib checked an entry and refused it (a wrong code). */
ac_pin_step ac_pin_wrong(ac_pin_state *s, const ac_rng *rng, int64_t now_ms);

/* A client paired with the code. */
ac_pin_step ac_pin_paired(ac_pin_state *s, const ac_rng *rng, int64_t now_ms);

/*
 * The user refused the code on screen (Cancel): it goes, a new one is drawn so the refused code never pairs, and
 * the lib's code is taken away. Not a wrong entry: it does not count towards the brake. Nothing on screen: nothing
 * happens (AC_PIN_NONE, the lib's code untouched).
 */
ac_pin_step ac_pin_cancelled(ac_pin_state *s, const ac_rng *rng, int64_t now_ms);

/* Periodic: expires the code. */
ac_pin_step ac_pin_tick(ac_pin_state *s, const ac_rng *rng, int64_t now_ms);

/*
 * Whether a proof the lib accepted may pair now: the last code shown is still on screen, or expired less than
 * AC_PIN_PROOF_GRACE_MS ago, and was not cancelled, refused, replaced or used since. The lib holds a code only
 * while it is on screen and takes it at the first entry, so an accepted proof is always for that last code shown,
 * unless a newer one was shown since (the engine cannot tell those two apart without a signal from the lib).
 */
bool ac_pin_may_pair(const ac_pin_state *s, int64_t now_ms);

/* Milliseconds the code on screen has left (0 when none). */
int64_t ac_pin_ms_left(const ac_pin_state *s, int64_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_CORE_PIN_H */
