package fr.lunacreatoris.moonie.aircast.core.ui

import java.util.Locale

/*
 * What the Diagnostics screen shows beyond the engine's own snapshot: facts about the box and its decoders,
 * which the platform layer reads (build properties, the connectivity service, the codec list), and the recent
 * log lines. Language neutral like every UI state: the screen turns these values into words.
 */

/** The box the receiver runs on. */
data class BoxInfo(
    /** The device model, as the system reports it. */
    val model: String,
    /** The Android release, e.g. "11". */
    val androidRelease: String,
)

/** How the box reaches the network. */
enum class NetworkLink {
    Ethernet,
    WiFi,
}

/** Where a decoder comes from. */
enum class DecoderKind {
    /** A hardware decoder of the box. */
    Hardware,

    /** A software decoder of the system. */
    Software,

    /** A decoder shipped inside the app (ALAC). */
    Bundled,
}

data class DecoderInfo(
    /** The format, e.g. "H.264" or "AAC-ELD". */
    val format: String,
    val kind: DecoderKind,
    /** Whether it decodes video: a video decoder in software cannot keep up and shows as a warning. */
    val video: Boolean,
)

enum class LogLevel {
    Info,
    Warning,
    Error,
}

data class LogLine(
    /** The local time of day, in seconds since midnight (0..86399), so no clock is read while drawing. */
    val timeOfDayS: Int,
    val level: LogLevel,
    /** The line as the engine or the app wrote it. */
    val message: String,
) {
    init {
        require(timeOfDayS in 0 until SECONDS_PER_DAY) { "time of day out of range: $timeOfDayS" }
    }

    /** The time of day as HH:MM:SS, in ASCII digits whatever the locale. */
    val clock: String
        get() = String.format(Locale.ROOT, "%02d:%02d:%02d", timeOfDayS / 3600, timeOfDayS / 60 % 60, timeOfDayS % 60)

    private companion object {
        const val SECONDS_PER_DAY = 86_400
    }
}

/** The platform's part of the Diagnostics screen. Every part may be unknown (null or empty). */
data class PlatformDiagnostics(
    val box: BoxInfo? = null,
    /** Null when the link kind is unknown or there is no network. */
    val link: NetworkLink? = null,
    val decoders: List<DecoderInfo> = emptyList(),
    /** Oldest first, newest last, as the screen lists them. */
    val logs: List<LogLine> = emptyList(),
)

/** Whether clients can find the receiver. */
enum class Discovery {
    /** Published over mDNS, with the multicast lock held to answer queries. */
    Announced,

    /** Published, but without the multicast lock: some clients will not find it. */
    NoMulticast,

    /** Not published. */
    NotAnnounced,
}

/** Discovery as the Diagnostics screen states it. */
val DiagnosticsUiState.discovery: Discovery
    get() = when {
        !mdnsRegistered -> Discovery.NotAnnounced
        !multicastLockHeld -> Discovery.NoMulticast
        else -> Discovery.Announced
    }
