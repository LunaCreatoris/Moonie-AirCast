/*
 * The JNI bridge (jni_bridge.c) on the host: a fake JavaVM and JNIEnv load it through JNI_OnLoad, which hands
 * over the registered natives, and a fake engine (the aircast.h functions below) records what reaches it. Built
 * against the JDK's jni.h, which the recipe mounts at /jni.
 */
#include <jni.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>

#include <android/native_window_jni.h>

#include "aircast/aircast.h"
#include "audio_aac_mediacodec.h"
#include "audio_aaudio.h"
#include "check.h"
#include "fake_ndk.h"
#include "log_android.h"

/* The fake NDK has no Surface: nativeSetSurface is not exercised here, the symbol only has to link. */
ANativeWindow *ANativeWindow_fromSurface(JNIEnv *env, jobject surface) {
    (void)env;
    (void)surface;
    return NULL;
}

/* ---- Fake engine ------------------------------------------------------------------------------------------ */

static struct {
    int creates;
    bool had_policy;
    int decides;
    ac_engine *decide_engine;
    uint32_t decide_id;
    bool decide_admit;
    int decide_result;
    ac_ports *ports; /* the bridge's own ports, so that a case can swap the video sink */
    int dropped_calls;
    ac_engine *dropped_engine;
    uint64_t dropped;
    int32_t create_log_level;
    int32_t reconfigure_log_level;
} g_engine;

/* The core's process-wide log handler (native/src/core/ac_internal.h), as the bridge installs it. */
static void (*g_log_handler)(int32_t level, const char *message);

void ac_core_set_log_handler(void (*handler)(int32_t level, const char *message)) {
    g_log_handler = handler;
}

static char g_engine_token; /* its address stands for the engine */

ac_engine *ac_create(const ac_config *config, const ac_ports *ports) {
    g_engine.create_log_level = config->log_level;
    g_engine.creates++;
    g_engine.had_policy = ports->policy != NULL;
    g_engine.ports = (ac_ports *)ports; /* the bridge owns a mutable ac_ports: the cast only drops our const */
    return (ac_engine *)&g_engine_token;
}

int ac_start(ac_engine *engine) {
    (void)engine;
    return AC_OK;
}

void ac_stop(ac_engine *engine) {
    (void)engine;
}

void ac_destroy(ac_engine *engine) {
    (void)engine;
}

int ac_decide(ac_engine *engine, uint32_t request_id, bool admit) {
    g_engine.decides++;
    g_engine.decide_engine = engine;
    g_engine.decide_id = request_id;
    g_engine.decide_admit = admit;
    return g_engine.decide_result;
}

void ac_mdns_result(ac_engine *engine, uint32_t token, bool ok) {
    (void)engine;
    (void)token;
    (void)ok;
}

const char *ac_version_string(void) {
    return "test";
}

int ac_disconnect(ac_engine *engine, int32_t session) {
    (void)engine;
    (void)session;
    return AC_OK;
}

static struct {
    int calls;
    ac_engine *engine;
    int result;
} g_pin_cancel;

int ac_pin_cancel(ac_engine *engine) {
    g_pin_cancel.calls++;
    g_pin_cancel.engine = engine;
    return g_pin_cancel.result;
}

int ac_set_muted(ac_engine *engine, bool muted) {
    (void)engine;
    (void)muted;
    return AC_OK;
}

int ac_set_av_offset_ms(ac_engine *engine, int32_t offset_ms) {
    (void)engine;
    (void)offset_ms;
    return AC_OK;
}

int ac_reconfigure(ac_engine *engine, const ac_config *config) {
    (void)engine;
    g_engine.reconfigure_log_level = config->log_level;
    return AC_OK;
}

int ac_store_list(ac_engine *engine, ac_paired_device *out, size_t capacity, size_t *count) {
    (void)engine;
    (void)out;
    (void)capacity;
    *count = 0;
    return AC_OK;
}

int ac_store_remove(ac_engine *engine, const char *device_id) {
    (void)engine;
    (void)device_id;
    return AC_OK;
}

int ac_store_set_blocked(ac_engine *engine, const char *device_id, bool blocked) {
    (void)engine;
    (void)device_id;
    (void)blocked;
    return AC_OK;
}

uint32_t ac_capabilities(void) {
    return 0;
}

/* The core's internal accessor (native/src/core/ac_internal.h). */
uint64_t ac_engine_dropped_events(ac_engine *engine) {
    g_engine.dropped_calls++;
    g_engine.dropped_engine = engine;
    return g_engine.dropped;
}

/* The audio functions of aircast.h, recorded. */
static struct {
    const char *meta[3];
    int32_t meta_generation;
    const uint8_t *cover;      /* the image the fake engine holds, or NULL */
    size_t cover_len;
    size_t cover_grow_to;      /* > 0: the image grows to this size after the first size probe (a race) */
    int cover_calls;
    ac_audio_stats audio;
    int audio_result;
    uint32_t audio_size;
} g_media;

int32_t ac_audio_metadata(ac_engine *engine, char *title, char *artist, char *album, size_t cap) {
    (void)engine;
    char *out[3] = {title, artist, album};
    for (int i = 0; i < 3; i++) {
        snprintf(out[i], cap, "%s", g_media.meta[i] ? g_media.meta[i] : "");
    }
    return g_media.meta_generation;
}

static uint8_t g_cover_big[64];

int32_t ac_cover_art(ac_engine *engine, uint8_t *out, size_t cap, size_t *len) {
    (void)engine;
    g_media.cover_calls++;
    if (g_media.cover_grow_to > 0 && g_media.cover_calls == 2) {
        g_media.cover = g_cover_big; /* a bigger image came in between the size and the copy */
        g_media.cover_len = g_media.cover_grow_to;
        g_media.cover_grow_to = 0;
    }
    *len = g_media.cover_len;
    if (!g_media.cover || g_media.cover_len == 0) {
        return AC_ERR_NOT_FOUND;
    }
    if (!out || cap < g_media.cover_len) {
        return AC_ERR_INVALID;
    }
    memcpy(out, g_media.cover, g_media.cover_len);
    return 5;
}

int ac_audio_stats_get(ac_engine *engine, ac_audio_stats *out) {
    (void)engine;
    g_media.audio_size = out->size;
    if (g_media.audio_result == AC_OK) {
        *out = g_media.audio;
    }
    return g_media.audio_result;
}

/* ---- Fake audio ports (audio_aac_mediacodec.h, audio_aaudio.h) -------------------------------------------- */

struct ac_aac_mc {
    ac_audio_decoder port;
};

struct ac_aaudio {
    ac_pcm_output port;
};

static int g_aac_alive;
static int g_aaudio_alive;

ac_aac_mc *ac_aac_mc_create(const ac_aac_mc_options *options) {
    (void)options;
    ac_aac_mc *dec = calloc(1, sizeof *dec);
    CHECK(dec != NULL);
    dec->port.size = sizeof dec->port;
    dec->port.ctx = dec;
    g_aac_alive++;
    return dec;
}

void ac_aac_mc_destroy(ac_aac_mc *dec) {
    if (dec) {
        g_aac_alive--;
        free(dec);
    }
}

const ac_audio_decoder *ac_aac_mc_decoder(ac_aac_mc *dec) {
    return &dec->port;
}

ac_aaudio *ac_aaudio_create(const ac_aaudio_options *options) {
    (void)options;
    ac_aaudio *out = calloc(1, sizeof *out);
    CHECK(out != NULL);
    out->port.size = sizeof out->port;
    out->port.ctx = out;
    g_aaudio_alive++;
    return out;
}

void ac_aaudio_destroy(ac_aaudio *out) {
    if (out) {
        g_aaudio_alive--;
        free(out);
    }
}

const ac_pcm_output *ac_aaudio_output(ac_aaudio *out) {
    return &out->port;
}

/* ---- Fake video sink -------------------------------------------------------------------------------------- */

static ac_video_stats g_stats;  /* what the fake sink reports */
static uint32_t g_stats_size;   /* the size the bridge passed in */
static int g_stats_calls;

static void fake_stats(void *ctx, ac_video_stats *out) {
    (void)ctx;
    g_stats_calls++;
    g_stats_size = out->size;
    *out = g_stats;
}

static ac_video_sink g_fake_sink;

/* Points the engine's video port (the bridge's own ac_ports) at the fake sink. */
static void use_fake_sink(void) {
    g_fake_sink = *g_engine.ports->video;
    g_fake_sink.stats = fake_stats;
    g_engine.ports->video = &g_fake_sink;
}

/* ---- Fake VM ---------------------------------------------------------------------------------------------- */

static struct JNINativeInterface_ g_env_fns;
static JNIEnv g_env = &g_env_fns;
static struct JNIInvokeInterface_ g_vm_fns;
static JavaVM g_vm_obj = &g_vm_fns;
static char g_class_token;
static JNINativeMethod g_natives[32];
static jint g_native_count;

static jint fake_get_env(JavaVM *vm, void **env, jint version) {
    (void)vm;
    (void)version;
    *env = &g_env;
    return JNI_OK;
}

static jclass fake_find_class(JNIEnv *env, const char *name) {
    (void)env;
    (void)name;
    return (jclass)&g_class_token;
}

static void fake_delete_local_ref(JNIEnv *env, jobject ref) {
    (void)env;
    (void)ref;
}

/* Long arrays: a small pool the bridge's NewLongArray draws from. */
typedef struct fake_long_array {
    jsize len;
    jlong values[16];
} fake_long_array;

static fake_long_array g_arrays[8];
static int g_array_count;

static jlongArray fake_new_long_array(JNIEnv *env, jsize len) {
    (void)env;
    CHECK(len >= 0 && len <= 16);
    CHECK(g_array_count < 8);
    fake_long_array *a = &g_arrays[g_array_count++];
    memset(a, 0, sizeof *a);
    a->len = len;
    return (jlongArray)a;
}

static void fake_set_long_array_region(JNIEnv *env, jlongArray array, jsize start, jsize len, const jlong *buf) {
    (void)env;
    fake_long_array *a = (fake_long_array *)array;
    CHECK(start >= 0 && len >= 0 && start + len <= a->len);
    memcpy(&a->values[start], buf, (size_t)len * sizeof *buf);
}

static jint fake_register_natives(JNIEnv *env, jclass cls, const JNINativeMethod *methods, jint count) {
    (void)env;
    (void)cls;
    CHECK(count <= (jint)(sizeof g_natives / sizeof g_natives[0]));
    memcpy(g_natives, methods, (size_t)count * sizeof *methods);
    g_native_count = count;
    return JNI_OK;
}

/* Strings: NewString keeps the UTF-16 text (ASCII in these cases) as a C string. */
typedef struct fake_string {
    char text[256];
} fake_string;

static fake_string g_strings[16];
static int g_string_count;

static jstring fake_new_string(JNIEnv *env, const jchar *chars, jsize len) {
    (void)env;
    CHECK(g_string_count < 16);
    CHECK(len >= 0 && len < 256);
    fake_string *f = &g_strings[g_string_count++];
    for (jsize i = 0; i < len; i++) {
        f->text[i] = (char)chars[i];
    }
    f->text[len] = '\0';
    return (jstring)f;
}

/* Object arrays of strings, and byte arrays. */
typedef struct fake_object_array {
    jsize len;
    jobject items[8];
} fake_object_array;

static fake_object_array g_object_arrays[4];
static int g_object_array_count;

static jobjectArray fake_new_object_array(JNIEnv *env, jsize len, jclass cls, jobject init) {
    (void)env;
    (void)cls;
    (void)init;
    CHECK(len >= 0 && len <= 8);
    CHECK(g_object_array_count < 4);
    fake_object_array *a = &g_object_arrays[g_object_array_count++];
    memset(a, 0, sizeof *a);
    a->len = len;
    return (jobjectArray)a;
}

static void fake_set_object_array_element(JNIEnv *env, jobjectArray array, jsize index, jobject value) {
    (void)env;
    fake_object_array *a = (fake_object_array *)array;
    CHECK(index >= 0 && index < a->len);
    a->items[index] = value;
}

static const char *array_text(jobjectArray array, jsize index) {
    return ((fake_string *)((fake_object_array *)array)->items[index])->text;
}

typedef struct fake_byte_array {
    jsize len;
    jbyte values[64];
} fake_byte_array;

static fake_byte_array g_byte_array;

static jbyteArray fake_new_byte_array(JNIEnv *env, jsize len) {
    (void)env;
    CHECK(len >= 0 && len <= 64);
    memset(&g_byte_array, 0, sizeof g_byte_array);
    g_byte_array.len = len;
    return (jbyteArray)&g_byte_array;
}

static void fake_set_byte_array_region(JNIEnv *env, jbyteArray array, jsize start, jsize len, const jbyte *buf) {
    (void)env;
    fake_byte_array *a = (fake_byte_array *)array;
    CHECK(start >= 0 && len >= 0 && start + len <= a->len);
    memcpy(&a->values[start], buf, (size_t)len);
}

/* The listener: its methods are looked up by name and signature; each call is recorded. */
static char g_listener_token;
static const char *g_missing_method; /* a method GetMethodID does not find, or NULL */
static bool g_throw;                 /* the next listener call throws */
static bool g_pending_exception;

typedef struct listener_method {
    const char *name;
    const char *signature;
} listener_method;

static const listener_method g_listener_methods[] = {
    {"onEvent", "(IIIILjava/lang/String;Ljava/lang/String;)V"},
    {"mdnsRegister", "(ILjava/lang/String;Ljava/lang/String;I[B)V"},
    {"mdnsUnregister", "(I)V"},
};

#define LISTENER_METHODS ((int)(sizeof g_listener_methods / sizeof g_listener_methods[0]))

static struct {
    int count;
    const char *method;
} g_calls;

static jclass fake_get_object_class(JNIEnv *env, jobject obj) {
    (void)env;
    CHECK(obj == (jobject)&g_listener_token);
    return (jclass)&g_class_token;
}

static jmethodID fake_get_method_id(JNIEnv *env, jclass cls, const char *name, const char *signature) {
    (void)env;
    (void)cls;
    if (g_missing_method && strcmp(name, g_missing_method) == 0) {
        g_pending_exception = true; /* NoSuchMethodError */
        return NULL;
    }
    for (int i = 0; i < LISTENER_METHODS; i++) {
        if (strcmp(g_listener_methods[i].name, name) == 0 && strcmp(g_listener_methods[i].signature, signature) == 0) {
            return (jmethodID)&g_listener_methods[i];
        }
    }
    CHECK(!"unknown listener method or signature");
    return NULL;
}

static void fake_call_void_method(JNIEnv *env, jobject obj, jmethodID id, ...) {
    (void)env;
    CHECK(obj == (jobject)&g_listener_token);
    const listener_method *m = (const listener_method *)id;
    g_calls.count++;
    g_calls.method = m->name;
    if (g_throw) {
        g_throw = false;
        g_pending_exception = true;
    }
}

static jboolean fake_exception_check(JNIEnv *env) {
    (void)env;
    return g_pending_exception ? JNI_TRUE : JNI_FALSE;
}

static void fake_exception_describe(JNIEnv *env) {
    (void)env;
}

static void fake_exception_clear(JNIEnv *env) {
    (void)env;
    g_pending_exception = false;
}

static jobject fake_new_ref(JNIEnv *env, jobject obj) {
    (void)env;
    return obj;
}

static void fake_delete_global_ref(JNIEnv *env, jobject obj) {
    (void)env;
    (void)obj;
}

/* Loads the bridge and returns the registered native called name. */
static void *native(const char *name) {
    for (jint i = 0; i < g_native_count; i++) {
        if (strcmp(g_natives[i].name, name) == 0) {
            return g_natives[i].fnPtr;
        }
    }
    CHECK(!"native not registered");
    return NULL;
}

typedef jlong (*create_fn)(JNIEnv *, jclass, jstring, jstring, jstring, jint, jint, jint, jint, jint);
typedef jint (*decide_fn)(JNIEnv *, jclass, jlong, jint, jboolean);
typedef void (*destroy_fn)(JNIEnv *, jclass, jlong);
typedef jlongArray (*video_stats_fn)(JNIEnv *, jclass, jlong);
typedef jlong (*dropped_fn)(JNIEnv *, jclass, jlong);

static jlong load_and_create(void) {
    memset(&g_engine, 0, sizeof g_engine);
    memset(&g_media, 0, sizeof g_media);
    memset(&g_calls, 0, sizeof g_calls);
    g_array_count = 0;
    g_string_count = 0;
    g_object_array_count = 0;
    g_missing_method = NULL;
    g_throw = false;
    g_pending_exception = false;
    g_env_fns.NewString = fake_new_string;
    g_env_fns.NewObjectArray = fake_new_object_array;
    g_env_fns.SetObjectArrayElement = fake_set_object_array_element;
    g_env_fns.NewByteArray = fake_new_byte_array;
    g_env_fns.SetByteArrayRegion = fake_set_byte_array_region;
    g_env_fns.GetObjectClass = fake_get_object_class;
    g_env_fns.GetMethodID = fake_get_method_id;
    g_env_fns.CallVoidMethod = fake_call_void_method;
    g_env_fns.ExceptionCheck = fake_exception_check;
    g_env_fns.ExceptionDescribe = fake_exception_describe;
    g_env_fns.ExceptionClear = fake_exception_clear;
    g_env_fns.NewLocalRef = fake_new_ref;
    g_env_fns.NewGlobalRef = fake_new_ref;
    g_env_fns.DeleteGlobalRef = fake_delete_global_ref;
    g_env_fns.NewLongArray = fake_new_long_array;
    g_env_fns.SetLongArrayRegion = fake_set_long_array_region;
    g_env_fns.FindClass = fake_find_class;
    g_env_fns.DeleteLocalRef = fake_delete_local_ref;
    g_env_fns.RegisterNatives = fake_register_natives;
    g_vm_fns.GetEnv = fake_get_env;
    CHECK_EQ_INT(JNI_OnLoad(&g_vm_obj, NULL), JNI_VERSION_1_6);
    create_fn create = (create_fn)native("nativeCreate");
    /* Absent strings read as "": the fake engine accepts any configuration. */
    jlong handle = create(&g_env, NULL, NULL, NULL, NULL, 1 /* ASK */, 1920, 1080, 60, 0);
    CHECK(handle != 0);
    CHECK_EQ_INT(g_engine.creates, 1);
    return handle;
}

static void unload(jlong handle) {
    ((destroy_fn)native("nativeDestroy"))(&g_env, NULL, handle);
    CHECK_EQ_INT(g_aac_alive, 0);
    CHECK_EQ_INT(g_aaudio_alive, 0);
}

typedef jint (*start_fn)(JNIEnv *, jclass, jlong, jobject);

/* nativeStart with the fake listener. */
static jint start(jlong handle) {
    return ((start_fn)native("nativeStart"))(&g_env, NULL, handle, (jobject)&g_listener_token);
}

/* ---- Cases ------------------------------------------------------------------------------------------------ */

/* The engine owns the ASK wait: the bridge gives it no blocking policy hook. */
static void test_create_passes_no_policy(void) {
    jlong handle = load_and_create();
    CHECK(!g_engine.had_policy);
    unload(handle);
}

/* nativeDecide reaches ac_decide with the request and the answer, and returns its result. */
static void test_decide_forwards_to_ac_decide(void) {
    jlong handle = load_and_create();
    decide_fn decide = (decide_fn)native("nativeDecide");
    g_engine.decide_result = AC_OK;
    CHECK_EQ_INT(decide(&g_env, NULL, handle, 7, JNI_TRUE), AC_OK);
    CHECK_EQ_INT(g_engine.decides, 1);
    CHECK(g_engine.decide_engine == (ac_engine *)&g_engine_token);
    CHECK_EQ_INT(g_engine.decide_id, 7);
    CHECK(g_engine.decide_admit);
    g_engine.decide_result = AC_ERR_NOT_FOUND; /* unknown, answered or timed out */
    CHECK_EQ_INT(decide(&g_env, NULL, handle, 8, JNI_FALSE), AC_ERR_NOT_FOUND);
    CHECK_EQ_INT(g_engine.decides, 2);
    CHECK_EQ_INT(g_engine.decide_id, 8);
    CHECK(!g_engine.decide_admit);
    unload(handle);
}

/* A handle of 0 is refused without reaching the engine. */
static void test_decide_refuses_null_handle(void) {
    jlong handle = load_and_create();
    decide_fn decide = (decide_fn)native("nativeDecide");
    CHECK_EQ_INT(decide(&g_env, NULL, 0, 7, JNI_TRUE), AC_ERR_INVALID);
    CHECK_EQ_INT(g_engine.decides, 0);
    unload(handle);
}

/* nativeVideoStats returns the video sink's figures in the documented order. */
static void test_video_stats_pass_through(void) {
    jlong handle = load_and_create();
    use_fake_sink();
    g_stats = (ac_video_stats){sizeof g_stats, AC_CODEC_H265, 2532, 1170, 1000, 990, 7, 5994, 12345, 16700};
    fake_long_array *a = (fake_long_array *)((video_stats_fn)native("nativeVideoStats"))(&g_env, NULL, handle);
    CHECK(a != NULL);
    CHECK_EQ_INT(g_stats_calls, 1);
    CHECK_EQ_INT(g_stats_size, sizeof(ac_video_stats));
    CHECK_EQ_INT(a->len, 9);
    const jlong want[9] = {AC_CODEC_H265, 2532, 1170, 1000, 990, 7, 5994, 12345, 16700};
    for (int i = 0; i < 9; i++) {
        CHECK_EQ_INT(a->values[i], want[i]);
    }
    unload(handle);
}

/* Counters past the range of a Java long are clamped, never wrapped to negative values. */
static void test_video_stats_clamps_counters(void) {
    jlong handle = load_and_create();
    use_fake_sink();
    g_stats = (ac_video_stats){sizeof g_stats, AC_CODEC_H264, 1920, 1080, UINT64_MAX, 1, UINT64_MAX, 6000, 0, 0};
    fake_long_array *a = (fake_long_array *)((video_stats_fn)native("nativeVideoStats"))(&g_env, NULL, handle);
    CHECK_EQ_INT(a->len, 9);
    CHECK_EQ_INT(a->values[3], INT64_MAX);
    CHECK_EQ_INT(a->values[5], INT64_MAX);
    unload(handle);
}

/* With no stream the real MediaCodec sink reports zeros: codec 0 means no stream. */
static void test_video_stats_zero_without_stream(void) {
    jlong handle = load_and_create();
    fake_long_array *a = (fake_long_array *)((video_stats_fn)native("nativeVideoStats"))(&g_env, NULL, handle);
    CHECK(a != NULL);
    CHECK_EQ_INT(a->len, 9);
    for (int i = 0; i < 9; i++) {
        CHECK_EQ_INT(a->values[i], 0);
    }
    unload(handle);
}

/* A handle of 0 gives an empty array without touching any sink. */
static void test_video_stats_null_handle(void) {
    jlong handle = load_and_create();
    use_fake_sink();
    fake_long_array *a = (fake_long_array *)((video_stats_fn)native("nativeVideoStats"))(&g_env, NULL, 0);
    CHECK(a != NULL);
    CHECK_EQ_INT(a->len, 0);
    CHECK_EQ_INT(g_stats_calls, 0);
    unload(handle);
}

/* nativeDroppedEvents is the engine queue's drop count, clamped to a Java long. */
static void test_dropped_events_pass_through(void) {
    jlong handle = load_and_create();
    dropped_fn dropped = (dropped_fn)native("nativeDroppedEvents");
    g_engine.dropped = 1234567890123ull;
    CHECK_EQ_INT(dropped(&g_env, NULL, handle), 1234567890123ll);
    CHECK_EQ_INT(g_engine.dropped_calls, 1);
    CHECK(g_engine.dropped_engine == (ac_engine *)&g_engine_token);
    g_engine.dropped = UINT64_MAX;
    CHECK_EQ_INT(dropped(&g_env, NULL, handle), INT64_MAX);
    unload(handle);
}

/* A handle of 0 gives 0 without reaching the engine. */
static void test_dropped_events_null_handle(void) {
    jlong handle = load_and_create();
    CHECK_EQ_INT(((dropped_fn)native("nativeDroppedEvents"))(&g_env, NULL, 0), 0);
    CHECK_EQ_INT(g_engine.dropped_calls, 0);
    unload(handle);
}

typedef jint (*reconfigure_fn)(JNIEnv *, jclass, jlong, jstring, jint, jint, jint, jint, jint, jint, jint);

#define FLAGS_LOG(level) ((level) << 4) /* jni_bridge.c FLAG_LOG_SHIFT */

/* Without the property, the engine and the bridge run at the level of the flags. */
static void test_log_level_from_flags(void) {
    fake_reset();
    jlong handle = load_and_create(); /* flags 0: errors only */
    CHECK_EQ_INT(g_engine.create_log_level, AC_LOG_ERROR);
    CHECK_EQ_INT(ac_android_log_level(), AC_LOG_ERROR);
    reconfigure_fn reconfigure = (reconfigure_fn)native("nativeReconfigure");
    CHECK_EQ_INT(reconfigure(&g_env, NULL, handle, NULL, 0, 1920, 1080, 60, FLAGS_LOG(AC_LOG_INFO), 30, 0), AC_OK);
    CHECK_EQ_INT(g_engine.reconfigure_log_level, AC_LOG_INFO);
    CHECK_EQ_INT(ac_android_log_level(), AC_LOG_INFO);
    unload(handle);
}

/* debug.aircast.log overrides the flags at create and at reconfigure, without a rebuild. */
static void test_log_level_from_property(void) {
    fake_reset();
    fake_set_property(AC_ANDROID_LOG_PROPERTY, "debug");
    jlong handle = load_and_create();
    CHECK_EQ_INT(g_engine.create_log_level, AC_LOG_DEBUG);
    CHECK_EQ_INT(ac_android_log_level(), AC_LOG_DEBUG);
    fake_set_property(AC_ANDROID_LOG_PROPERTY, "warn");
    reconfigure_fn reconfigure = (reconfigure_fn)native("nativeReconfigure");
    CHECK_EQ_INT(reconfigure(&g_env, NULL, handle, NULL, 0, 1920, 1080, 60, FLAGS_LOG(AC_LOG_INFO), 30, 0), AC_OK);
    CHECK_EQ_INT(g_engine.reconfigure_log_level, AC_LOG_WARN);
    CHECK_EQ_INT(ac_android_log_level(), AC_LOG_WARN);
    unload(handle);
}

/* JNI_OnLoad sends UxPlay's lines to logcat. */
static void test_onload_installs_log_handler(void) {
    fake_reset();
    fake_set_property(AC_ANDROID_LOG_PROPERTY, "debug");
    jlong handle = load_and_create();
    CHECK(g_log_handler == ac_android_log_backend_line);
    int before = fake_count();
    g_log_handler(AC_LOG_DEBUG, "pair-pin-start");
    CHECK_EQ_INT(fake_count(), before + 1);
    CHECK_EQ_STR(fake_line(before), "log 3 aircast: uxplay: pair-pin-start");
    unload(handle);
}

/* ---- Audio ports, and their natives --------------------------------------------------------------------- */

typedef jobjectArray (*metadata_fn)(JNIEnv *, jclass, jlong);
typedef jbyteArray (*cover_fn)(JNIEnv *, jclass, jlong);
typedef jlongArray (*audio_stats_fn)(JNIEnv *, jclass, jlong);

/* The engine gets the AAC decoder and the PCM output, at the full ac_ports size. */
static void test_create_wires_audio_ports(void) {
    jlong handle = load_and_create();
    const ac_ports *ports = g_engine.ports;
    CHECK_EQ_INT(ports->size, sizeof(ac_ports));
    CHECK(ports->store == NULL); /* the built-in file store */
    CHECK(ports->audio_decoder != NULL);
    CHECK_EQ_INT(ports->audio_decoder->size, sizeof(ac_audio_decoder));
    CHECK(ports->pcm != NULL);
    CHECK_EQ_INT(ports->pcm->size, sizeof(ac_pcm_output));
    CHECK_EQ_INT(g_aac_alive, 1);
    CHECK_EQ_INT(g_aaudio_alive, 1);
    for (jint i = 0; i < g_native_count; i++) {
        CHECK(strcmp(g_natives[i].name, "nativeHlsReport") != 0); /* no video a client sends is played */
    }
    unload(handle); /* frees both audio ports (checked there) */
}

/* nativeStart looks up every listener method; a missing one is refused. No other method is looked up (the fake
 * fails on an unknown name), so the listener needs nothing for the videos a client sends. */
static void test_start_looks_up_listener_methods(void) {
    jlong handle = load_and_create();
    CHECK_EQ_INT(start(handle), AC_OK);
    unload(handle);
    handle = load_and_create();
    g_missing_method = "mdnsUnregister";
    CHECK_EQ_INT(start(handle), AC_ERR_INVALID);
    CHECK(!g_pending_exception); /* cleared, never left pending */
    unload(handle);
}

/* nativeAudioMetadata: title, artist, album; null when no track is known or for a handle of 0. */
static void test_audio_metadata_strings(void) {
    jlong handle = load_and_create();
    metadata_fn metadata = (metadata_fn)native("nativeAudioMetadata");
    CHECK(metadata(&g_env, NULL, handle) == NULL); /* nothing yet */
    g_media.meta[0] = "Night Drive";
    g_media.meta[1] = "The Band";
    g_media.meta[2] = "";
    g_media.meta_generation = 2;
    jobjectArray a = metadata(&g_env, NULL, handle);
    CHECK(a != NULL);
    CHECK_EQ_INT(((fake_object_array *)a)->len, 3);
    CHECK_EQ_STR(array_text(a, 0), "Night Drive");
    CHECK_EQ_STR(array_text(a, 1), "The Band");
    CHECK_EQ_STR(array_text(a, 2), "");
    g_media.meta[0] = NULL;
    g_media.meta[1] = NULL;
    g_media.meta[2] = "Album only";
    a = metadata(&g_env, NULL, handle);
    CHECK(a != NULL);
    CHECK_EQ_STR(array_text(a, 2), "Album only");
    g_media.meta_generation = AC_ERR_INVALID;
    CHECK(metadata(&g_env, NULL, handle) == NULL);
    CHECK(metadata(&g_env, NULL, 0) == NULL);
    unload(handle);
}

/* nativeCoverArt copies the image, asks again when it grew between the two calls, and is null without one. */
static void test_cover_art_bytes(void) {
    jlong handle = load_and_create();
    cover_fn cover = (cover_fn)native("nativeCoverArt");
    CHECK(cover(&g_env, NULL, handle) == NULL);
    static const uint8_t jpeg[4] = {0xFF, 0xD8, 0xFF, 0xE0};
    g_media.cover = jpeg;
    g_media.cover_len = sizeof jpeg;
    fake_byte_array *b = (fake_byte_array *)cover(&g_env, NULL, handle);
    CHECK(b != NULL);
    CHECK_EQ_INT(b->len, 4);
    CHECK(memcmp(b->values, jpeg, 4) == 0);

    memset(g_cover_big, 0x5A, sizeof g_cover_big);
    g_media.cover_calls = 0;
    g_media.cover_grow_to = 48;
    b = (fake_byte_array *)cover(&g_env, NULL, handle);
    CHECK(b != NULL);
    CHECK_EQ_INT(b->len, 48);
    CHECK_EQ_INT((uint8_t)b->values[47], 0x5A);
    CHECK_EQ_INT(g_media.cover_calls, 4); /* size, copy refused, size again, copy */

    g_media.cover = NULL;
    g_media.cover_len = 0;
    CHECK(cover(&g_env, NULL, handle) == NULL);
    CHECK(cover(&g_env, NULL, 0) == NULL);
    unload(handle);
}

/* nativeAudioStats returns the twelve figures in ac_audio_stats order, clamped; empty when no audio plays. */
static void test_audio_stats_pass_through(void) {
    jlong handle = load_and_create();
    audio_stats_fn stats = (audio_stats_fn)native("nativeAudioStats");
    g_media.audio_result = AC_ERR_NOT_FOUND;
    fake_long_array *a = (fake_long_array *)stats(&g_env, NULL, handle);
    CHECK_EQ_INT(a->len, 0);
    CHECK_EQ_INT(g_media.audio_size, sizeof(ac_audio_stats)); /* the full size is asked */

    g_media.audio_result = AC_OK;
    g_media.audio = (ac_audio_stats){sizeof(ac_audio_stats), AC_AUDIO_AAC_ELD, 44100, 2, UINT64_MAX, 3, -120,
                                     -4500, 85000, 2, 7, -1250, true};
    a = (fake_long_array *)stats(&g_env, NULL, handle);
    CHECK_EQ_INT(a->len, 12);
    const jlong want[12] = {AC_AUDIO_AAC_ELD, 44100, 2, INT64_MAX, 3, -120, -4500, 85000, 2, 7, -1250, 1};
    for (int i = 0; i < 12; i++) {
        CHECK_EQ_INT(a->values[i], want[i]);
    }
    g_media.audio.muted = false;
    a = (fake_long_array *)stats(&g_env, NULL, handle);
    CHECK_EQ_INT(a->values[11], 0);
    a = (fake_long_array *)stats(&g_env, NULL, 0);
    CHECK_EQ_INT(a->len, 0);
    unload(handle);
}

typedef jint (*pin_cancel_fn)(JNIEnv *, jclass, jlong);

/* nativePinCancel forwards to ac_pin_cancel with the engine and returns its answer; a handle of 0 is refused. */
static void test_pin_cancel_forwards(void) {
    jlong handle = load_and_create();
    pin_cancel_fn cancel = (pin_cancel_fn)native("nativePinCancel");
    g_pin_cancel.calls = 0;
    g_pin_cancel.result = AC_OK;
    CHECK_EQ_INT(cancel(&g_env, NULL, handle), AC_OK);
    CHECK_EQ_INT(g_pin_cancel.calls, 1);
    CHECK(g_pin_cancel.engine == (ac_engine *)&g_engine_token);
    g_pin_cancel.result = AC_ERR_STATE;
    CHECK_EQ_INT(cancel(&g_env, NULL, handle), AC_ERR_STATE);
    CHECK_EQ_INT(cancel(&g_env, NULL, 0), AC_ERR_INVALID);
    CHECK_EQ_INT(g_pin_cancel.calls, 2);
    unload(handle);
}

static const test_case cases[] = {
    {"create_passes_no_policy", test_create_passes_no_policy},
    {"decide_forwards_to_ac_decide", test_decide_forwards_to_ac_decide},
    {"decide_refuses_null_handle", test_decide_refuses_null_handle},
    {"video_stats_pass_through", test_video_stats_pass_through},
    {"video_stats_clamps_counters", test_video_stats_clamps_counters},
    {"video_stats_zero_without_stream", test_video_stats_zero_without_stream},
    {"video_stats_null_handle", test_video_stats_null_handle},
    {"dropped_events_pass_through", test_dropped_events_pass_through},
    {"dropped_events_null_handle", test_dropped_events_null_handle},
    {"log_level_from_flags", test_log_level_from_flags},
    {"log_level_from_property", test_log_level_from_property},
    {"onload_installs_log_handler", test_onload_installs_log_handler},
    {"create_wires_audio_ports", test_create_wires_audio_ports},
    {"start_looks_up_listener_methods", test_start_looks_up_listener_methods},
    {"audio_metadata_strings", test_audio_metadata_strings},
    {"cover_art_bytes", test_cover_art_bytes},
    {"audio_stats_pass_through", test_audio_stats_pass_through},
    {"pin_cancel_forwards", test_pin_cancel_forwards},
};

CHECK_MAIN(cases)
