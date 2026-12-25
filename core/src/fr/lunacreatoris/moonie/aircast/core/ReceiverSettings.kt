package fr.lunacreatoris.moonie.aircast.core

/** Who may connect, with the native ac_access_mode value. */
enum class AccessMode(val nativeValue: Int) {
    /** Unknown clients pair with a PIN shown on screen. */
    PIN(0),

    /** Unknown clients wait for a yes or no on screen. */
    ASK(1),

    /** Anyone on the network may connect. */
    OPEN(2),
}

/** How long a pairing lasts. [days] is null for [Forever]. */
enum class PairingExpiry(val days: Int?) {
    Days1(1),
    Days7(7),
    Days14(14),
    Days30(30),
    Days90(90),
    Forever(null),
}

/** The largest video size offered to clients. [MatchScreen] follows the display's own size. */
enum class Resolution(val width: Int?, val height: Int?) {
    MatchScreen(null, null),
    R3840x2160(3840, 2160),
    R1920x1080(1920, 1080),
    R1280x720(1280, 720),
}

/** The highest frame rate offered to clients. */
enum class MaxFps(val fps: Int) {
    Fps60(60),
    Fps30(30),
}

/**
 * Everything the user can set, as stored. Mute is per session and never stored here.
 * A change of meaning or shape bumps [schemaVersion] and comes with a migration.
 */
data class ReceiverSettings(
    val schemaVersion: Int = SCHEMA_VERSION,
    /** The name the user typed in Rename; null follows the TV's own name (see [nameOn]). */
    val customName: String? = null,
    val access: AccessMode = AccessMode.PIN,
    val pairing: PairingExpiry = PairingExpiry.Days30,
    val takeover: Boolean = false,
    val resolution: Resolution = Resolution.MatchScreen,
    val fps: MaxFps = MaxFps.Fps60,
    val hevc: Boolean = true,
    val avOffsetMs: Int = 0,
    /**
     * The room kept free around the mirrored picture, for a TV that crops its edges: per mille of the screen's
     * shorter side, on every side (50 is 5 %). See [SCREEN_BORDER_RANGE_PERMILLE].
     */
    val screenBorderPermille: Int = 0,
    val coverArt: Boolean = true,
    val nerd: Boolean = false,
    val startOnBoot: Boolean = true,
    val showOnConnect: Boolean = true,
    /** Whether the user answered the update check question (in the question or with the switch). */
    val updateCheckAsked: Boolean = false,
    /** Whether the app may ask GitHub once a day for a newer version: off until the user says yes. */
    val updateCheck: Boolean = false,
    /** When the last update check started (wall clock), or null for never. */
    val updateLastCheckEpochMs: Long? = null,
) {
    /**
     * The name the receiver goes by on a TV called [tvName]: the custom name when the user typed one, else the
     * TV's own name made announceable by [ReceiverName.sanitize] ([DEFAULT_NAME] when nothing that shows is
     * left), so the name the screens show is the name the engine announces.
     */
    fun nameOn(tvName: String): String = customName ?: ReceiverName.sanitize(tvName)

    companion object {
        const val SCHEMA_VERSION: Int = 1

        /** The last-resort name, when neither a custom name nor the TV's own name is known. */
        const val DEFAULT_NAME: String = "Moonie AirCast"

        /** The longest name, in UTF-8 bytes: one DNS label, as published over mDNS. */
        const val NAME_MAX_BYTES: Int = 63

        /** Allowed audio to video offsets, and the step of the control. */
        val AV_OFFSET_RANGE_MS: IntRange = -500..500
        const val AV_OFFSET_STEP_MS: Int = 10

        /**
         * Allowed screen borders, in per mille of the screen's shorter side, and the step of the control: 0 to
         * 10 % by half a percent. Half a percent of a TV's height is a few millimetres, about what a TV that
         * cannot turn its overscan off crops; 10 % covers the worst of them.
         */
        val SCREEN_BORDER_RANGE_PERMILLE: IntRange = 0..100
        const val SCREEN_BORDER_STEP_PERMILLE: Int = 5
    }
}
