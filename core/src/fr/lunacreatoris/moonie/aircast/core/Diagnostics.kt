package fr.lunacreatoris.moonie.aircast.core

/** The receiver's technical state, as the Diagnostics screen lists it. */
data class Diagnostics(
    /** The app's version name. */
    val appVersion: String,
    /** The native engine's version line (aircast, UxPlay, OpenSSL, libplist, ABI). */
    val nativeVersion: String,
    val deviceId: DeviceId,
    /** Where clients reach the receiver, or null without a network. */
    val address: String?,
    /** Whether the receiver is published over mDNS. */
    val mdnsRegistered: Boolean,
    /** Whether the Wi-Fi multicast lock is held (needed to answer mDNS queries). */
    val multicastLockHeld: Boolean,
    /** Whether the app may draw over other apps (needed to show itself when a client connects). */
    val overlayPermission: Boolean,
    val capabilities: Set<Capability>,
    /** Native events dropped because the queue was full. */
    val droppedEvents: Long,
)
