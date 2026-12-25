/*
 * Moonie AirCast native core: the bounded event queue (many producers, one consumer: the dispatcher thread).
 *
 * Ordinary events may fill the queue up to capacity - reserved; past that they are dropped and counted. The
 * reserved types (AC_EV_PIN_SHOWN, AC_EV_PIN_CLEARED, AC_EV_CLIENT_PAIRED and the two STOPPED events of video and
 * audio) may use every slot. When the whole queue is full, a new reserved entry evicts the oldest ordinary event
 * first, then the oldest entry of its own type (a PIN_CLEARED then takes the place of a PIN_SHOWN, so the UI never
 * keeps a dead code), then the oldest reserved entry a newer one of its type supersedes. When every entry is the
 * newest of its type, nothing is evicted: the new entry takes one of AC_QUEUE_MARGIN slots kept past the capacity
 * for that. Such a newly pushed entry is never lost, the newest of each of those types always stays, and every
 * eviction or drop is counted.
 */
#ifndef AIRCAST_CORE_QUEUE_H
#define AIRCAST_CORE_QUEUE_H

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "aircast/events.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ac_queue {
    pthread_mutex_t mu;
    pthread_cond_t nonempty;
    pthread_cond_t idle;
    ac_event *items; /* ring buffer */
    uint32_t capacity; /* slots in the ring buffer: limit + AC_QUEUE_MARGIN */
    uint32_t limit;    /* the capacity given to ac_queue_init */
    uint32_t reserved;
    uint32_t head;
    uint32_t count;
    uint64_t dropped;
    bool closed;
    bool busy; /* the consumer holds a popped event not yet marked done */
} ac_queue;

/* Slots kept past the capacity for reserved entries that are each the newest of their type: one per reserved event
 * type. */
#define AC_QUEUE_MARGIN 5u

/*
 * The largest capacity ac_queue_init accepts: far above any real need (the engine's default is 256), low enough that
 * capacity + AC_QUEUE_MARGIN never wraps in uint32_t and the ring stays near one megabyte.
 */
#define AC_QUEUE_CAPACITY_MAX 4096u

bool ac_event_is_reserved(uint16_t type);

/* AC_QUEUE_CAPACITY_MAX >= capacity > reserved >= 1, else returns false before allocating. Returns false when
 * memory runs out. */
bool ac_queue_init(ac_queue *q, uint32_t capacity, uint32_t reserved);
void ac_queue_destroy(ac_queue *q);

/* Returns true when the event is queued, false when it was dropped. */
bool ac_queue_push(ac_queue *q, const ac_event *event);

/* Blocks for the next event. Returns false once the queue is closed and empty. Call ac_queue_done after use. */
bool ac_queue_pop(ac_queue *q, ac_event *out);
void ac_queue_done(ac_queue *q);

/* Wakes the consumer; pushes after this are dropped. */
void ac_queue_close(ac_queue *q);

/* Waits until the queue is empty and the consumer is done with its last event. */
void ac_queue_wait_idle(ac_queue *q);

uint64_t ac_queue_dropped(ac_queue *q);
uint32_t ac_queue_count(ac_queue *q);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_CORE_QUEUE_H */
