package fr.lunacreatoris.moonie.aircast.core

import fr.lunacreatoris.moonie.aircast.core.ui.AudioProgress

/** A client device, as it introduced itself. */
data class ClientInfo(
    val name: String,
    val model: String,
    val deviceId: DeviceId?,
)

/** Video codecs, with the native ac_codec value. */
enum class VideoCodec(val nativeValue: Int) {
    H264(1),
    H265(2),
}

/** Audio codecs, with the native ac_audio_codec value. */
enum class AudioCodec(val nativeValue: Int) {
    ALAC(1),
    AAC_LC(2),
    AAC_ELD(3),
    ;

    companion object {
        fun fromNative(value: Int): AudioCodec? = entries.firstOrNull { it.nativeValue == value }
    }
}

/** Track details sent by an audio-only client. */
data class AudioMetadata(
    val title: String,
    val artist: String,
    val album: String,
)

/** What the receiver is doing, one value per screen. */
sealed interface ReceiverState {
    /** Waiting for a client. [address] is where clients reach the receiver, or null without a network. */
    data class Idle(val name: String, val address: String?) : ReceiverState

    /** A client is pairing: [pin] is shown for [secondsLeft] more seconds. */
    data class PinShown(
        val pin: String,
        val client: ClientInfo,
        val secondsLeft: Int,
        val wrongTries: Int,
    ) : ReceiverState

    /**
     * Access mode Ask: a client waits for a yes or no, answered with [ReceiverEngine.decide]. The engine refuses
     * the request by itself after [timeoutMs] (ADMIT_REQUEST's i1); the overlay counts that time down.
     */
    data class AskPending(
        val requestId: Int,
        val client: ClientInfo,
        val timeoutMs: Int = DEFAULT_ASK_TIMEOUT_MS,
    ) : ReceiverState

    /**
     * Pairing is braked: [client] typed too many wrong codes, so no code is shown for a while (CLIENT_REJECTED
     * with WRONG_PIN while no PIN is on screen). [address] is the receiver's, for the screen underneath.
     */
    data class PinBraked(val client: ClientInfo, val address: String?) : ReceiverState

    /** A client mirrors its screen. */
    data class Mirroring(
        val client: ClientInfo,
        val codec: VideoCodec,
        val width: Int,
        val height: Int,
    ) : ReceiverState

    /**
     * A client plays audio only. [coverArt] holds the encoded image, or null when there is none. [progress] is
     * where the track stands (null when the client sends none); [paused] is true while the client holds playback.
     */
    class AudioOnly(
        val client: ClientInfo,
        val metadata: AudioMetadata?,
        val coverArt: ByteArray?,
        val progress: AudioProgress? = null,
        val paused: Boolean = false,
    ) : ReceiverState {
        override fun equals(other: Any?): Boolean =
            other is AudioOnly &&
                client == other.client &&
                metadata == other.metadata &&
                coverArt.contentEquals(other.coverArt) &&
                progress == other.progress &&
                paused == other.paused

        override fun hashCode(): Int {
            var h = (client.hashCode() * 31 + (metadata?.hashCode() ?: 0)) * 31 + (coverArt?.contentHashCode() ?: 0)
            h = h * 31 + (progress?.hashCode() ?: 0)
            return h * 31 + paused.hashCode()
        }

        override fun toString(): String =
            "AudioOnly(client=$client, metadata=$metadata, coverArt=${coverArt?.size ?: "none"} bytes, " +
                "progress=$progress, paused=$paused)"
    }

    /** The stream ended without the client saying so; the screen is already black. */
    data class ConnectionLost(val client: ClientInfo, val reason: StopReason) : ReceiverState

    /** The engine cannot run. [code] is a native AC_ERR_* code. */
    data class Error(val code: Int) : ReceiverState

    companion object {
        /** How long an Ask request waits when the engine gives no time: the native AC_ASK_TIMEOUT_MS. */
        const val DEFAULT_ASK_TIMEOUT_MS: Int = 30_000
    }
}
