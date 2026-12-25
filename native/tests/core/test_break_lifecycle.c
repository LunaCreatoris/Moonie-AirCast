/*
 * Moonie AirCast breaker: engine lifecycle calls made from several threads at once (the platform's service
 * thread, a coroutine, the backend's own threads), with a backend whose handle lives from start to stop like
 * UxPlay's. Each case states the expected behaviour in one line.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "fakes.h"

static world g_w;
static ac_engine *g_e;

typedef struct life_backend {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    bool start_entered;
    bool go;          /* lets a waiting start finish */
    int live;         /* handles started and not stopped */
    int null_stops;   /* stop called with no handle */
    char seen_keyfile[512];
    const char *expected_keyfile;
} life_backend;

static life_backend g_lb;

/* Waits for go (or 300 ms), as a start that binds sockets and loads the key file takes time. */
static int lb_start(void *ctx, ac_engine *engine, const ac_backend_params *p, void **handle, uint16_t *port) {
    (void) ctx;
    (void) engine;
    pthread_mutex_lock(&g_lb.mu);
    g_lb.start_entered = true;
    pthread_cond_broadcast(&g_lb.cv);
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_nsec += 300 * 1000000L;
    deadline.tv_sec += deadline.tv_nsec / 1000000000L;
    deadline.tv_nsec %= 1000000000L;
    while (!g_lb.go) {
        if (pthread_cond_timedwait(&g_lb.cv, &g_lb.mu, &deadline) != 0) {
            break;
        }
    }
    /* Read the configuration the way raop_init2 does, after the wait. */
    snprintf(g_lb.seen_keyfile, sizeof(g_lb.seen_keyfile), "%s", p->config->keyfile_path);
    g_lb.live++;
    pthread_mutex_unlock(&g_lb.mu);
    *handle = malloc(16);
    *port = 7000;
    return AC_OK;
}

static void lb_stop(void *ctx, void *handle) {
    (void) ctx;
    pthread_mutex_lock(&g_lb.mu);
    if (handle) {
        g_lb.live--;
    } else {
        g_lb.null_stops++;
    }
    pthread_mutex_unlock(&g_lb.mu);
    free(handle);
}

static void lb_set_pin(void *ctx, void *handle, uint16_t code) {
    (void) ctx;
    (void) handle;
    (void) code;
}

static void lb_disconnect(void *ctx, void *handle) {
    (void) ctx;
    (void) handle;
}

static int lb_republish(void *ctx, void *handle, const char *name) {
    (void) ctx;
    (void) handle;
    (void) name;
    return AC_OK;
}

static void life_world(void) {
    world_init(&g_w);
    memset(&g_lb, 0, sizeof(g_lb));
    pthread_mutex_init(&g_lb.mu, NULL);
    pthread_cond_init(&g_lb.cv, NULL);
    g_w.backend = (ac_backend){NULL, lb_start, lb_stop, lb_set_pin, lb_disconnect, lb_republish};
    g_e = world_engine(&g_w, false);
}

static void wait_start_entered(void) {
    pthread_mutex_lock(&g_lb.mu);
    while (!g_lb.start_entered) {
        pthread_cond_wait(&g_lb.cv, &g_lb.mu);
    }
    pthread_mutex_unlock(&g_lb.mu);
}

static void let_start_finish(void) {
    pthread_mutex_lock(&g_lb.mu);
    g_lb.go = true;
    pthread_cond_broadcast(&g_lb.cv);
    pthread_mutex_unlock(&g_lb.mu);
}

static void *start_thread(void *arg) {
    (void) arg;
    ac_start(g_e);
    return NULL;
}

/*
 * Expected: ac_stop called while ac_start is still starting the backend never calls stop without a handle, and
 * once both returned and the engine is destroyed, no backend is left running (every started handle stopped).
 */
static void break_stop_during_start_leaves_nothing_running(void) {
    life_world();
    pthread_t t;
    pthread_create(&t, NULL, start_thread, NULL);
    wait_start_entered();
    ac_stop(g_e);
    let_start_finish();
    pthread_join(t, NULL);
    ac_destroy(g_e);
    g_e = NULL;
    CHECK_INT(g_lb.null_stops, 0);
    CHECK_INT(g_lb.live, 0);
    remove_tree(g_w.dir);
}

static void *reconfigure_thread(void *arg) {
    (void) arg;
    ac_config c = g_w.config;
    c.av_offset_ms = 40; /* applies at once: no restart */
    ac_reconfigure(g_e, &c);
    return NULL;
}

/*
 * Expected: an ac_reconfigure that lands while ac_start is starting the backend does not free the strings the
 * backend was given (the key file path is read after a wait, as raop_init2 reads it; ASan reports the use after
 * free).
 */
static void break_reconfigure_during_start_keeps_config_alive(void) {
    life_world();
    g_lb.expected_keyfile = g_w.keyfile_path;
    pthread_t t;
    pthread_create(&t, NULL, start_thread, NULL);
    wait_start_entered();
    pthread_t r;
    pthread_create(&r, NULL, reconfigure_thread, NULL);
    pthread_join(r, NULL);
    let_start_finish();
    pthread_join(t, NULL);
    CHECK_STR(g_lb.seen_keyfile, g_w.keyfile_path);
    world_done(&g_w, g_e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"break_stop_during_start_leaves_nothing_running", break_stop_during_start_leaves_nothing_running},
        {"break_reconfigure_during_start_keeps_config_alive", break_reconfigure_during_start_keeps_config_alive},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
