package fr.lunacreatoris.moonie.aircast.engine

/** What the engine reads from the platform for its states and its diagnostics. */
interface EngineEnvironment {
    /** The app's version name. */
    val appVersion: String

    /** Where clients reach the receiver (an IPv4 address), or null without a network. */
    fun address(): String?

    /** Whether the Wi-Fi multicast lock is held. */
    fun multicastLockHeld(): Boolean

    /** Whether the app may draw over other apps. */
    fun overlayAllowed(): Boolean
}
