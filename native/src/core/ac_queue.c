/* Moonie AirCast native core: the bounded event queue. See ac_queue.h. */
#include "ac_queue.h"

#include <stdlib.h>
#include <string.h>

bool ac_event_is_reserved(uint16_t type) {
    /* PIN_CLEARED and CLIENT_PAIRED end what PIN_SHOWN started: losing them would leave a dead code on screen.
     * The STOPPED events end a stream the platform shows: losing one would leave it playing or on screen. */
    return type == AC_EV_PIN_SHOWN || type == AC_EV_PIN_CLEARED || type == AC_EV_CLIENT_PAIRED ||
           type == AC_EV_VIDEO_STOPPED || type == AC_EV_AUDIO_STOPPED;
}

bool ac_queue_init(ac_queue *q, uint32_t capacity, uint32_t reserved) {
    memset(q, 0, sizeof(*q));
    if (capacity <= reserved || reserved == 0 || capacity > AC_QUEUE_CAPACITY_MAX) {
        return false;
    }
    q->items = calloc(capacity + AC_QUEUE_MARGIN, sizeof(ac_event));
    if (!q->items) {
        return false;
    }
    q->limit = capacity;
    q->capacity = capacity + AC_QUEUE_MARGIN;
    q->reserved = reserved;
    pthread_mutex_init(&q->mu, NULL);
    pthread_cond_init(&q->nonempty, NULL);
    pthread_cond_init(&q->idle, NULL);
    return true;
}

void ac_queue_destroy(ac_queue *q) {
    if (!q->items) {
        return;
    }
    pthread_cond_destroy(&q->idle);
    pthread_cond_destroy(&q->nonempty);
    pthread_mutex_destroy(&q->mu);
    free(q->items);
    q->items = NULL;
}

static ac_event *slot(ac_queue *q, uint32_t index) {
    return &q->items[(q->head + index) % q->capacity];
}

/* Removes the event at logical index (0 = oldest), keeping the order of the others. */
static void remove_at(ac_queue *q, uint32_t index) {
    for (uint32_t i = index; i + 1 < q->count; i++) {
        *slot(q, i) = *slot(q, i + 1);
    }
    q->count--;
}

/* Index of the first entry of the given type at or after from, or q->count when there is none. */
static uint32_t find_type(ac_queue *q, uint16_t type, uint32_t from) {
    for (uint32_t i = from; i < q->count; i++) {
        if (slot(q, i)->type == type) {
            return i;
        }
    }
    return q->count;
}

/* Index of the oldest reserved entry a newer one of its type supersedes, or q->count when there is none. */
static uint32_t oldest_superseded(ac_queue *q) {
    for (uint32_t i = 0; i < q->count; i++) {
        uint16_t t = slot(q, i)->type;
        if (ac_event_is_reserved(t) && find_type(q, t, i + 1) < q->count) {
            return i;
        }
    }
    return q->count;
}

/*
 * Picks the entry a full queue gives up for a new reserved entry of the given type (see ac_queue.h), or q->count
 * when no entry may go: the new one then takes a margin slot.
 */
static uint32_t make_room(ac_queue *q, uint16_t type) {
    /* The oldest ordinary event first. */
    for (uint32_t i = 0; i < q->count; i++) {
        if (!ac_event_is_reserved(slot(q, i)->type)) {
            return i;
        }
    }
    /* Then the oldest of its own type, which the new entry supersedes. */
    uint32_t own = find_type(q, type, 0);
    if (own < q->count) {
        return own;
    }
    if (type == AC_EV_PIN_CLEARED) {
        /* A code shown and cleared before the UI saw it: dropping the PIN_SHOWN leaves nothing stale. */
        uint32_t shown = find_type(q, AC_EV_PIN_SHOWN, 0);
        if (shown < q->count) {
            return shown;
        }
    }
    /* Then any reserved entry a newer one of its type supersedes; else every entry is the newest of its type. */
    return oldest_superseded(q);
}

bool ac_queue_push(ac_queue *q, const ac_event *event) {
    pthread_mutex_lock(&q->mu);
    bool queued = false;
    if (q->closed) {
        q->dropped++;
    } else if (!ac_event_is_reserved(event->type)) {
        if (q->count < q->limit - q->reserved) {
            *slot(q, q->count++) = *event;
            queued = true;
        } else {
            q->dropped++;
        }
    } else {
        if (q->count >= q->limit) {
            uint32_t victim = make_room(q, event->type);
            if (victim < q->count) {
                remove_at(q, victim);
                q->dropped++;
            } else if (q->count == q->capacity) {
                /* Never reached with AC_QUEUE_MARGIN reserved types; the ring is never overrun all the same. */
                remove_at(q, 0);
                q->dropped++;
            }
            /* Else every entry is the newest of its type: the new one takes a margin slot. */
        }
        *slot(q, q->count++) = *event;
        queued = true;
    }
    if (queued) {
        pthread_cond_signal(&q->nonempty);
    }
    pthread_mutex_unlock(&q->mu);
    return queued;
}

bool ac_queue_pop(ac_queue *q, ac_event *out) {
    pthread_mutex_lock(&q->mu);
    while (q->count == 0 && !q->closed) {
        pthread_cond_wait(&q->nonempty, &q->mu);
    }
    bool got = false;
    if (q->count > 0) {
        *out = *slot(q, 0);
        q->head = (q->head + 1) % q->capacity;
        q->count--;
        q->busy = true;
        got = true;
    }
    pthread_mutex_unlock(&q->mu);
    return got;
}

void ac_queue_done(ac_queue *q) {
    pthread_mutex_lock(&q->mu);
    q->busy = false;
    if (q->count == 0) {
        pthread_cond_broadcast(&q->idle);
    }
    pthread_mutex_unlock(&q->mu);
}

void ac_queue_close(ac_queue *q) {
    pthread_mutex_lock(&q->mu);
    q->closed = true;
    pthread_cond_broadcast(&q->nonempty);
    pthread_cond_broadcast(&q->idle);
    pthread_mutex_unlock(&q->mu);
}

void ac_queue_wait_idle(ac_queue *q) {
    pthread_mutex_lock(&q->mu);
    while ((q->count > 0 || q->busy) && !q->closed) {
        pthread_cond_wait(&q->idle, &q->mu);
    }
    pthread_mutex_unlock(&q->mu);
}

uint64_t ac_queue_dropped(ac_queue *q) {
    pthread_mutex_lock(&q->mu);
    uint64_t n = q->dropped;
    pthread_mutex_unlock(&q->mu);
    return n;
}

uint32_t ac_queue_count(ac_queue *q) {
    pthread_mutex_lock(&q->mu);
    uint32_t n = q->count;
    pthread_mutex_unlock(&q->mu);
    return n;
}
