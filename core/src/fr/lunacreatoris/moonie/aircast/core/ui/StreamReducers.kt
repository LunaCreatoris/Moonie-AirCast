package fr.lunacreatoris.moonie.aircast.core.ui

import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StopReason

/*
 * Stream layer states and rules the engine state alone does not carry: the PIN brake, the track progress, the
 * countdowns of the Ask and Connection lost screens, and which stops show Connection lost. Pure, like Reducers:
 * every input is a parameter, the time included.
 */

/**
 * The PIN overlay while pairing is braked: too many wrong codes in a row, so the engine shows no code for a
 * while (native ac_pin: AC_PIN_BRAKED, reported as CLIENT_REJECTED with WRONG_PIN and no PIN on screen).
 */
data class PinBrakedUiState(
    /** The receiver's own name, shown at the top of the card. */
    val receiverName: String,
)

/** Where an audio track stands, in milliseconds. */
data class AudioProgress(
    val positionMs: Long,
    val durationMs: Long,
) {
    /** Share of the track played, 0..1 (0 when the length is unknown). */
    val fraction: Float
        get() = if (durationMs <= 0) 0f else (positionMs.toFloat() / durationMs).coerceIn(0f, 1f)
}

/**
 * A countdown started at [startMs] for [totalS] seconds, read against a clock's monotonic time
 * (Clock.nowMonotonicMs), so a wall clock set back never stretches it.
 */
data class Countdown(
    val startMs: Long,
    val totalS: Int,
) {
    /**
     * Whole seconds left at [nowMs], rounded up so "1 s" lasts until the very end; never below zero and never
     * above [totalS].
     */
    fun secondsLeft(nowMs: Long): Int {
        val leftMs = startMs + totalS * MS_PER_S - nowMs
        if (leftMs <= 0) return 0
        return ((leftMs + MS_PER_S - 1) / MS_PER_S).coerceAtMost(totalS.toLong()).toInt()
    }

    /** Whether the countdown reached zero at [nowMs]. */
    fun expired(nowMs: Long): Boolean = secondsLeft(nowMs) == 0

    private companion object {
        const val MS_PER_S: Long = 1000L
    }
}

object StreamReducers {
    /**
     * How long the Ask overlay waits before the request is denied, in seconds, when the engine gives no time:
     * the native core's AC_ASK_TIMEOUT_MS (30 s). The engine owns the real wait (AskPending.timeoutMs).
     */
    const val ASK_TIMEOUT_S: Int = 30

    /** How long Connection lost stays on screen before Home comes back, in seconds. */
    const val LOST_RETURN_S: Int = 5

    private const val MS_PER_S: Long = 1000L

    /** The PIN overlay shown while pairing is braked, on a TV called [tvName]. */
    fun pinBraked(
        settings: ReceiverSettings,
        tvName: String = ReceiverSettings.DEFAULT_NAME,
    ): PinBrakedUiState = PinBrakedUiState(settings.nameOn(tvName))

    /** The braked PIN overlay to draw over the stream layer for [state], or null when pairing is not braked. */
    fun pinBraked(
        state: ReceiverState,
        settings: ReceiverSettings,
        tvName: String = ReceiverSettings.DEFAULT_NAME,
    ): PinBrakedUiState? = if (state is ReceiverState.PinBraked) pinBraked(settings, tvName) else null

    /** An Ask request's [timeoutMs] in whole seconds, rounded up; [ASK_TIMEOUT_S] when the engine gave none. */
    fun askTimeoutS(timeoutMs: Int): Int =
        if (timeoutMs <= 0) ASK_TIMEOUT_S else ((timeoutMs.toLong() + MS_PER_S - 1) / MS_PER_S).toInt()

    /**
     * Whether a video stop for [reason] means the stream was lost (Connection lost shows), rather than ended on
     * purpose by the client, by the user or by the receiver itself.
     */
    fun isLoss(reason: StopReason): Boolean = when (reason) {
        StopReason.VIDEO_RESET,
        StopReason.CONN_DESTROY,
        StopReason.CONN_RESET,
        StopReason.WATCHDOG,
        -> true
        StopReason.MIRROR_STOPPED,
        StopReason.LOCAL_DISCONNECT,
        StopReason.TAKEOVER,
        StopReason.ENGINE_STOPPED,
        // A failed audio decoder is no loss (the audio error has its own state).
        StopReason.AUDIO_DECODER,
        -> false
    }

    /**
     * The stream layer after a VIDEO_STOPPED event for [reason] while [current] shows: Connection lost for the
     * client that was streaming when the stop is a loss, or null to keep following the engine's state.
     */
    fun onVideoStopped(current: StreamUiState, reason: StopReason): StreamUiState? {
        if (!isLoss(reason)) return null
        val client = when (current) {
            is StreamUiState.Mirroring -> current.mirroring.clientName
            is StreamUiState.Audio -> current.audio.clientName
            else -> return null
        }
        return StreamUiState.Lost(LostUiState(client, reason))
    }

    /** The Ask overlay's countdown of [totalS] seconds for a request first shown at [shownAtMs] (monotonic). */
    fun askCountdown(shownAtMs: Long, totalS: Int = ASK_TIMEOUT_S): Countdown = Countdown(shownAtMs, totalS)

    /** Connection lost's countdown back to Home, for a loss first shown at [shownAtMs] (monotonic). */
    fun lostCountdown(shownAtMs: Long): Countdown = Countdown(shownAtMs, LOST_RETURN_S)
}
