/*
 * JNI bridge between the Kotlin class fr.lunacreatoris.moonie.aircast.nativebridge.AircastNative and the native
 * engine (aircast.h). Kept thin: it converts arguments, owns the platform ports (events, mDNS, video, AAC decoder,
 * PCM output) and forwards everything else to the engine. Access mode ASK is the engine's: it emits
 * AC_EV_ADMIT_REQUEST and waits itself; nativeDecide hands the user's answer to ac_decide.
 *
 * Kotlin side (the natives are registered by JNI_OnLoad, so a mismatch fails when the library loads):
 *
 *   object AircastNative {
 *       @JvmStatic external fun nativeCreate(name: String, deviceId: String, filesDir: String, accessMode: Int,
 *                                            maxW: Int, maxH: Int, maxFps: Int, flags: Int): Long
 *       @JvmStatic external fun nativeStart(handle: Long, listener: NativeListener): Int
 *       @JvmStatic external fun nativeStop(handle: Long)
 *       @JvmStatic external fun nativeDestroy(handle: Long)
 *       @JvmStatic external fun nativeSetSurface(handle: Long, surface: android.view.Surface?)
 *       @JvmStatic external fun nativeMdnsResult(handle: Long, token: Int, ok: Boolean)
 *       @JvmStatic external fun nativeDecide(handle: Long, requestId: Int, admit: Boolean): Int
 *       @JvmStatic external fun nativeVersion(): String
 *       @JvmStatic external fun nativeDisconnect(handle: Long, session: Int): Int
 *       @JvmStatic external fun nativeSetMuted(handle: Long, muted: Boolean): Int
 *       @JvmStatic external fun nativeSetAvOffset(handle: Long, offsetMs: Int): Int
 *       @JvmStatic external fun nativeReconfigure(handle: Long, name: String, accessMode: Int, maxW: Int, maxH: Int,
 *                                                 maxFps: Int, flags: Int, pairExpiryDays: Int,
 *                                                 avOffsetMs: Int): Int
 *       @JvmStatic external fun nativeListPaired(handle: Long): Array<String>
 *       @JvmStatic external fun nativeRemovePaired(handle: Long, deviceId: String): Int
 *       @JvmStatic external fun nativeSetBlocked(handle: Long, deviceId: String, blocked: Boolean): Int
 *       @JvmStatic external fun nativeCapabilities(): Int
 *       @JvmStatic external fun nativeVideoStats(handle: Long): LongArray
 *       @JvmStatic external fun nativeDroppedEvents(handle: Long): Long
 *       @JvmStatic external fun nativeAudioMetadata(handle: Long): Array<String>?
 *       @JvmStatic external fun nativeCoverArt(handle: Long): ByteArray?
 *       @JvmStatic external fun nativeAudioStats(handle: Long): LongArray
 *       @JvmStatic external fun nativePinCancel(handle: Long): Int
 *   }
 *
 *   interface NativeListener {   // fr.lunacreatoris.moonie.aircast.nativebridge.NativeListener
 *       fun onEvent(type: Int, session: Int, i0: Int, i1: Int, s0: String, s1: String)
 *       fun mdnsRegister(token: Int, name: String, regtype: String, port: Int, txt: ByteArray)
 *       fun mdnsUnregister(token: Int)
 *   }
 *
 * - flags: bit 0 offer H.265, bit 1 takeover, bits 4..7 log level (ac_log_level, 0 = errors only). The system
 *   property debug.aircast.log (AC_ANDROID_LOG_PROPERTY), read by nativeCreate and nativeReconfigure, overrides
 *   that level for both the bridge and UxPlay, whose lines go to logcat with an "uxplay: " prefix.
 * - Int results are AC_OK (0) or a negative AC_ERR_* code. A handle of 0 (nativeCreate failed) is refused.
 * - nativeListPaired returns six strings per device: deviceId, pubkeyB64, name, pairedAt, expiresAt (seconds since
 *   the epoch, decimal; expiresAt "0" = never) and blocked ("1" or "0").
 * - nativeVideoStats returns the video sink's figures (ac_video_stats), nine values in this order: codec
 *   (ac_codec, 0 when no stream), width, height, framesIn, framesOut, framesDropped, fpsX100, bitrateKbps,
 *   decodeLatencyUs. A handle of 0 gives an empty array.
 * - nativeDroppedEvents returns how many events the engine queue dropped (0 for a handle of 0).
 * - The engine gets two audio ports: the AMediaCodec AAC decoder (audio_aac_mediacodec.h) and the AAudio PCM
 *   output (audio_aaudio.h).
 * - nativeAudioMetadata returns METADATA_COUNT (3) strings, title, artist and album, or null when no track is
 *   known (all three empty) or for a handle of 0.
 * - nativeCoverArt returns the cover image as the client sent it (JPEG or PNG), or null when there is none.
 * - nativeAudioStats returns the audio figures (ac_audio_stats), AUDIO_STATS_COUNT (12) values in this order:
 *   codec (ac_audio_codec), sampleRate, channels, packetsIn, packetsDropped, avOffsetMs, syncErrorUs, latencyUs,
 *   underruns, corrections, volumeDbX100, muted (1 or 0). Empty when no audio plays or for a handle of 0.
 * - Unsigned counters past the range of a Java long are clamped to Long.MAX_VALUE.
 * - The listener is called on native threads attached to the VM (the engine's event dispatcher, connection
 *   threads). It must return quickly and must not call nativeStop or nativeDestroy from inside a callback (post
 *   to another thread): they wait for those same threads.
 * - Under filesDir the engine keeps its key pair (aircast.key) and its paired client store (paired-clients.txt).
 */
#include <jni.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <android/native_window_jni.h>

#include "aircast/aircast.h"
#include "audio_aac_mediacodec.h"
#include "audio_aaudio.h"
#include "jni_text.h"
#include "log_android.h"
#include "video_mediacodec.h"

#define CLASS_NAME "fr/lunacreatoris/moonie/aircast/nativebridge/AircastNative"

#define FLAG_H265 (1 << 0)
#define FLAG_TAKEOVER (1 << 1)
#define FLAG_LOG_SHIFT 4
#define FLAG_LOG_MASK 0xF

#define KEY_FILE "aircast.key"
#define STORE_FILE "paired-clients.txt"
#define PATH_MAX_LEN 1024
#define TEXT_MAX 512
#define LIST_MAX 1024
#define DEFAULT_RESET_TIMEOUT_S 15
#define DEFAULT_PAIR_EXPIRY_DAYS 30
#define VIDEO_STATS_COUNT 9
#define METADATA_COUNT 3
#define METADATA_TEXT_MAX 1024 /* per field, more than the core keeps */
#define AUDIO_STATS_COUNT 12
#define COVER_TRIES 3 /* the image may change between its size and its copy */

/*
 * From the core's internal interface (native/src/core/ac_internal.h): the queue's drop count is not in the
 * frozen header. libaircast.so links the core statically, so the symbol is always there.
 */
uint64_t ac_engine_dropped_events(ac_engine *engine);
void ac_core_set_log_handler(void (*handler)(int32_t level, const char *message));

static JavaVM *g_vm;
static pthread_key_t g_detach_key;
static pthread_once_t g_detach_once = PTHREAD_ONCE_INIT;

typedef struct bridge {
    ac_engine *engine;
    ac_mc_video *video;
    ac_aac_mc *aac;
    ac_aaudio *pcm;
    ac_event_sink events;
    ac_mdns_port mdns;
    ac_ports ports;
    char name[TEXT_MAX];
    char device_id[AC_DEVICE_ID_MAX];
    char key_path[PATH_MAX_LEN];
    char store_path[PATH_MAX_LEN];
    pthread_mutex_t listener_lock;
    jobject listener; /* global reference, or NULL */
    jmethodID on_event;
    jmethodID mdns_register;
    jmethodID mdns_unregister;
} bridge;

/* ---- Threads and text ------------------------------------------------------------------------------------- */

static void detach_thread(void *vm) {
    (*(JavaVM *)vm)->DetachCurrentThread((JavaVM *)vm);
}

static void make_detach_key(void) {
    pthread_key_create(&g_detach_key, detach_thread);
}

/* The JNIEnv of the calling thread. A native thread is attached once and detached when it exits. */
static JNIEnv *thread_env(void) {
    JNIEnv *env = NULL;
    jint r = (*g_vm)->GetEnv(g_vm, (void **)&env, JNI_VERSION_1_6);
    if (r == JNI_OK) {
        return env;
    }
    if (r != JNI_EDETACHED) {
        return NULL;
    }
    pthread_once(&g_detach_once, make_detach_key);
    JavaVMAttachArgs args = {JNI_VERSION_1_6, "aircast-native", NULL};
    if ((*g_vm)->AttachCurrentThread(g_vm, (void *)&env, &args) != JNI_OK) {
        return NULL;
    }
    pthread_setspecific(g_detach_key, g_vm);
    return env;
}

static jstring new_string_utf8(JNIEnv *env, const char *text) {
    size_t len = text ? strlen(text) : 0;
    size_t units = ac_utf8_to_utf16(text, len, NULL, 0);
    uint16_t stack[256];
    uint16_t *buf = units <= 256 ? stack : malloc(units * sizeof *buf);
    if (!buf) {
        return NULL;
    }
    ac_utf8_to_utf16(text, len, buf, units);
    jstring s = (*env)->NewString(env, (const jchar *)buf, (jsize)units);
    if (buf != stack) {
        free(buf);
    }
    return s;
}

/* Copies a Java string as UTF-8 into out (cut on a character boundary). An absent string gives "". */
static void get_string_utf8(JNIEnv *env, jstring s, char *out, size_t capacity) {
    out[0] = '\0';
    if (!s) {
        return;
    }
    const jchar *chars = (*env)->GetStringChars(env, s, NULL);
    if (!chars) {
        return;
    }
    ac_utf16_to_utf8((const uint16_t *)chars, (size_t)(*env)->GetStringLength(env, s), out, capacity);
    (*env)->ReleaseStringChars(env, s, chars);
}

static void clear_exception(JNIEnv *env, const char *what) {
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionDescribe(env);
        (*env)->ExceptionClear(env);
        ac_android_log(AC_LOG_ERROR, "jni: %s threw", what);
    }
}

/* A local reference to the listener, or NULL. */
static jobject listener_ref(bridge *b, JNIEnv *env) {
    pthread_mutex_lock(&b->listener_lock);
    jobject l = b->listener ? (*env)->NewLocalRef(env, b->listener) : NULL;
    pthread_mutex_unlock(&b->listener_lock);
    return l;
}

/* ---- Ports ------------------------------------------------------------------------------------------------ */

static void port_emit(void *ctx, const ac_event *event) {
    bridge *b = ctx;
    JNIEnv *env = thread_env();
    if (!env) {
        return;
    }
    jobject l = listener_ref(b, env);
    if (!l) {
        return;
    }
    jstring s0 = new_string_utf8(env, event->s0);
    jstring s1 = new_string_utf8(env, event->s1);
    if (s0 && s1) {
        (*env)->CallVoidMethod(env, l, b->on_event, (jint)event->type, (jint)event->session, (jint)event->i0,
                               (jint)event->i1, s0, s1);
    }
    clear_exception(env, "onEvent");
    if (s0) {
        (*env)->DeleteLocalRef(env, s0);
    }
    if (s1) {
        (*env)->DeleteLocalRef(env, s1);
    }
    (*env)->DeleteLocalRef(env, l);
}

static int port_mdns_register(void *ctx, uint32_t token, const char *name, const char *regtype, uint16_t port,
                              const uint8_t *txt, size_t len) {
    bridge *b = ctx;
    JNIEnv *env = thread_env();
    if (!env) {
        return AC_ERR_STATE;
    }
    jobject l = listener_ref(b, env);
    if (!l) {
        return AC_ERR_STATE;
    }
    int result = AC_ERR_NOMEM;
    jstring jname = new_string_utf8(env, name);
    jstring jtype = new_string_utf8(env, regtype);
    jbyteArray jtxt = (*env)->NewByteArray(env, (jsize)len);
    if (jname && jtype && jtxt) {
        (*env)->SetByteArrayRegion(env, jtxt, 0, (jsize)len, (const jbyte *)txt);
        (*env)->CallVoidMethod(env, l, b->mdns_register, (jint)token, jname, jtype, (jint)port, jtxt);
        result = (*env)->ExceptionCheck(env) ? AC_ERR_NETWORK : AC_OK;
    }
    clear_exception(env, "mdnsRegister");
    if (jname) {
        (*env)->DeleteLocalRef(env, jname);
    }
    if (jtype) {
        (*env)->DeleteLocalRef(env, jtype);
    }
    if (jtxt) {
        (*env)->DeleteLocalRef(env, jtxt);
    }
    (*env)->DeleteLocalRef(env, l);
    return result;
}

static void port_mdns_unregister(void *ctx, uint32_t token) {
    bridge *b = ctx;
    JNIEnv *env = thread_env();
    if (!env) {
        return;
    }
    jobject l = listener_ref(b, env);
    if (!l) {
        return;
    }
    (*env)->CallVoidMethod(env, l, b->mdns_unregister, (jint)token);
    clear_exception(env, "mdnsUnregister");
    (*env)->DeleteLocalRef(env, l);
}

/* ---- Helpers ---------------------------------------------------------------------------------------------- */

static bridge *from_handle(jlong handle) {
    return (bridge *)(intptr_t)handle;
}

static void fill_config(ac_config *c, const bridge *b, jint access_mode, jint max_w, jint max_h, jint max_fps,
                        jint flags, uint32_t pair_expiry_days, int32_t av_offset_ms) {
    static const uint16_t legacy_ports[AC_PORT_COUNT] = {7100, 7000, 7001, 7011, 6001, 6000};
    memset(c, 0, sizeof *c);
    c->version = AC_CONFIG_VERSION;
    c->name = b->name;
    c->device_id = b->device_id;
    c->access_mode = access_mode;
    c->keyfile_path = b->key_path;
    c->store_path = b->store_path;
    c->max_w = max_w > 0 ? (uint32_t)max_w : 0;
    c->max_h = max_h > 0 ? (uint32_t)max_h : 0;
    c->max_fps = max_fps > 0 ? (uint32_t)max_fps : 0;
    c->h265 = (flags & FLAG_H265) != 0;
    c->reset_timeout_s = DEFAULT_RESET_TIMEOUT_S;
    c->pair_expiry_days = pair_expiry_days;
    c->av_offset_ms = av_offset_ms;
    c->takeover = (flags & FLAG_TAKEOVER) != 0;
    memcpy(c->ports, legacy_ports, sizeof legacy_ports);
    c->log_level = ac_android_log_level(); /* set just before from the flags and the property */
}

/* Sets the bridge's log level from the flags, or from the system property when it holds a level. */
static void apply_log_level(jint flags) {
    int32_t level = ac_android_log_effective_level((flags >> FLAG_LOG_SHIFT) & FLAG_LOG_MASK);
    ac_android_log_set_level(level);
    ac_android_log(AC_LOG_INFO, "jni: log level %d", (int)level);
}

static void free_bridge(bridge *b) {
    ac_mc_video_destroy(b->video);
    ac_aac_mc_destroy(b->aac);
    ac_aaudio_destroy(b->pcm);
    pthread_mutex_destroy(&b->listener_lock);
    free(b);
}

static void drop_listener(bridge *b, JNIEnv *env) {
    pthread_mutex_lock(&b->listener_lock);
    if (b->listener) {
        (*env)->DeleteGlobalRef(env, b->listener);
        b->listener = NULL;
    }
    pthread_mutex_unlock(&b->listener_lock);
}

/* ---- Natives ---------------------------------------------------------------------------------------------- */

static jlong native_create(JNIEnv *env, jclass cls, jstring name, jstring device_id, jstring files_dir,
                           jint access_mode, jint max_w, jint max_h, jint max_fps, jint flags) {
    (void)cls;
    bridge *b = calloc(1, sizeof *b);
    if (!b) {
        return 0;
    }
    char dir[PATH_MAX_LEN];
    get_string_utf8(env, name, b->name, sizeof b->name);
    get_string_utf8(env, device_id, b->device_id, sizeof b->device_id);
    get_string_utf8(env, files_dir, dir, sizeof dir);
    int key_len = snprintf(b->key_path, sizeof b->key_path, "%s/%s", dir, KEY_FILE);
    int store_len = snprintf(b->store_path, sizeof b->store_path, "%s/%s", dir, STORE_FILE);
    if (key_len < 0 || (size_t)key_len >= sizeof b->key_path || store_len < 0 ||
        (size_t)store_len >= sizeof b->store_path) {
        ac_android_log(AC_LOG_ERROR, "jni: the files folder path is too long");
        free(b);
        return 0; /* a cut path would point at another file */
    }
    apply_log_level(flags);
    if (pthread_mutex_init(&b->listener_lock, NULL) != 0) {
        free(b);
        return 0;
    }
    b->video = ac_mc_video_create(NULL);
    b->aac = ac_aac_mc_create(NULL);
    b->pcm = ac_aaudio_create(NULL);
    if (!b->video || !b->aac || !b->pcm) {
        free_bridge(b);
        return 0;
    }
    b->events = (ac_event_sink){sizeof b->events, b, port_emit};
    b->mdns = (ac_mdns_port){sizeof b->mdns, b, port_mdns_register, port_mdns_unregister};
    /*
     * No policy hook: in ASK mode the engine asks the user through AC_EV_ADMIT_REQUEST and waits itself. The
     * built-in store; AAC goes to AMediaCodec, PCM to AAudio.
     */
    b->ports = (ac_ports){sizeof b->ports, &b->events, &b->mdns, ac_mc_video_sink(b->video), NULL, NULL,
                          ac_aac_mc_decoder(b->aac), ac_aaudio_output(b->pcm)};
    ac_config config;
    fill_config(&config, b, access_mode, max_w, max_h, max_fps, flags, DEFAULT_PAIR_EXPIRY_DAYS, 0);
    b->engine = ac_create(&config, &b->ports);
    if (!b->engine) {
        ac_android_log(AC_LOG_ERROR, "jni: ac_create refused the configuration");
        free_bridge(b);
        return 0;
    }
    return (jlong)(intptr_t)b;
}

static jint native_start(JNIEnv *env, jclass cls, jlong handle, jobject listener) {
    (void)cls;
    bridge *b = from_handle(handle);
    if (!b || !listener) {
        return AC_ERR_INVALID;
    }
    jclass lc = (*env)->GetObjectClass(env, listener);
    jmethodID on_event = (*env)->GetMethodID(env, lc, "onEvent", "(IIIILjava/lang/String;Ljava/lang/String;)V");
    jmethodID reg = (*env)->GetMethodID(env, lc, "mdnsRegister", "(ILjava/lang/String;Ljava/lang/String;I[B)V");
    jmethodID unreg = (*env)->GetMethodID(env, lc, "mdnsUnregister", "(I)V");
    (*env)->DeleteLocalRef(env, lc);
    if (!on_event || !reg || !unreg) {
        clear_exception(env, "listener lookup");
        return AC_ERR_INVALID;
    }
    jobject global = (*env)->NewGlobalRef(env, listener);
    if (!global) {
        return AC_ERR_NOMEM;
    }
    drop_listener(b, env);
    pthread_mutex_lock(&b->listener_lock);
    b->listener = global;
    b->on_event = on_event;
    b->mdns_register = reg;
    b->mdns_unregister = unreg;
    pthread_mutex_unlock(&b->listener_lock);
    return ac_start(b->engine);
}

static void native_stop(JNIEnv *env, jclass cls, jlong handle) {
    (void)env;
    (void)cls;
    bridge *b = from_handle(handle);
    if (!b) {
        return;
    }
    ac_stop(b->engine); /* refuses every waiting ASK request */
}

static void native_destroy(JNIEnv *env, jclass cls, jlong handle) {
    (void)cls;
    bridge *b = from_handle(handle);
    if (!b) {
        return;
    }
    ac_destroy(b->engine);
    drop_listener(b, env);
    free_bridge(b);
}

static void native_set_surface(JNIEnv *env, jclass cls, jlong handle, jobject surface) {
    (void)cls;
    bridge *b = from_handle(handle);
    if (!b) {
        return;
    }
    ANativeWindow *window = surface ? ANativeWindow_fromSurface(env, surface) : NULL;
    ac_mc_video_set_window(b->video, window); /* takes its own reference */
    if (window) {
        ANativeWindow_release(window);
    }
}

static void native_mdns_result(JNIEnv *env, jclass cls, jlong handle, jint token, jboolean ok) {
    (void)env;
    (void)cls;
    bridge *b = from_handle(handle);
    if (b) {
        ac_mdns_result(b->engine, (uint32_t)token, ok == JNI_TRUE);
    }
}

static jint native_decide(JNIEnv *env, jclass cls, jlong handle, jint request_id, jboolean admit) {
    (void)env;
    (void)cls;
    bridge *b = from_handle(handle);
    if (!b) {
        return AC_ERR_INVALID;
    }
    /* The waiting connection thread sits in the engine: ac_decide wakes it. */
    return ac_decide(b->engine, (uint32_t)request_id, admit == JNI_TRUE);
}

static jstring native_version(JNIEnv *env, jclass cls) {
    (void)cls;
    return new_string_utf8(env, ac_version_string());
}

static jint native_disconnect(JNIEnv *env, jclass cls, jlong handle, jint session) {
    (void)env;
    (void)cls;
    bridge *b = from_handle(handle);
    return b ? ac_disconnect(b->engine, session) : AC_ERR_INVALID;
}

static jint native_set_muted(JNIEnv *env, jclass cls, jlong handle, jboolean muted) {
    (void)env;
    (void)cls;
    bridge *b = from_handle(handle);
    return b ? ac_set_muted(b->engine, muted == JNI_TRUE) : AC_ERR_INVALID;
}

static jint native_set_av_offset(JNIEnv *env, jclass cls, jlong handle, jint offset_ms) {
    (void)env;
    (void)cls;
    bridge *b = from_handle(handle);
    if (!b) {
        return AC_ERR_INVALID;
    }
    ac_mc_video_set_av_offset_ms(b->video, offset_ms);
    return ac_set_av_offset_ms(b->engine, offset_ms);
}

static jint native_reconfigure(JNIEnv *env, jclass cls, jlong handle, jstring name, jint access_mode, jint max_w,
                               jint max_h, jint max_fps, jint flags, jint pair_expiry_days, jint av_offset_ms) {
    (void)cls;
    bridge *b = from_handle(handle);
    if (!b) {
        return AC_ERR_INVALID;
    }
    get_string_utf8(env, name, b->name, sizeof b->name);
    apply_log_level(flags);
    ac_mc_video_set_av_offset_ms(b->video, av_offset_ms);
    ac_config config;
    fill_config(&config, b, access_mode, max_w, max_h, max_fps, flags,
                pair_expiry_days > 0 ? (uint32_t)pair_expiry_days : 0, av_offset_ms);
    return ac_reconfigure(b->engine, &config);
}

static jobjectArray native_list_paired(JNIEnv *env, jclass cls, jlong handle) {
    (void)cls;
    bridge *b = from_handle(handle);
    jclass string_class = (*env)->FindClass(env, "java/lang/String");
    if (!string_class) {
        return NULL;
    }
    size_t count = 0;
    ac_paired_device *devices = NULL;
    if (b) {
        ac_paired_device probe;
        if (ac_store_list(b->engine, &probe, 0, &count) != AC_OK) {
            count = 0;
        }
        if (count > LIST_MAX) {
            count = LIST_MAX;
        }
        if (count > 0) {
            devices = calloc(count, sizeof *devices);
            for (size_t i = 0; devices && i < count; i++) {
                devices[i].size = sizeof devices[i];
            }
            size_t total = 0;
            if (!devices || ac_store_list(b->engine, devices, count, &total) != AC_OK) {
                count = 0;
            } else if (total < count) {
                count = total;
            }
        }
    }
    jobjectArray out = (*env)->NewObjectArray(env, (jsize)(count * 6), string_class, NULL);
    for (size_t i = 0; out && i < count; i++) {
        const ac_paired_device *d = &devices[i];
        char paired_at[24];
        char expires_at[24];
        snprintf(paired_at, sizeof paired_at, "%lld", (long long)d->paired_at);
        snprintf(expires_at, sizeof expires_at, "%lld", (long long)d->expires_at);
        const char *fields[6] = {d->device_id, d->pubkey_b64, d->name, paired_at, expires_at, d->blocked ? "1" : "0"};
        for (size_t f = 0; f < 6; f++) {
            jstring s = new_string_utf8(env, fields[f]);
            if (!s) {
                break;
            }
            (*env)->SetObjectArrayElement(env, out, (jsize)(i * 6 + f), s);
            (*env)->DeleteLocalRef(env, s);
        }
    }
    free(devices);
    (*env)->DeleteLocalRef(env, string_class);
    return out;
}

static jint native_remove_paired(JNIEnv *env, jclass cls, jlong handle, jstring device_id) {
    (void)cls;
    bridge *b = from_handle(handle);
    if (!b) {
        return AC_ERR_INVALID;
    }
    char id[AC_DEVICE_ID_MAX];
    get_string_utf8(env, device_id, id, sizeof id);
    return ac_store_remove(b->engine, id);
}

static jint native_set_blocked(JNIEnv *env, jclass cls, jlong handle, jstring device_id, jboolean blocked) {
    (void)cls;
    bridge *b = from_handle(handle);
    if (!b) {
        return AC_ERR_INVALID;
    }
    char id[AC_DEVICE_ID_MAX];
    get_string_utf8(env, device_id, id, sizeof id);
    return ac_store_set_blocked(b->engine, id, blocked == JNI_TRUE);
}

static jint native_capabilities(JNIEnv *env, jclass cls) {
    (void)env;
    (void)cls;
    return (jint)ac_capabilities();
}

static jlong clamp_u64(uint64_t value) {
    return value > (uint64_t)INT64_MAX ? (jlong)INT64_MAX : (jlong)value;
}

static jlongArray native_video_stats(JNIEnv *env, jclass cls, jlong handle) {
    (void)cls;
    bridge *b = from_handle(handle);
    if (!b) {
        return (*env)->NewLongArray(env, 0);
    }
    /* The sink handed to the engine: the MediaCodec sink, which guards its counters with its own lock. */
    const ac_video_sink *sink = b->ports.video;
    ac_video_stats stats;
    memset(&stats, 0, sizeof stats);
    stats.size = sizeof stats;
    if (sink && sink->stats) {
        sink->stats(sink->ctx, &stats);
    }
    const jlong values[VIDEO_STATS_COUNT] = {
        (jlong)stats.codec,
        (jlong)stats.width,
        (jlong)stats.height,
        clamp_u64(stats.frames_in),
        clamp_u64(stats.frames_out),
        clamp_u64(stats.frames_dropped),
        (jlong)stats.fps_x100,
        (jlong)stats.bitrate_kbps,
        (jlong)stats.decode_latency_us,
    };
    jlongArray out = (*env)->NewLongArray(env, VIDEO_STATS_COUNT);
    if (out) {
        (*env)->SetLongArrayRegion(env, out, 0, VIDEO_STATS_COUNT, values);
    }
    return out;
}

static jlong native_dropped_events(JNIEnv *env, jclass cls, jlong handle) {
    (void)env;
    (void)cls;
    bridge *b = from_handle(handle);
    return b ? clamp_u64(ac_engine_dropped_events(b->engine)) : 0;
}

static jobjectArray native_audio_metadata(JNIEnv *env, jclass cls, jlong handle) {
    (void)cls;
    bridge *b = from_handle(handle);
    if (!b) {
        return NULL;
    }
    char fields[METADATA_COUNT][METADATA_TEXT_MAX];
    if (ac_audio_metadata(b->engine, fields[0], fields[1], fields[2], METADATA_TEXT_MAX) < 0 ||
        !(fields[0][0] || fields[1][0] || fields[2][0])) {
        return NULL; /* no track known */
    }
    jclass string_class = (*env)->FindClass(env, "java/lang/String");
    if (!string_class) {
        return NULL;
    }
    jobjectArray out = (*env)->NewObjectArray(env, METADATA_COUNT, string_class, NULL);
    for (jsize i = 0; out && i < METADATA_COUNT; i++) {
        jstring s = new_string_utf8(env, fields[i]);
        if (!s) {
            (*env)->DeleteLocalRef(env, out);
            out = NULL; /* out of memory: the pending exception reaches the caller */
            break;
        }
        (*env)->SetObjectArrayElement(env, out, i, s);
        (*env)->DeleteLocalRef(env, s);
    }
    (*env)->DeleteLocalRef(env, string_class);
    return out;
}

static jbyteArray native_cover_art(JNIEnv *env, jclass cls, jlong handle) {
    (void)cls;
    bridge *b = from_handle(handle);
    if (!b) {
        return NULL;
    }
    for (int attempt = 0; attempt < COVER_TRIES; attempt++) {
        size_t len = 0;
        int32_t rc = ac_cover_art(b->engine, NULL, 0, &len);
        if (rc == AC_ERR_NOT_FOUND || len == 0 || len > AC_COVER_ART_MAX) {
            return NULL;
        }
        uint8_t *buf = malloc(len);
        if (!buf) {
            return NULL;
        }
        size_t copied = 0;
        rc = ac_cover_art(b->engine, buf, len, &copied);
        jbyteArray out = NULL;
        if (rc >= 0 && copied <= len) {
            out = (*env)->NewByteArray(env, (jsize)copied);
            if (out) {
                (*env)->SetByteArrayRegion(env, out, 0, (jsize)copied, (const jbyte *)buf);
            }
        }
        free(buf);
        if (rc >= 0 || rc == AC_ERR_NOT_FOUND) {
            return out;
        }
        /* AC_ERR_INVALID: a bigger image came in between the two calls; ask its size again. */
    }
    return NULL;
}

static jlongArray native_audio_stats(JNIEnv *env, jclass cls, jlong handle) {
    (void)cls;
    bridge *b = from_handle(handle);
    ac_audio_stats audio;
    memset(&audio, 0, sizeof audio);
    audio.size = sizeof audio;
    if (!b || ac_audio_stats_get(b->engine, &audio) != AC_OK) {
        return (*env)->NewLongArray(env, 0);
    }
    const jlong values[AUDIO_STATS_COUNT] = {
        (jlong)audio.codec,
        (jlong)audio.sample_rate,
        (jlong)audio.channels,
        clamp_u64(audio.packets_in),
        clamp_u64(audio.packets_dropped),
        (jlong)audio.av_offset_ms,
        (jlong)audio.sync_error_us,
        (jlong)audio.latency_us,
        clamp_u64(audio.underruns),
        clamp_u64(audio.corrections),
        (jlong)audio.volume_db_x100,
        (jlong)(audio.muted ? 1 : 0),
    };
    jlongArray out = (*env)->NewLongArray(env, AUDIO_STATS_COUNT);
    if (out) {
        (*env)->SetLongArrayRegion(env, out, 0, AUDIO_STATS_COUNT, values);
    }
    return out;
}

/* The user's Cancel on a code on screen: the code stops pairing (ac_pin_cancel). */
static jint native_pin_cancel(JNIEnv *env, jclass cls, jlong handle) {
    (void)env;
    (void)cls;
    bridge *b = from_handle(handle);
    return b ? ac_pin_cancel(b->engine) : AC_ERR_INVALID;
}

/* ---- Registration ----------------------------------------------------------------------------------------- */

static const JNINativeMethod g_methods[] = {
    {"nativeCreate", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;IIIII)J", (void *)native_create},
    {"nativeStart", "(JLfr/lunacreatoris/moonie/aircast/nativebridge/NativeListener;)I", (void *)native_start},
    {"nativeStop", "(J)V", (void *)native_stop},
    {"nativeDestroy", "(J)V", (void *)native_destroy},
    {"nativeSetSurface", "(JLandroid/view/Surface;)V", (void *)native_set_surface},
    {"nativeMdnsResult", "(JIZ)V", (void *)native_mdns_result},
    {"nativeDecide", "(JIZ)I", (void *)native_decide},
    {"nativeVersion", "()Ljava/lang/String;", (void *)native_version},
    {"nativeDisconnect", "(JI)I", (void *)native_disconnect},
    {"nativeSetMuted", "(JZ)I", (void *)native_set_muted},
    {"nativeSetAvOffset", "(JI)I", (void *)native_set_av_offset},
    {"nativeReconfigure", "(JLjava/lang/String;IIIIIII)I", (void *)native_reconfigure},
    {"nativeListPaired", "(J)[Ljava/lang/String;", (void *)native_list_paired},
    {"nativeRemovePaired", "(JLjava/lang/String;)I", (void *)native_remove_paired},
    {"nativeSetBlocked", "(JLjava/lang/String;Z)I", (void *)native_set_blocked},
    {"nativeCapabilities", "()I", (void *)native_capabilities},
    {"nativeVideoStats", "(J)[J", (void *)native_video_stats},
    {"nativeDroppedEvents", "(J)J", (void *)native_dropped_events},
    {"nativeAudioMetadata", "(J)[Ljava/lang/String;", (void *)native_audio_metadata},
    {"nativeCoverArt", "(J)[B", (void *)native_cover_art},
    {"nativeAudioStats", "(J)[J", (void *)native_audio_stats},
    {"nativePinCancel", "(J)I", (void *)native_pin_cancel},
};

JNIEXPORT jint JNI_OnLoad(JavaVM *vm, void *reserved) {
    (void)reserved;
    g_vm = vm;
    ac_core_set_log_handler(ac_android_log_backend_line);
    JNIEnv *env = NULL;
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) {
        return JNI_ERR;
    }
    jclass cls = (*env)->FindClass(env, CLASS_NAME);
    if (!cls) {
        return JNI_ERR;
    }
    jint r = (*env)->RegisterNatives(env, cls, g_methods, (jint)(sizeof g_methods / sizeof g_methods[0]));
    (*env)->DeleteLocalRef(env, cls);
    if (r != JNI_OK) {
        ac_android_log(AC_LOG_ERROR, "jni: RegisterNatives failed for %s", CLASS_NAME);
        return JNI_ERR;
    }
    return JNI_VERSION_1_6;
}
