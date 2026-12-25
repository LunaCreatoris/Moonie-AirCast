package fr.lunacreatoris.moonie.aircast.core

/** Video figures of the current stream. */
data class VideoStats(
    val codec: VideoCodec,
    val width: Int,
    val height: Int,
    val framesPerSecond: Double,
    val bitrateKbps: Int,
    val framesDropped: Long,
    val decodeLatencyMs: Double,
)

/** Audio figures of the current stream. */
data class AudioStats(
    val codec: String,
    val sampleRate: Int,
    val channels: Int,
    val packetsDropped: Long,
    val avOffsetMs: Int,
    /** Measured audio clock error against the sender's clock, signed. */
    val syncErrorMs: Double = 0.0,
    /** Times the output ran dry. */
    val underruns: Long = 0,
    /** Output latency, from the engine to the speaker. */
    val latencyMs: Double = 0.0,
)

/** What the nerd strip shows. [audio] is null when the stream carries no audio. */
data class StreamStats(
    val video: VideoStats?,
    val audio: AudioStats?,
)
