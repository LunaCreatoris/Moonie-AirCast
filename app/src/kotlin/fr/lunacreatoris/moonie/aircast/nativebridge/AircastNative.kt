package fr.lunacreatoris.moonie.aircast.nativebridge

import android.view.Surface

/**
 * The natives of libaircast.so, registered by its JNI_OnLoad (native/src/android/jni_bridge.c holds the exact
 * signatures in its header comment; a mismatch fails when the library loads).
 *
 * Code never calls this object directly: it goes through [NativeApi], so that tests replace the library with a
 * fake. [JniNativeApi] is the implementation that delegates here.
 */
object AircastNative {
    @JvmStatic external fun nativeCreate(
        name: String,
        deviceId: String,
        filesDir: String,
        accessMode: Int,
        maxW: Int,
        maxH: Int,
        maxFps: Int,
        flags: Int,
    ): Long

    @JvmStatic external fun nativeStart(
        handle: Long,
        listener: NativeListener,
    ): Int

    @JvmStatic external fun nativeStop(handle: Long)

    @JvmStatic external fun nativeDestroy(handle: Long)

    @JvmStatic external fun nativeSetSurface(
        handle: Long,
        surface: Surface?,
    )

    @JvmStatic external fun nativeMdnsResult(
        handle: Long,
        token: Int,
        ok: Boolean,
    )

    @JvmStatic external fun nativeDecide(
        handle: Long,
        requestId: Int,
        admit: Boolean,
    ): Int

    @JvmStatic external fun nativeVersion(): String

    @JvmStatic external fun nativeDisconnect(
        handle: Long,
        session: Int,
    ): Int

    @JvmStatic external fun nativeSetMuted(
        handle: Long,
        muted: Boolean,
    ): Int

    @JvmStatic external fun nativeSetAvOffset(
        handle: Long,
        offsetMs: Int,
    ): Int

    @JvmStatic external fun nativeReconfigure(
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

    @JvmStatic external fun nativeListPaired(handle: Long): Array<String>

    @JvmStatic external fun nativeRemovePaired(
        handle: Long,
        deviceId: String,
    ): Int

    @JvmStatic external fun nativeSetBlocked(
        handle: Long,
        deviceId: String,
        blocked: Boolean,
    ): Int

    @JvmStatic external fun nativeCapabilities(): Int

    @JvmStatic external fun nativeVideoStats(handle: Long): LongArray

    @JvmStatic external fun nativeDroppedEvents(handle: Long): Long

    // Audio. JNI_OnLoad registers them with the other natives; NativeContractTest pins their
    // descriptors.

    @JvmStatic external fun nativeAudioMetadata(handle: Long): Array<String>?

    @JvmStatic external fun nativeCoverArt(handle: Long): ByteArray?

    @JvmStatic external fun nativeAudioStats(handle: Long): LongArray

    @JvmStatic external fun nativePinCancel(handle: Long): Int
}
