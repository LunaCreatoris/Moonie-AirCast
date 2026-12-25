package fr.lunacreatoris.moonie.aircast.diagnostics

import fr.lunacreatoris.moonie.aircast.core.Clock
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.SafeText
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.ui.LogLevel
import fr.lunacreatoris.moonie.aircast.core.ui.LogLine
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import java.util.TimeZone

/**
 * The last [capacity] log lines of the receiver, oldest first, for the Diagnostics screen. Each line is dated
 * with [clock] in [zone]'s local time of day. Safe to call from any thread.
 */
class LogRing(
    private val clock: Clock = Clock.System,
    private val zone: () -> TimeZone = { TimeZone.getDefault() },
    val capacity: Int = DEFAULT_CAPACITY,
) {
    init {
        require(capacity > 0) { "a log ring holds at least one line" }
    }

    private val mutableLines = MutableStateFlow<List<LogLine>>(emptyList())

    /** The lines, oldest first, then every change. */
    val lines: StateFlow<List<LogLine>> = mutableLines.asStateFlow()

    fun add(
        level: LogLevel,
        message: String,
    ) {
        val line = LogLine(timeOfDayS(clock.nowEpochMs()), level, message)
        mutableLines.update { (it + line).takeLast(capacity) }
    }

    private fun timeOfDayS(epochMs: Long): Int {
        val local = epochMs + zone().getOffset(epochMs)
        return Math.floorMod(Math.floorDiv(local, MS_PER_S), SECONDS_PER_DAY.toLong()).toInt()
    }

    companion object {
        const val DEFAULT_CAPACITY = 200
        private const val MS_PER_S = 1000L
        private const val SECONDS_PER_DAY = 86_400
    }
}

/**
 * What the log says about the engine's events and states: short English lines, as the mockup lists them. Names
 * and messages come from clients on the network, so every line goes through [SafeText.escape]: a line break or a
 * bidi override in a client's name shows as `\u{XXXX}` instead of forging a line or reordering it.
 */
object EngineLog {
    fun describe(event: EngineEvent): Pair<LogLevel, String> = line(event).let { (level, text) -> level to SafeText.escape(text) }

    /** The line for a new state, or null for a state the events already describe. */
    fun describe(state: ReceiverState): Pair<LogLevel, String>? = line(state)?.let { (level, text) -> level to SafeText.escape(text) }

    private fun line(event: EngineEvent): Pair<LogLevel, String> =
        when (event) {
            is EngineEvent.Started -> {
                LogLevel.Info to "receiver started on port ${event.port}"
            }

            is EngineEvent.MdnsRegistered -> {
                LogLevel.Info to "mdns: announced ${event.serviceType} as \"${event.name}\""
            }

            is EngineEvent.MdnsFailed -> {
                LogLevel.Error to "mdns: ${event.serviceType} not announced (${event.code})"
            }

            is EngineEvent.ClientConnected -> {
                LogLevel.Info to "client: ${event.client.name} connected"
            }

            is EngineEvent.ClientPaired -> {
                LogLevel.Info to "pair: ${event.client.name} paired"
            }

            is EngineEvent.ClientRejected -> {
                LogLevel.Warning to "pair: ${event.client.name} refused (${event.reason.name.lowercase().replace('_', ' ')})"
            }

            EngineEvent.VideoStarted -> {
                LogLevel.Info to "video: first frame shown"
            }

            is EngineEvent.VideoStopped -> {
                LogLevel.Info to "video: stopped (${event.reason.name.lowercase().replace('_', ' ')}), surface cleared"
            }

            is EngineEvent.ConnectionClosed -> {
                LogLevel.Info to "client: connection closed"
            }

            is EngineEvent.Failure -> {
                LogLevel.Error to "error ${event.code}: ${event.message}"
            }

            is EngineEvent.AudioStarted -> {
                LogLevel.Info to "audio: ${event.codec.name.lowercase().replace('_', '-')} started"
            }

            is EngineEvent.AudioStopped -> {
                LogLevel.Info to "audio: stopped (${event.reason.name.lowercase().replace('_', ' ')})"
            }
        }

    private fun line(state: ReceiverState): Pair<LogLevel, String>? =
        when (state) {
            is ReceiverState.PinShown -> {
                if (state.wrongTries > 0) {
                    LogLevel.Warning to "pin: wrong code, new code shown"
                } else {
                    LogLevel.Info to "pin: new code shown for ${state.client.name}"
                }
            }

            is ReceiverState.PinBraked -> {
                LogLevel.Warning to "pin: too many wrong codes, pairing braked"
            }

            is ReceiverState.AskPending -> {
                LogLevel.Info to "ask: ${state.client.name} asks to connect"
            }

            is ReceiverState.Mirroring -> {
                LogLevel.Info to "video: ${state.codec.label} ${state.width}x${state.height}"
            }

            is ReceiverState.ConnectionLost -> {
                LogLevel.Warning to "video: connection lost with ${state.client.name}"
            }

            is ReceiverState.Error -> {
                LogLevel.Error to "receiver cannot run (${state.code})"
            }

            is ReceiverState.Idle, is ReceiverState.AudioOnly -> {
                null
            }
        }

    private val VideoCodec.label: String
        get() =
            when (this) {
                VideoCodec.H264 -> "H.264"
                VideoCodec.H265 -> "H.265"
            }
}
