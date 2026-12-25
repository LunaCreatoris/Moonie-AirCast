package fr.lunacreatoris.moonie.aircast.core.fake

/**
 * The named situations a [FakeEngine] starts in, one per screen state the tests and goldens need. [id] is the
 * stable name used by test parameters and golden file names.
 */
enum class FakeScenario(val id: String) {
    /** Waiting for a client. */
    Idle("idle"),

    /** A client pairs: a PIN is on screen. */
    Pin("pin"),

    /** A client typed a wrong code: a new PIN is on screen, with the warning. */
    WrongPin("wrong-pin"),

    /** Access mode Ask: a client waits for a yes or no. */
    Ask("ask"),

    /** A client mirrors its screen. */
    Mirroring("mirroring"),

    /** A client mirrors, with live stats for the nerd strip. */
    Nerd("nerd"),

    /** A client plays audio only, with metadata and a cover image. */
    AudioCover("audio-cover"),

    /** The stream ended without the client saying so. */
    Lost("lost"),

    /** The engine cannot run. */
    Error("error"),

    /** Waiting, with a long list of paired devices. */
    ManyDevices("many-devices"),

    /** Waiting, with no paired device at all. */
    EmptyDevices("empty-devices"),

    /** A client plays audio only, with metadata, a cover image and the track's progress. */
    AudioProgress("audio-progress"),

    /** The audio-only client holds playback: paused, with the progress where it stopped. */
    AudioPaused("audio-paused"),

    ;

    companion object {
        /** The scenario named [id], or null for an unknown name. */
        fun fromId(id: String): FakeScenario? = entries.firstOrNull { it.id == id }
    }
}
