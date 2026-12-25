package fr.lunacreatoris.moonie.aircast.nativebridge

import android.util.Log
import android.view.Surface

/**
 * The native engine as the platform code uses it: the same calls as [AircastNative], behind an interface so that
 * tests run the platform code against a fake. Int results are AC_OK (0) or a negative AC_ERR_* code.
 */
interface NativeApi {
    /** Loads libaircast.so once; false when it cannot be loaded (the error is logged). */
    fun load(): Boolean

    fun create(
        name: String,
        deviceId: String,
        filesDir: String,
        accessMode: Int,
        maxW: Int,
        maxH: Int,
        maxFps: Int,
        flags: Int,
    ): Long

    fun start(
        handle: Long,
        listener: NativeListener,
    ): Int

    fun stop(handle: Long)

    fun destroy(handle: Long)

    fun setSurface(
        handle: Long,
        surface: Surface?,
    )

    fun mdnsResult(
        handle: Long,
        token: Int,
        ok: Boolean,
    )

    fun decide(
        handle: Long,
        requestId: Int,
        admit: Boolean,
    ): Int

    fun version(): String

    fun disconnect(
        handle: Long,
        session: Int,
    ): Int

    fun setMuted(
        handle: Long,
        muted: Boolean,
    ): Int

    fun setAvOffset(
        handle: Long,
        offsetMs: Int,
    ): Int

    fun reconfigure(
        handle: Long,
        name: String,
        accessMode: Int,
        maxW: Int,
        maxH: Int,
        maxFps: Int,
        flags: Int,
        pairExpiryDays: Int,
        avOffsetMs: Int,
    ): Int

    fun listPaired(handle: Long): Array<String>

    fun removePaired(
        handle: Long,
        deviceId: String,
    ): Int

    fun setBlocked(
        handle: Long,
        deviceId: String,
        blocked: Boolean,
    ): Int

    fun capabilities(): Int

    /**
     * The video sink's figures, [NativeConstants.VIDEO_STATS_COUNT] values indexed by the STAT_* constants (codec 0
     * when no stream), or an empty array for a handle of 0.
     */
    fun videoStats(handle: Long): LongArray

    /** How many events the native engine queue dropped because it was full. */
    fun droppedEvents(handle: Long): Long

    /** The current track's text, [NativeConstants.METADATA_COUNT] values indexed by METADATA_*, or null when none. */
    fun audioMetadata(handle: Long): Array<String>?

    /** The current cover image (JPEG or PNG bytes), or null when none. */
    fun coverArt(handle: Long): ByteArray?

    /**
     * The audio figures, [NativeConstants.AUDIO_STATS_COUNT] values indexed by the AUDIO_STAT_* constants, or an
     * empty array when no audio plays or for a handle of 0.
     */
    fun audioStats(handle: Long): LongArray

    /** The user's Cancel on a code on screen (ac_pin_cancel): the code stops pairing; PIN_CLEARED follows once. */
    fun pinCancel(handle: Long): Int
}

/** Values shared with native/include/aircast/aircast.h and native/src/android/jni_bridge.c (a test keeps them in step). */
object NativeConstants {
    const val AC_OK = 0
    const val AC_ERR_INVALID = -1
    const val AC_ERR_STATE = -2
    const val AC_ERR_NOMEM = -3
    const val AC_ERR_UNSUPPORTED = -6

    /** AC_SESSION_NONE: no client session, or every session for ac_disconnect. */
    const val AC_SESSION_NONE = -1

    /** jni_bridge.c FLAG_H265: offer H.265 as well as H.264. */
    const val FLAG_H265 = 1 shl 0

    /** jni_bridge.c FLAG_TAKEOVER: a new client may replace the current one. */
    const val FLAG_TAKEOVER = 1 shl 1

    /** jni_bridge.c FLAG_LOG_SHIFT: the ac_log_level sits in bits 4..7. */
    const val FLAG_LOG_SHIFT = 4

    /** ac_log_level AC_LOG_INFO. */
    const val LOG_INFO = 2

    /** jni_bridge.c VIDEO_STATS_COUNT: the length of the nativeVideoStats array, indexed by the STAT_* values. */
    const val VIDEO_STATS_COUNT = 9
    const val STAT_CODEC = 0
    const val STAT_WIDTH = 1
    const val STAT_HEIGHT = 2
    const val STAT_FRAMES_IN = 3
    const val STAT_FRAMES_OUT = 4
    const val STAT_FRAMES_DROPPED = 5
    const val STAT_FPS_X100 = 6
    const val STAT_BITRATE_KBPS = 7
    const val STAT_DECODE_LATENCY_US = 8

    /** nativeAudioMetadata's array: title, artist, album. */
    const val METADATA_COUNT = 3
    const val METADATA_TITLE = 0
    const val METADATA_ARTIST = 1
    const val METADATA_ALBUM = 2

    /** nativeAudioStats' array, in ac_audio_stats order. */
    const val AUDIO_STATS_COUNT = 12
    const val AUDIO_STAT_CODEC = 0
    const val AUDIO_STAT_SAMPLE_RATE = 1
    const val AUDIO_STAT_CHANNELS = 2
    const val AUDIO_STAT_PACKETS_IN = 3
    const val AUDIO_STAT_PACKETS_DROPPED = 4
    const val AUDIO_STAT_AV_OFFSET_MS = 5
    const val AUDIO_STAT_SYNC_ERROR_US = 6
    const val AUDIO_STAT_LATENCY_US = 7
    const val AUDIO_STAT_UNDERRUNS = 8
    const val AUDIO_STAT_CORRECTIONS = 9
    const val AUDIO_STAT_VOLUME_DB_X100 = 10
    const val AUDIO_STAT_MUTED = 11

    /** The native library: libaircast.so. */
    const val LIBRARY = "aircast"

    /** Packs the nativeCreate / nativeReconfigure flags. */
    fun flags(
        hevc: Boolean,
        takeover: Boolean,
        logLevel: Int = LOG_INFO,
    ): Int = (if (hevc) FLAG_H265 else 0) or (if (takeover) FLAG_TAKEOVER else 0) or ((logLevel and 0xF) shl FLAG_LOG_SHIFT)
}

/** [NativeApi] over the real library: loads libaircast.so and delegates every call to [AircastNative]. */
object JniNativeApi : NativeApi {
    private const val TAG = "AircastNative"

    @Volatile private var loaded: Boolean? = null

    /** Why the library could not be loaded, or null. */
    @Volatile var loadError: String? = null
        private set

    @Synchronized
    override fun load(): Boolean {
        loaded?.let { return it }
        val ok =
            try {
                System.loadLibrary(NativeConstants.LIBRARY)
                Log.i(TAG, "loaded lib${NativeConstants.LIBRARY}.so: ${AircastNative.nativeVersion()}")
                true
            } catch (e: UnsatisfiedLinkError) {
                loadError = e.message ?: e.toString()
                Log.e(TAG, "cannot load lib${NativeConstants.LIBRARY}.so", e)
                false
            }
        loaded = ok
        return ok
    }

    override fun create(
        name: String,
        deviceId: String,
        filesDir: String,
        accessMode: Int,
        maxW: Int,
        maxH: Int,
        maxFps: Int,
        flags: Int,
    ): Long = AircastNative.nativeCreate(name, deviceId, filesDir, accessMode, maxW, maxH, maxFps, flags)

    override fun start(
        handle: Long,
        listener: NativeListener,
    ): Int = AircastNative.nativeStart(handle, listener)

    override fun stop(handle: Long) = AircastNative.nativeStop(handle)

    override fun destroy(handle: Long) = AircastNative.nativeDestroy(handle)

    override fun setSurface(
        handle: Long,
        surface: Surface?,
    ) = AircastNative.nativeSetSurface(handle, surface)

    override fun mdnsResult(
        handle: Long,
        token: Int,
        ok: Boolean,
    ) = AircastNative.nativeMdnsResult(handle, token, ok)

    override fun decide(
        handle: Long,
        requestId: Int,
        admit: Boolean,
    ): Int = AircastNative.nativeDecide(handle, requestId, admit)

    override fun version(): String = AircastNative.nativeVersion()

    override fun disconnect(
        handle: Long,
        session: Int,
    ): Int = AircastNative.nativeDisconnect(handle, session)

    override fun setMuted(
        handle: Long,
        muted: Boolean,
    ): Int = AircastNative.nativeSetMuted(handle, muted)

    override fun setAvOffset(
        handle: Long,
        offsetMs: Int,
    ): Int = AircastNative.nativeSetAvOffset(handle, offsetMs)

    override fun reconfigure(
        handle: Long,
        name: String,
        accessMode: Int,
        maxW: Int,
        maxH: Int,
        maxFps: Int,
        flags: Int,
        pairExpiryDays: Int,
        avOffsetMs: Int,
    ): Int = AircastNative.nativeReconfigure(handle, name, accessMode, maxW, maxH, maxFps, flags, pairExpiryDays, avOffsetMs)

    override fun listPaired(handle: Long): Array<String> = AircastNative.nativeListPaired(handle)

    override fun removePaired(
        handle: Long,
        deviceId: String,
    ): Int = AircastNative.nativeRemovePaired(handle, deviceId)

    override fun setBlocked(
        handle: Long,
        deviceId: String,
        blocked: Boolean,
    ): Int = AircastNative.nativeSetBlocked(handle, deviceId, blocked)

    override fun capabilities(): Int = AircastNative.nativeCapabilities()

    override fun videoStats(handle: Long): LongArray = AircastNative.nativeVideoStats(handle)

    override fun droppedEvents(handle: Long): Long = AircastNative.nativeDroppedEvents(handle)

    override fun audioMetadata(handle: Long): Array<String>? = AircastNative.nativeAudioMetadata(handle)

    override fun coverArt(handle: Long): ByteArray? = AircastNative.nativeCoverArt(handle)

    override fun audioStats(handle: Long): LongArray = AircastNative.nativeAudioStats(handle)

    override fun pinCancel(handle: Long): Int = AircastNative.nativePinCancel(handle)
}

/** The ABI field of ac_version_string ("aircast x; UxPlay y; OpenSSL z; libplist w; <ABI>"), or null. */
fun abiOfNativeVersion(version: String?): String? =
    version
        ?.split(';')
        ?.map { it.trim() }
        ?.takeIf { it.size >= 5 }
        ?.last()
        ?.takeIf { it.isNotEmpty() }
