/*
 * Fake NDK for host tests: AMediaCodec, AMediaFormat, AImageReader, ANativeWindow and the Android log, recording every call
 * (see fake_ndk.h). Only what the Android adapters use is implemented; the behaviour follows the real NDK where a
 * test depends on it (try-again codes, a window connected to a codec refusing a CPU lock).
 *
 * A window models the producer side of a BufferQueue: one producer API at a time (EGL, CPU or media), connected by
 * the first eglCreateWindowSurface, ANativeWindow_lock or AMediaCodec_configure, and refused to any other API until
 * it disconnects. A CPU lock never disconnects (the NDK has no call for that); an EGL surface disconnects when it is
 * destroyed and no longer current, a codec when it is deleted or moved to another surface.
 */
#include "fake_ndk.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "EGL/egl.h"
#include "GLES2/gl2.h"
#include "android/log.h"
#include "media/NdkImageReader.h"
#include "media/NdkMediaCodec.h"
#include "media/NdkMediaFormat.h"
#include "sys/system_properties.h"

#define FAKE_STRIDE_PAD 8
#define FAKE_OUTPUT_MAX 64

struct ANativeWindow {
    int id;
    int32_t width;
    int32_t height;
    int32_t format;
    int refs;
    int api; /* the connected producer: FAKE_API_NONE, _EGL, _CPU or _MEDIA */
    bool locked;
    int posts;
    uint8_t *pixels; /* stride * height * 4 bytes */
    int32_t stride;
};

struct AMediaFormat {
    /* Set only on a format getOutputFormat gives (fake_output_format); a new format answers no key. */
    bool output;
    int32_t width;
    int32_t height;
    bool has_crop;
    int32_t crop[4]; /* left, top, right, bottom, inclusive */
};

struct AMediaCodec {
    char mime[32];
    bool configured;
    bool started;
    ANativeWindow *surface;
    int64_t outputs[FAKE_OUTPUT_MAX]; /* presentation times, us */
    int n_outputs;
    size_t next_input;
    size_t next_output;
    bool has_reference; /* a random access picture went in since start or flush (fake_needs_reference) */
    /* Back-pressure model (fake_backpressure): queued inputs not decoded yet, and output buffers released to the
     * window at a time still to come (the window holds them until then). */
    int64_t waiting[FAKE_OUTPUT_MAX]; /* presentation times, us */
    int n_waiting;
    int64_t held[FAKE_OUTPUT_MAX]; /* render times, ns */
    int n_held;
};

/* EGL objects: one display, surfaces and contexts allocated per call, the current ones kept per thread. */
typedef struct fake_egl_surface {
    ANativeWindow *window;
    bool destroyed; /* eglDestroySurface called while current: freed once released */
    bool cleared;   /* a glClear went into the back buffer since the last swap */
    uint8_t rgba[4];
} fake_egl_surface;

typedef struct fake_egl_context {
    GLfloat color[4];
    bool destroyed;
} fake_egl_context;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_egl_display_token;
static bool g_egl_initialized;
static int g_egl_surfaces;
static int g_egl_contexts;
static char g_egl_fail[32];
static _Thread_local EGLint t_egl_error = EGL_SUCCESS;
static _Thread_local fake_egl_surface *t_egl_surface;
static _Thread_local fake_egl_context *t_egl_context;
static char g_log[FAKE_LOG_MAX][FAKE_LINE_MAX];
static int g_count;
static bool g_fail_create;
static bool g_fail_set_surface;
static int g_input_timeouts;
static size_t g_input_size = 1u << 20;
static bool g_auto_output = true;
static bool g_needs_reference;
static uint8_t *g_input_buffers[4];
static uint8_t *g_last_input;
static size_t g_last_input_len;
static AMediaCodec *g_codec; /* the live codec, for fake_pending_outputs */
static bool g_fail_image_reader;
static int g_readers; /* image readers alive */
static int g_next_reader_id = FAKE_READER_ID_BASE;
static int g_bp_inputs;  /* back-pressure: input slots (0: model off) */
static int g_bp_outputs; /* back-pressure: output buffers */
static int64_t (*g_bp_clock)(void);
static void (*g_input_wait)(int64_t timeout_us);
static bool g_format_pending; /* the next dequeueOutputBuffer answers OUTPUT_FORMAT_CHANGED */
static AMediaFormat g_out_format; /* what getOutputFormat gives (fake_output_format) */

struct AImageReader {
    ANativeWindow *window;
};

/* System properties set by fake_set_property (not recorded in the call log). */
#define FAKE_PROPS_MAX 8
static struct {
    char name[64];
    char value[PROP_VALUE_MAX];
} g_props[FAKE_PROPS_MAX];
static int g_prop_count;

static void record_locked(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void record_locked(const char *fmt, ...) {
    if (g_count >= FAKE_LOG_MAX) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_log[g_count], FAKE_LINE_MAX, fmt, ap);
    va_end(ap);
    g_count++;
}

#define RECORD(...)                       \
    do {                                  \
        pthread_mutex_lock(&g_lock);      \
        record_locked(__VA_ARGS__);       \
        pthread_mutex_unlock(&g_lock);    \
    } while (0)

static int window_id(const ANativeWindow *window) {
    return window ? window->id : 0;
}

static const char *api_name(int api) {
    switch (api) {
    case FAKE_API_EGL:
        return "egl";
    case FAKE_API_CPU:
        return "cpu";
    case FAKE_API_MEDIA:
        return "media";
    default:
        return "none";
    }
}

/* Connects api to window, like BufferQueueProducer::connect: false (and a log line) when another API holds it. */
static bool connect_locked(ANativeWindow *window, int api) {
    if (window->api == api) {
        return true;
    }
    if (window->api != FAKE_API_NONE) {
        record_locked("win-connect %d %s refused cur=%s", window->id, api_name(api), api_name(window->api));
        return false;
    }
    window->api = api;
    record_locked("win-connect %d %s", window->id, api_name(api));
    return true;
}

static void disconnect_locked(ANativeWindow *window, int api) {
    if (window->api == api) {
        window->api = FAKE_API_NONE;
        record_locked("win-disconnect %d %s", window->id, api_name(api));
    }
}

void fake_reset(void) {
    pthread_mutex_lock(&g_lock);
    g_count = 0;
    g_fail_create = false;
    g_fail_set_surface = false;
    g_input_timeouts = 0;
    g_input_size = 1u << 20;
    g_auto_output = true;
    g_needs_reference = false;
    for (size_t i = 0; i < sizeof g_input_buffers / sizeof g_input_buffers[0]; i++) {
        free(g_input_buffers[i]);
        g_input_buffers[i] = NULL;
    }
    free(g_last_input);
    g_last_input = NULL;
    g_last_input_len = 0;
    g_codec = NULL;
    g_prop_count = 0;
    g_fail_image_reader = false;
    g_readers = 0;
    g_next_reader_id = FAKE_READER_ID_BASE;
    g_bp_inputs = 0;
    g_bp_outputs = 0;
    g_bp_clock = NULL;
    g_input_wait = NULL;
    g_egl_initialized = false;
    g_egl_surfaces = 0;
    g_egl_contexts = 0;
    g_egl_fail[0] = '\0';
    g_format_pending = false;
    memset(&g_out_format, 0, sizeof g_out_format);
    pthread_mutex_unlock(&g_lock);
}

void fake_output_format(int32_t width, int32_t height, bool has_crop, int32_t left, int32_t top, int32_t right,
                        int32_t bottom) {
    pthread_mutex_lock(&g_lock);
    g_out_format.output = true;
    g_out_format.width = width;
    g_out_format.height = height;
    g_out_format.has_crop = has_crop;
    g_out_format.crop[0] = left;
    g_out_format.crop[1] = top;
    g_out_format.crop[2] = right;
    g_out_format.crop[3] = bottom;
    g_format_pending = true;
    pthread_mutex_unlock(&g_lock);
}

void fake_set_property(const char *name, const char *value) {
    pthread_mutex_lock(&g_lock);
    int i = 0;
    while (i < g_prop_count && strcmp(g_props[i].name, name) != 0) {
        i++;
    }
    if (i < FAKE_PROPS_MAX) {
        snprintf(g_props[i].name, sizeof g_props[i].name, "%s", name);
        snprintf(g_props[i].value, sizeof g_props[i].value, "%s", value ? value : "");
        if (i == g_prop_count) {
            g_prop_count++;
        }
    }
    pthread_mutex_unlock(&g_lock);
}

int __system_property_get(const char *name, char *value) {
    pthread_mutex_lock(&g_lock);
    value[0] = '\0';
    for (int i = 0; i < g_prop_count; i++) {
        if (strcmp(g_props[i].name, name) == 0) {
            snprintf(value, PROP_VALUE_MAX, "%s", g_props[i].value);
            break;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return (int)strlen(value);
}

int fake_count(void) {
    pthread_mutex_lock(&g_lock);
    int n = g_count;
    pthread_mutex_unlock(&g_lock);
    return n;
}

const char *fake_line(int i) {
    static _Thread_local char copy[FAKE_LINE_MAX];
    pthread_mutex_lock(&g_lock);
    if (i >= 0 && i < g_count) {
        memcpy(copy, g_log[i], FAKE_LINE_MAX);
    } else {
        copy[0] = '\0';
    }
    pthread_mutex_unlock(&g_lock);
    return copy;
}

int fake_find(const char *prefix, int from) {
    size_t n = strlen(prefix);
    pthread_mutex_lock(&g_lock);
    int found = -1;
    for (int i = from < 0 ? 0 : from; i < g_count; i++) {
        if (strncmp(g_log[i], prefix, n) == 0) {
            found = i;
            break;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return found;
}

int fake_count_prefix(const char *prefix) {
    size_t n = strlen(prefix);
    pthread_mutex_lock(&g_lock);
    int count = 0;
    for (int i = 0; i < g_count; i++) {
        if (strncmp(g_log[i], prefix, n) == 0) {
            count++;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return count;
}

void fake_dump(void) {
    pthread_mutex_lock(&g_lock);
    fprintf(stderr, "--- fake NDK call log (%d lines)\n", g_count);
    for (int i = 0; i < g_count; i++) {
        fprintf(stderr, "%4d %s\n", i, g_log[i]);
    }
    pthread_mutex_unlock(&g_lock);
}

void fake_fail_create(bool fail) {
    pthread_mutex_lock(&g_lock);
    g_fail_create = fail;
    pthread_mutex_unlock(&g_lock);
}

void fake_input_timeouts(int count) {
    pthread_mutex_lock(&g_lock);
    g_input_timeouts = count;
    pthread_mutex_unlock(&g_lock);
}

void fake_input_buffer_size(size_t size) {
    pthread_mutex_lock(&g_lock);
    g_input_size = size;
    for (size_t i = 0; i < sizeof g_input_buffers / sizeof g_input_buffers[0]; i++) {
        free(g_input_buffers[i]);
        g_input_buffers[i] = NULL;
    }
    pthread_mutex_unlock(&g_lock);
}

void fake_auto_output(bool on) {
    pthread_mutex_lock(&g_lock);
    g_auto_output = on;
    pthread_mutex_unlock(&g_lock);
}

void fake_needs_reference(bool on) {
    pthread_mutex_lock(&g_lock);
    g_needs_reference = on;
    pthread_mutex_unlock(&g_lock);
}

/* True when the Annex B data holds a random access picture: an H.264 IDR, or an H.265 IRAP (types 16 to 21). */
static bool has_random_access(const char *mime, const uint8_t *data, size_t len) {
    bool hevc = strcmp(mime, "video/hevc") == 0;
    for (size_t i = 0; i + 3 < len; i++) {
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
            uint8_t header = data[i + 3];
            int type = hevc ? (header >> 1) & 0x3f : header & 0x1f;
            if (hevc ? (type >= 16 && type <= 21) : type == 5) {
                return true;
            }
        }
    }
    return false;
}

void fake_fail_set_surface(bool fail) {
    pthread_mutex_lock(&g_lock);
    g_fail_set_surface = fail;
    pthread_mutex_unlock(&g_lock);
}

void fake_fail_image_reader(bool fail) {
    pthread_mutex_lock(&g_lock);
    g_fail_image_reader = fail;
    pthread_mutex_unlock(&g_lock);
}

int fake_image_readers(void) {
    pthread_mutex_lock(&g_lock);
    int n = g_readers;
    pthread_mutex_unlock(&g_lock);
    return n;
}

size_t fake_last_input(uint8_t *out, size_t capacity) {
    pthread_mutex_lock(&g_lock);
    size_t n = g_last_input_len < capacity ? g_last_input_len : capacity;
    if (n > 0) {
        memcpy(out, g_last_input, n);
    }
    size_t total = g_last_input_len;
    pthread_mutex_unlock(&g_lock);
    return total;
}

void fake_backpressure(int input_slots, int output_buffers, int64_t (*clock_ns)(void)) {
    pthread_mutex_lock(&g_lock);
    g_bp_inputs = input_slots;
    g_bp_outputs = output_buffers;
    g_bp_clock = clock_ns;
    pthread_mutex_unlock(&g_lock);
}

void fake_set_input_wait(void (*wait)(int64_t timeout_us)) {
    pthread_mutex_lock(&g_lock);
    g_input_wait = wait;
    pthread_mutex_unlock(&g_lock);
}

int fake_held_outputs(void) {
    pthread_mutex_lock(&g_lock);
    int n = g_codec ? g_codec->n_held : 0;
    pthread_mutex_unlock(&g_lock);
    return n;
}

static bool backpressure_locked(void) {
    return g_bp_inputs > 0 && g_bp_clock != NULL;
}

/* Back-pressure: the window gives back the buffers whose time has come, and the decoder turns waiting inputs into
 * outputs while it has a free output buffer. */
static void tick_locked(AMediaCodec *codec) {
    if (!backpressure_locked()) {
        return;
    }
    int64_t t = g_bp_clock();
    int kept = 0;
    for (int i = 0; i < codec->n_held; i++) {
        if (codec->held[i] > t) {
            codec->held[kept++] = codec->held[i];
        }
    }
    codec->n_held = kept;
    while (codec->n_waiting > 0 && codec->n_outputs + codec->n_held < g_bp_outputs &&
           codec->n_outputs < FAKE_OUTPUT_MAX) {
        codec->outputs[codec->n_outputs++] = codec->waiting[0];
        memmove(codec->waiting, codec->waiting + 1, sizeof codec->waiting[0] * (size_t)(codec->n_waiting - 1));
        codec->n_waiting--;
    }
}

int fake_pending_outputs(void) {
    pthread_mutex_lock(&g_lock);
    int n = g_codec ? g_codec->n_outputs : 0;
    pthread_mutex_unlock(&g_lock);
    return n;
}

/* ---- Windows ---------------------------------------------------------------------------------------------- */

ANativeWindow *fake_window_new(int id, int32_t width, int32_t height) {
    ANativeWindow *window = calloc(1, sizeof *window);
    if (!window) {
        abort();
    }
    window->id = id;
    window->width = width;
    window->height = height;
    window->format = WINDOW_FORMAT_RGBA_8888;
    window->stride = width + FAKE_STRIDE_PAD;
    window->pixels = calloc((size_t)window->stride * (size_t)height, 4);
    if (!window->pixels) {
        abort();
    }
    return window;
}

void fake_window_free(ANativeWindow *window) {
    if (window) {
        free(window->pixels);
        free(window);
    }
}

int fake_window_refs(const ANativeWindow *window) {
    pthread_mutex_lock(&g_lock);
    int refs = window->refs;
    pthread_mutex_unlock(&g_lock);
    return refs;
}

bool fake_window_connected(const ANativeWindow *window) {
    pthread_mutex_lock(&g_lock);
    bool connected = window->api == FAKE_API_MEDIA;
    pthread_mutex_unlock(&g_lock);
    return connected;
}

int fake_window_api(const ANativeWindow *window) {
    pthread_mutex_lock(&g_lock);
    int api = window->api;
    pthread_mutex_unlock(&g_lock);
    return api;
}

int fake_window_posts(const ANativeWindow *window) {
    pthread_mutex_lock(&g_lock);
    int posts = window->posts;
    pthread_mutex_unlock(&g_lock);
    return posts;
}

bool fake_window_black(const ANativeWindow *window) {
    pthread_mutex_lock(&g_lock);
    bool black = window->posts > 0;
    for (int32_t y = 0; black && y < window->height; y++) {
        const uint8_t *row = window->pixels + (size_t)y * (size_t)window->stride * 4;
        for (int32_t x = 0; x < window->width; x++) {
            const uint8_t *p = row + (size_t)x * 4;
            if (p[0] != 0 || p[1] != 0 || p[2] != 0 || p[3] != 0xFF) {
                black = false;
                break;
            }
        }
    }
    pthread_mutex_unlock(&g_lock);
    return black;
}

void ANativeWindow_acquire(ANativeWindow *window) {
    pthread_mutex_lock(&g_lock);
    window->refs++;
    record_locked("win-acquire %d", window->id);
    pthread_mutex_unlock(&g_lock);
}

void ANativeWindow_release(ANativeWindow *window) {
    pthread_mutex_lock(&g_lock);
    window->refs--;
    record_locked("win-release %d", window->id);
    if (window->refs < 0) {
        fprintf(stderr, "fake NDK: window %d released more often than acquired\n", window->id);
        abort();
    }
    pthread_mutex_unlock(&g_lock);
}

int32_t ANativeWindow_getWidth(ANativeWindow *window) {
    return window->width;
}

int32_t ANativeWindow_getHeight(ANativeWindow *window) {
    return window->height;
}

int32_t ANativeWindow_getFormat(ANativeWindow *window) {
    return window->format;
}

int32_t ANativeWindow_setBuffersGeometry(ANativeWindow *window, int32_t width, int32_t height, int32_t format) {
    pthread_mutex_lock(&g_lock);
    record_locked("win-geometry %d %dx%d fmt=%d", window->id, width, height, format);
    if (format != 0) {
        window->format = format;
    }
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int32_t ANativeWindow_lock(ANativeWindow *window, ANativeWindow_Buffer *outBuffer, ARect *inOutDirtyBounds) {
    (void)inOutDirtyBounds;
    pthread_mutex_lock(&g_lock);
    if (window->locked || !connect_locked(window, FAKE_API_CPU)) {
        record_locked("win-lock %d busy", window->id);
        pthread_mutex_unlock(&g_lock);
        return -22; /* -EINVAL, as a real window connected to another producer answers */
    }
    window->locked = true;
    /* Start from garbage, so a test proves every visible pixel was written. */
    memset(window->pixels, 0x5A, (size_t)window->stride * (size_t)window->height * 4);
    outBuffer->width = window->width;
    outBuffer->height = window->height;
    outBuffer->stride = window->stride;
    outBuffer->format = window->format;
    outBuffer->bits = window->pixels;
    record_locked("win-lock %d ok", window->id);
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int32_t ANativeWindow_unlockAndPost(ANativeWindow *window) {
    pthread_mutex_lock(&g_lock);
    if (!window->locked) {
        pthread_mutex_unlock(&g_lock);
        return -22;
    }
    window->locked = false;
    window->posts++;
    record_locked("win-post %d", window->id);
    pthread_mutex_unlock(&g_lock);
    return 0;
}

/* ---- EGL and GLES ------------------------------------------------------------------------------------------ */

void fake_fail_egl(const char *call) {
    pthread_mutex_lock(&g_lock);
    snprintf(g_egl_fail, sizeof g_egl_fail, "%s", call ? call : "");
    pthread_mutex_unlock(&g_lock);
}

int fake_egl_live(void) {
    pthread_mutex_lock(&g_lock);
    int live = g_egl_surfaces + g_egl_contexts;
    pthread_mutex_unlock(&g_lock);
    return live;
}

/* True (and a log line, and the error set) when the test asked this call to fail. */
static bool egl_fails_locked(const char *call, EGLint error) {
    if (strcmp(g_egl_fail, call) != 0) {
        return false;
    }
    record_locked("%s failed", call);
    t_egl_error = error;
    return true;
}

static bool egl_display_ok_locked(EGLDisplay dpy) {
    if (dpy != (EGLDisplay)&g_egl_display_token) {
        t_egl_error = EGL_BAD_DISPLAY;
        return false;
    }
    if (!g_egl_initialized) {
        t_egl_error = EGL_NOT_INITIALIZED;
        return false;
    }
    return true;
}

/* Frees a destroyed surface that is no longer current, which disconnects its window (EGL's API). */
static void egl_reap_surface_locked(fake_egl_surface *surface) {
    if (!surface || !surface->destroyed || surface == t_egl_surface) {
        return;
    }
    disconnect_locked(surface->window, FAKE_API_EGL);
    record_locked("egl-surface-free %d", surface->window->id);
    g_egl_surfaces--;
    free(surface);
}

static void egl_reap_context_locked(fake_egl_context *context) {
    if (!context || !context->destroyed || context == t_egl_context) {
        return;
    }
    record_locked("egl-context-free");
    g_egl_contexts--;
    free(context);
}

EGLDisplay eglGetDisplay(EGLNativeDisplayType display_id) {
    pthread_mutex_lock(&g_lock);
    EGLDisplay dpy = EGL_NO_DISPLAY;
    if (display_id == EGL_DEFAULT_DISPLAY && !egl_fails_locked("eglGetDisplay", EGL_BAD_DISPLAY)) {
        dpy = (EGLDisplay)&g_egl_display_token;
    }
    pthread_mutex_unlock(&g_lock);
    return dpy;
}

EGLBoolean eglInitialize(EGLDisplay dpy, EGLint *major, EGLint *minor) {
    pthread_mutex_lock(&g_lock);
    EGLBoolean ok = EGL_FALSE;
    if (dpy != (EGLDisplay)&g_egl_display_token) {
        t_egl_error = EGL_BAD_DISPLAY;
    } else if (!egl_fails_locked("eglInitialize", EGL_NOT_INITIALIZED)) {
        g_egl_initialized = true;
        record_locked("egl-initialize");
        if (major) {
            *major = 1;
        }
        if (minor) {
            *minor = 4;
        }
        ok = EGL_TRUE;
    }
    pthread_mutex_unlock(&g_lock);
    return ok;
}

EGLBoolean eglChooseConfig(EGLDisplay dpy, const EGLint *attrib_list, EGLConfig *configs, EGLint config_size,
                           EGLint *num_config) {
    (void)attrib_list;
    pthread_mutex_lock(&g_lock);
    EGLBoolean ok = EGL_FALSE;
    if (egl_display_ok_locked(dpy) && num_config) {
        if (egl_fails_locked("eglChooseConfig", EGL_BAD_ALLOC)) {
            *num_config = 0;
            ok = EGL_TRUE; /* no matching config is not an error in EGL */
        } else {
            if (configs && config_size > 0) {
                configs[0] = (EGLConfig)&g_egl_display_token;
            }
            *num_config = 1;
            ok = EGL_TRUE;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return ok;
}

EGLSurface eglCreateWindowSurface(EGLDisplay dpy, EGLConfig config, EGLNativeWindowType win,
                                  const EGLint *attrib_list) {
    (void)config;
    (void)attrib_list;
    pthread_mutex_lock(&g_lock);
    fake_egl_surface *surface = NULL;
    if (!egl_display_ok_locked(dpy)) {
        /* error set */
    } else if (!win) {
        t_egl_error = EGL_BAD_NATIVE_WINDOW;
    } else if (egl_fails_locked("eglCreateWindowSurface", EGL_BAD_ALLOC)) {
        /* nothing connected */
    } else if (win->locked || !connect_locked(win, FAKE_API_EGL)) {
        record_locked("egl-surface %d busy", win->id);
        t_egl_error = EGL_BAD_ALLOC; /* as a window connected to another producer answers */
    } else {
        surface = calloc(1, sizeof *surface);
        if (!surface) {
            abort();
        }
        surface->window = win;
        g_egl_surfaces++;
        record_locked("egl-surface %d ok", win->id);
    }
    pthread_mutex_unlock(&g_lock);
    return surface ? (EGLSurface)surface : EGL_NO_SURFACE;
}

EGLContext eglCreateContext(EGLDisplay dpy, EGLConfig config, EGLContext share_context, const EGLint *attrib_list) {
    (void)config;
    (void)share_context;
    (void)attrib_list;
    pthread_mutex_lock(&g_lock);
    fake_egl_context *context = NULL;
    if (egl_display_ok_locked(dpy) && !egl_fails_locked("eglCreateContext", EGL_BAD_ALLOC)) {
        context = calloc(1, sizeof *context);
        if (!context) {
            abort();
        }
        g_egl_contexts++;
        record_locked("egl-context");
    }
    pthread_mutex_unlock(&g_lock);
    return context ? (EGLContext)context : EGL_NO_CONTEXT;
}

EGLBoolean eglMakeCurrent(EGLDisplay dpy, EGLSurface draw, EGLSurface read, EGLContext ctx) {
    pthread_mutex_lock(&g_lock);
    EGLBoolean ok = EGL_FALSE;
    bool release = draw == EGL_NO_SURFACE && read == EGL_NO_SURFACE && ctx == EGL_NO_CONTEXT;
    if (!egl_display_ok_locked(dpy)) {
        /* error set */
    } else if (!release && (draw != read || draw == EGL_NO_SURFACE || ctx == EGL_NO_CONTEXT)) {
        t_egl_error = EGL_BAD_SURFACE;
    } else if (!release && egl_fails_locked("eglMakeCurrent", EGL_BAD_ALLOC)) {
        /* the previous binding stays */
    } else {
        fake_egl_surface *old_surface = t_egl_surface;
        fake_egl_context *old_context = t_egl_context;
        t_egl_surface = draw;
        t_egl_context = ctx;
        record_locked("egl-current %d", t_egl_surface ? t_egl_surface->window->id : 0);
        if (old_surface != t_egl_surface) {
            egl_reap_surface_locked(old_surface);
        }
        if (old_context != t_egl_context) {
            egl_reap_context_locked(old_context);
        }
        ok = EGL_TRUE;
    }
    pthread_mutex_unlock(&g_lock);
    return ok;
}

EGLBoolean eglSwapBuffers(EGLDisplay dpy, EGLSurface surface) {
    pthread_mutex_lock(&g_lock);
    EGLBoolean ok = EGL_FALSE;
    fake_egl_surface *s = surface;
    if (!egl_display_ok_locked(dpy)) {
        /* error set */
    } else if (!s || s != t_egl_surface) {
        t_egl_error = EGL_BAD_SURFACE;
    } else if (!egl_fails_locked("eglSwapBuffers", EGL_BAD_SURFACE)) {
        ANativeWindow *w = s->window;
        /* A back buffer nobody cleared holds garbage, so a test proves every visible pixel was written. */
        for (int32_t y = 0; y < w->height; y++) {
            uint8_t *row = w->pixels + (size_t)y * (size_t)w->stride * 4;
            for (int32_t x = 0; x < w->width; x++) {
                if (s->cleared) {
                    memcpy(row + (size_t)x * 4, s->rgba, 4);
                } else {
                    memset(row + (size_t)x * 4, 0x5A, 4);
                }
            }
        }
        s->cleared = false;
        w->posts++;
        record_locked("egl-swap %d", w->id);
        ok = EGL_TRUE;
    }
    pthread_mutex_unlock(&g_lock);
    return ok;
}

EGLBoolean eglDestroySurface(EGLDisplay dpy, EGLSurface surface) {
    pthread_mutex_lock(&g_lock);
    EGLBoolean ok = EGL_FALSE;
    fake_egl_surface *s = surface;
    if (!egl_display_ok_locked(dpy)) {
        /* error set */
    } else if (!s || s->destroyed) {
        t_egl_error = EGL_BAD_SURFACE;
    } else {
        s->destroyed = true;
        record_locked("egl-surface-destroy %d", s->window->id);
        egl_reap_surface_locked(s); /* at once unless current: then when it is released */
        ok = EGL_TRUE;
    }
    pthread_mutex_unlock(&g_lock);
    return ok;
}

EGLBoolean eglDestroyContext(EGLDisplay dpy, EGLContext ctx) {
    pthread_mutex_lock(&g_lock);
    EGLBoolean ok = EGL_FALSE;
    fake_egl_context *c = ctx;
    if (!egl_display_ok_locked(dpy)) {
        /* error set */
    } else if (!c || c->destroyed) {
        t_egl_error = EGL_BAD_ALLOC;
    } else {
        c->destroyed = true;
        record_locked("egl-context-destroy");
        egl_reap_context_locked(c);
        ok = EGL_TRUE;
    }
    pthread_mutex_unlock(&g_lock);
    return ok;
}

EGLBoolean eglReleaseThread(void) {
    pthread_mutex_lock(&g_lock);
    fake_egl_surface *old_surface = t_egl_surface;
    fake_egl_context *old_context = t_egl_context;
    t_egl_surface = NULL;
    t_egl_context = NULL;
    egl_reap_surface_locked(old_surface);
    egl_reap_context_locked(old_context);
    record_locked("egl-release-thread");
    pthread_mutex_unlock(&g_lock);
    return EGL_TRUE;
}

EGLint eglGetError(void) {
    EGLint error = t_egl_error;
    t_egl_error = EGL_SUCCESS;
    return error;
}

static uint8_t to_byte(GLfloat value) {
    if (!(value > 0.0f)) {
        return 0;
    }
    if (value >= 1.0f) {
        return 255;
    }
    return (uint8_t)(value * 255.0f + 0.5f);
}

void glClearColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) {
    pthread_mutex_lock(&g_lock);
    if (t_egl_context) {
        t_egl_context->color[0] = red;
        t_egl_context->color[1] = green;
        t_egl_context->color[2] = blue;
        t_egl_context->color[3] = alpha;
    }
    pthread_mutex_unlock(&g_lock);
}

void glClear(GLbitfield mask) {
    pthread_mutex_lock(&g_lock);
    if (t_egl_context && t_egl_surface && (mask & GL_COLOR_BUFFER_BIT)) {
        for (int i = 0; i < 4; i++) {
            t_egl_surface->rgba[i] = to_byte(t_egl_context->color[i]);
        }
        t_egl_surface->cleared = true;
        record_locked("gl-clear %u,%u,%u,%u", t_egl_surface->rgba[0], t_egl_surface->rgba[1], t_egl_surface->rgba[2],
                      t_egl_surface->rgba[3]);
    }
    pthread_mutex_unlock(&g_lock);
}

/* ---- Media format ----------------------------------------------------------------------------------------- */

AMediaFormat *AMediaFormat_new(void) {
    return calloc(1, sizeof(AMediaFormat));
}

media_status_t AMediaFormat_delete(AMediaFormat *format) {
    free(format);
    return AMEDIA_OK;
}

void AMediaFormat_setInt32(AMediaFormat *format, const char *name, int32_t value) {
    (void)format;
    RECORD("format %s=%d", name, value);
}

void AMediaFormat_setString(AMediaFormat *format, const char *name, const char *value) {
    (void)format;
    RECORD("format %s=%s", name, value);
}

bool AMediaFormat_getInt32(AMediaFormat *format, const char *name, int32_t *out) {
    if (!format || !format->output) {
        return false;
    }
    if (strcmp(name, "width") == 0) {
        *out = format->width;
        return true;
    }
    if (strcmp(name, "height") == 0) {
        *out = format->height;
        return true;
    }
    return false;
}

bool AMediaFormat_getRect(AMediaFormat *format, const char *name, int32_t *left, int32_t *top, int32_t *right,
                          int32_t *bottom) {
    if (!format || !format->output || !format->has_crop || strcmp(name, "crop") != 0) {
        return false;
    }
    *left = format->crop[0];
    *top = format->crop[1];
    *right = format->crop[2];
    *bottom = format->crop[3];
    return true;
}

/* ---- Media codec ------------------------------------------------------------------------------------------ */

AMediaCodec *AMediaCodec_createDecoderByType(const char *mime_type) {
    pthread_mutex_lock(&g_lock);
    if (g_fail_create) {
        record_locked("create-fail %s", mime_type);
        pthread_mutex_unlock(&g_lock);
        return NULL;
    }
    AMediaCodec *codec = calloc(1, sizeof *codec);
    if (!codec) {
        abort();
    }
    snprintf(codec->mime, sizeof codec->mime, "%s", mime_type);
    record_locked("create %s", mime_type);
    g_codec = codec;
    pthread_mutex_unlock(&g_lock);
    return codec;
}

media_status_t AMediaCodec_delete(AMediaCodec *codec) {
    pthread_mutex_lock(&g_lock);
    if (codec->surface) {
        disconnect_locked(codec->surface, FAKE_API_MEDIA);
    }
    if (g_codec == codec) {
        g_codec = NULL;
    }
    record_locked("delete");
    pthread_mutex_unlock(&g_lock);
    free(codec);
    return AMEDIA_OK;
}

media_status_t AMediaCodec_configure(AMediaCodec *codec, const AMediaFormat *format, ANativeWindow *surface,
                                     AMediaCrypto *crypto, uint32_t flags) {
    (void)format;
    (void)crypto;
    (void)flags;
    pthread_mutex_lock(&g_lock);
    record_locked("configure surface=%d", window_id(surface));
    if (surface && !connect_locked(surface, FAKE_API_MEDIA)) {
        /* nativeWindowConnect fails with -EINVAL, which MediaCodec reports as an unknown error. */
        pthread_mutex_unlock(&g_lock);
        return AMEDIA_ERROR_UNKNOWN;
    }
    codec->configured = true;
    codec->surface = surface;
    pthread_mutex_unlock(&g_lock);
    return AMEDIA_OK;
}

media_status_t AMediaCodec_start(AMediaCodec *codec) {
    pthread_mutex_lock(&g_lock);
    codec->started = true;
    codec->has_reference = false;
    record_locked("start");
    pthread_mutex_unlock(&g_lock);
    return AMEDIA_OK;
}

media_status_t AMediaCodec_stop(AMediaCodec *codec) {
    pthread_mutex_lock(&g_lock);
    codec->started = false;
    codec->n_outputs = 0;
    codec->n_waiting = 0;
    codec->n_held = 0;
    record_locked("stop");
    pthread_mutex_unlock(&g_lock);
    return AMEDIA_OK;
}

media_status_t AMediaCodec_flush(AMediaCodec *codec) {
    pthread_mutex_lock(&g_lock);
    codec->n_outputs = 0;
    codec->n_waiting = 0;
    codec->has_reference = false;
    record_locked("flush");
    pthread_mutex_unlock(&g_lock);
    return AMEDIA_OK;
}

/* Back-pressure: true when the decoder has a free input slot. */
static bool input_slot_free_locked(AMediaCodec *codec) {
    if (!backpressure_locked()) {
        return true;
    }
    tick_locked(codec);
    return codec->n_waiting < g_bp_inputs;
}

/* Calls the input wait hook (the test's clock moves on by the timeout) with the fake's lock released. */
static void input_wait_locked(int64_t timeout_us) {
    void (*wait)(int64_t) = g_input_wait;
    if (wait) {
        pthread_mutex_unlock(&g_lock);
        wait(timeout_us);
        pthread_mutex_lock(&g_lock);
    }
}

ssize_t AMediaCodec_dequeueInputBuffer(AMediaCodec *codec, int64_t timeoutUs) {
    pthread_mutex_lock(&g_lock);
    ssize_t index = AMEDIACODEC_INFO_TRY_AGAIN_LATER;
    if (!codec->started) {
        index = AMEDIA_ERROR_INVALID_OPERATION;
    } else if (g_input_timeouts > 0) {
        g_input_timeouts--;
        input_wait_locked(timeoutUs);
    } else if (input_slot_free_locked(codec)) {
        index = (ssize_t)(codec->next_input++ % 4);
    } else {
        /* Wait the timeout, then look again, like the real call. */
        input_wait_locked(timeoutUs);
        if (input_slot_free_locked(codec)) {
            index = (ssize_t)(codec->next_input++ % 4);
        }
    }
    record_locked("dequeue-input %lld -> %zd", (long long)timeoutUs, index);
    pthread_mutex_unlock(&g_lock);
    return index;
}

uint8_t *AMediaCodec_getInputBuffer(AMediaCodec *codec, size_t idx, size_t *out_size) {
    (void)codec;
    pthread_mutex_lock(&g_lock);
    if (idx >= 4) {
        pthread_mutex_unlock(&g_lock);
        return NULL;
    }
    if (!g_input_buffers[idx]) {
        g_input_buffers[idx] = calloc(1, g_input_size ? g_input_size : 1);
    }
    uint8_t *buffer = g_input_buffers[idx];
    *out_size = g_input_size;
    pthread_mutex_unlock(&g_lock);
    return buffer;
}

media_status_t AMediaCodec_queueInputBuffer(AMediaCodec *codec, size_t idx, off_t offset, size_t size,
                                            uint64_t time, uint32_t flags) {
    (void)flags;
    pthread_mutex_lock(&g_lock);
    record_locked("queue-input %zu size=%zu pts=%llu", idx, size, (unsigned long long)time);
    free(g_last_input);
    g_last_input = malloc(size ? size : 1);
    if (!g_last_input) {
        abort();
    }
    if (size > 0 && idx < 4 && g_input_buffers[idx]) {
        memcpy(g_last_input, g_input_buffers[idx] + offset, size);
    }
    g_last_input_len = size;
    if (has_random_access(codec->mime, g_last_input, size)) {
        codec->has_reference = true;
    }
    bool decodable = !g_needs_reference || codec->has_reference;
    if (backpressure_locked()) {
        if (g_auto_output && decodable && size > 0 && codec->n_waiting < FAKE_OUTPUT_MAX) {
            codec->waiting[codec->n_waiting++] = (int64_t)time;
        }
        tick_locked(codec);
    } else if (g_auto_output && decodable && codec->n_outputs < FAKE_OUTPUT_MAX) {
        codec->outputs[codec->n_outputs++] = (int64_t)time;
    }
    pthread_mutex_unlock(&g_lock);
    return AMEDIA_OK;
}

ssize_t AMediaCodec_dequeueOutputBuffer(AMediaCodec *codec, AMediaCodecBufferInfo *info, int64_t timeoutUs) {
    pthread_mutex_lock(&g_lock);
    if (g_format_pending) {
        g_format_pending = false;
        record_locked("output-format %dx%d", g_out_format.width, g_out_format.height);
        pthread_mutex_unlock(&g_lock);
        return AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED;
    }
    tick_locked(codec);
    if (codec->n_outputs > 0) {
        info->offset = 0;
        info->size = 1;
        info->presentationTimeUs = codec->outputs[0];
        info->flags = 0;
        memmove(codec->outputs, codec->outputs + 1, sizeof codec->outputs[0] * (size_t)(codec->n_outputs - 1));
        codec->n_outputs--;
        ssize_t index = (ssize_t)(codec->next_output++ % 4);
        pthread_mutex_unlock(&g_lock);
        return index;
    }
    pthread_mutex_unlock(&g_lock);
    /* Wait a little like the real call, without making the tests slow: a drain thread must not spin. */
    if (timeoutUs > 0) {
        struct timespec ts = {0, (timeoutUs < 1000 ? timeoutUs : 1000) * 1000};
        nanosleep(&ts, NULL);
    }
    return AMEDIACODEC_INFO_TRY_AGAIN_LATER;
}

AMediaFormat *AMediaCodec_getOutputFormat(AMediaCodec *codec) {
    (void)codec;
    AMediaFormat *format = AMediaFormat_new();
    if (!format) {
        abort();
    }
    pthread_mutex_lock(&g_lock);
    *format = g_out_format;
    pthread_mutex_unlock(&g_lock);
    return format;
}

media_status_t AMediaCodec_releaseOutputBuffer(AMediaCodec *codec, size_t idx, bool render) {
    (void)codec;
    RECORD("release %zu render=%d", idx, render ? 1 : 0);
    return AMEDIA_OK;
}

media_status_t AMediaCodec_releaseOutputBufferAtTime(AMediaCodec *codec, size_t idx, int64_t timestampNs) {
    pthread_mutex_lock(&g_lock);
    record_locked("release-at %zu ts=%lld", idx, (long long)timestampNs);
    if (backpressure_locked() && timestampNs > g_bp_clock() && codec->n_held < FAKE_OUTPUT_MAX) {
        codec->held[codec->n_held++] = timestampNs; /* the window keeps the buffer until its time */
    }
    pthread_mutex_unlock(&g_lock);
    return AMEDIA_OK;
}

media_status_t AMediaCodec_setOutputSurface(AMediaCodec *codec, ANativeWindow *surface) {
    pthread_mutex_lock(&g_lock);
    record_locked("set-surface %d", window_id(surface));
    if (g_fail_set_surface || !surface || !connect_locked(surface, FAKE_API_MEDIA)) {
        pthread_mutex_unlock(&g_lock);
        return AMEDIA_ERROR_INVALID_OPERATION;
    }
    if (codec->surface && codec->surface != surface) {
        disconnect_locked(codec->surface, FAKE_API_MEDIA);
    }
    codec->surface = surface;
    pthread_mutex_unlock(&g_lock);
    return AMEDIA_OK;
}

/* ---- Image reader --------------------------------------------------------------------------------------- */

media_status_t AImageReader_newWithUsage(int32_t width, int32_t height, int32_t format, uint64_t usage,
                                         int32_t maxImages, AImageReader **reader) {
    pthread_mutex_lock(&g_lock);
    if (g_fail_image_reader || !reader || width <= 0 || height <= 0 || maxImages <= 0) {
        record_locked("reader-fail %dx%d", width, height);
        pthread_mutex_unlock(&g_lock);
        return AMEDIA_ERROR_UNKNOWN;
    }
    int id = g_next_reader_id++;
    g_readers++;
    record_locked("reader-new %d %dx%d fmt=%d usage=%llu max=%d", id, width, height, format,
                  (unsigned long long)usage, maxImages);
    pthread_mutex_unlock(&g_lock);
    AImageReader *r = calloc(1, sizeof *r);
    if (!r) {
        abort();
    }
    r->window = fake_window_new(id, width, height);
    *reader = r;
    return AMEDIA_OK;
}

void AImageReader_delete(AImageReader *reader) {
    if (!reader) {
        return;
    }
    pthread_mutex_lock(&g_lock);
    if (reader->window->api != FAKE_API_NONE) {
        /* The real reader would pull the buffers from under a codec still rendering into it. */
        fprintf(stderr, "fake NDK: image reader %d deleted while a codec renders into it\n", reader->window->id);
        abort();
    }
    g_readers--;
    record_locked("reader-delete %d", reader->window->id);
    pthread_mutex_unlock(&g_lock);
    fake_window_free(reader->window);
    free(reader);
}

media_status_t AImageReader_getWindow(AImageReader *reader, ANativeWindow **window) {
    if (!reader || !window) {
        return AMEDIA_ERROR_INVALID_PARAMETER;
    }
    *window = reader->window; /* owned by the reader, like on a device */
    return AMEDIA_OK;
}

/* ---- Log -------------------------------------------------------------------------------------------------- */

int __android_log_write(int prio, const char *tag, const char *text) {
    RECORD("log %d %s: %s", prio, tag, text);
    return 1;
}

int __android_log_vprint(int prio, const char *tag, const char *fmt, va_list ap) {
    char text[FAKE_LINE_MAX];
    vsnprintf(text, sizeof text, fmt, ap);
    return __android_log_write(prio, tag, text);
}

int __android_log_print(int prio, const char *tag, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = __android_log_vprint(prio, tag, fmt, ap);
    va_end(ap);
    return r;
}
