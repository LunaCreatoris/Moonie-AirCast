package fr.lunacreatoris.moonie.aircast.core

/**
 * What an engine can do. Same order as the AC_CAP_* bits of native/include/aircast/aircast.h: bit n is the
 * entry at ordinal n. Internal only: capabilities drive no UI.
 */
enum class Capability {
    ASK,
    TAKEOVER,
    DISCONNECT,
    AUDIO,
    AV_SYNC,
    MUTE,
    COVER_ART,
    NERD_VIDEO,
    NERD_AUDIO,
    SHOW_ON_CONNECT,
    ;

    /** This capability's AC_CAP_* bit. */
    val bit: Int get() = 1 shl ordinal

    companion object {
        /** The capabilities set in a native ac_capabilities() bitmask; unknown bits are ignored. */
        fun fromBits(bits: Int): Set<Capability> = entries.filterTo(LinkedHashSet()) { bits and it.bit != 0 }
    }
}
