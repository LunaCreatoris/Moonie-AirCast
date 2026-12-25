package fr.lunacreatoris.moonie.aircast.nativebridge

/**
 * What libaircast.so calls back (native/src/android/jni_bridge.c looks these methods up by name and signature).
 *
 * Every call arrives on a native thread attached to the VM (the engine's event dispatcher or a connection
 * thread). An implementation returns quickly and never calls [AircastNative.nativeStop] or
 * [AircastNative.nativeDestroy] from inside a callback: those wait for the very threads that call it.
 */
interface NativeListener {
    /** One engine event: [type] is an AC_EV_* code of native/include/aircast/events.h. */
    fun onEvent(
        type: Int,
        session: Int,
        i0: Int,
        i1: Int,
        s0: String,
        s1: String,
    )

    /** Publishes a service; the outcome goes back later through [AircastNative.nativeMdnsResult] with [token]. */
    fun mdnsRegister(
        token: Int,
        name: String,
        regtype: String,
        port: Int,
        txt: ByteArray,
    )

    /** Withdraws the service published under [token]. */
    fun mdnsUnregister(token: Int)
}
