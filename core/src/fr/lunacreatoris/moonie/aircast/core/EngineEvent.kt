package fr.lunacreatoris.moonie.aircast.core

/**
 * Native event types, numbered as in native/include/aircast/events.h (a test checks that both lists match).
 * A new type is appended with the next number.
 */
enum class EventType(val code: Int) {
    STARTED(1),
    MDNS_REGISTERED(2),
    MDNS_FAILED(3),
    CLIENT_CONNECTED(4),
    ADMIT_REQUEST(5),
    PIN_SHOWN(6),
    PIN_CLEARED(7),
    CLIENT_PAIRED(8),
    CLIENT_REJECTED(9),
    VIDEO_CONFIGURED(10),
    VIDEO_STARTED(11),
    VIDEO_STOPPED(12),
    CONN_CLOSED(13),
    ERROR(14),
    AUDIO_METADATA(15),
    COVER_ART(16),
    AUDIO_STARTED(17),
    AUDIO_STOPPED(18),
    AUDIO_PROGRESS(19),
    AUDIO_PAUSED(20),
    ;

    companion object {
        /** The type with this native code, or null for a code this build does not know. */
        fun fromCode(code: Int): EventType? = entries.firstOrNull { it.code == code }
    }
}

/** Why a client was refused, as ac_reject_reason. */
enum class RejectReason(val code: Int) {
    WRONG_PIN(1),
    BLOCKED(2),
    DENIED(3),
    TIMEOUT(4),
    BUSY(5),
    EXPIRED(6),
    ;

    companion object {
        fun fromCode(code: Int): RejectReason? = entries.firstOrNull { it.code == code }
    }
}

/** Why video stopped, as ac_stop_reason. */
enum class StopReason(val code: Int) {
    VIDEO_RESET(1),
    CONN_DESTROY(2),
    CONN_RESET(3),
    MIRROR_STOPPED(4),
    WATCHDOG(5),
    LOCAL_DISCONNECT(6),
    TAKEOVER(7),
    ENGINE_STOPPED(8),
    AUDIO_DECODER(9),
    ;

    companion object {
        fun fromCode(code: Int): StopReason? = entries.firstOrNull { it.code == code }
    }
}

/** One-off things that happened, beside the [ReceiverState] they may also change. */
sealed interface EngineEvent {
    /** The engine listens on [port]. */
    data class Started(val port: Int) : EngineEvent

    /** An mDNS service of [serviceType] is published under [name]. */
    data class MdnsRegistered(val serviceType: String, val name: String) : EngineEvent

    /** An mDNS service of [serviceType] could not be published. */
    data class MdnsFailed(val serviceType: String, val code: Int) : EngineEvent

    data class ClientConnected(val client: ClientInfo) : EngineEvent

    data class ClientPaired(val client: ClientInfo) : EngineEvent

    data class ClientRejected(val client: ClientInfo, val reason: RejectReason) : EngineEvent

    data object VideoStarted : EngineEvent

    data class VideoStopped(val reason: StopReason) : EngineEvent

    /** Audio started, beside mirroring ([withVideo]) or alone. */
    data class AudioStarted(val codec: AudioCodec, val withVideo: Boolean) : EngineEvent

    /** Audio stopped and its output was released. */
    data class AudioStopped(val reason: StopReason) : EngineEvent

    data class ConnectionClosed(val session: Int) : EngineEvent

    /** An error to show or log. [code] is a native AC_ERR_* code, [message] short English text. */
    data class Failure(val code: Int, val message: String) : EngineEvent
}
