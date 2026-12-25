package fr.lunacreatoris.moonie.aircast.core.ui

import fr.lunacreatoris.moonie.aircast.core.ClientName
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StreamStats

/*
 * The "No picture yet" card: a client is connected (admitted, or its mirroring configured the decoder) but no
 * frame has been shown for a while. AirPlay sends one keyframe per stream and the receiver cannot ask for
 * another, so a stream whose first keyframe was lost stays black until it starts again; the card offers to
 * restart the receiver, which makes the client reconnect with a fresh stream.
 *
 * Pure, like Reducers: the watch is a value, every input (the engine's state and events, the stats, the
 * monotonic time) is a parameter.
 */

/** What the "No picture yet" card shows. */
data class NoPictureUiState(
    /** The connected client's name, or empty when it gave none. */
    val clientName: String,
)

/**
 * What the receiver knows about the open session's picture. [openedAtMs] is the monotonic time the wait started
 * (the client was admitted, its stream was configured, or the last prompt over it ended), or null while no
 * session is open. [streaming] is whether the session reached the Mirroring state; [pictureSeen] whether a frame
 * was shown (the stats measured a frame rate above zero); [dismissed] whether the user closed the card for this
 * session; [inPrompt] whether a prompt (PIN, braked PIN, Ask) is on screen, which holds the wait.
 */
data class NoPictureWatch(
    val openedAtMs: Long? = null,
    val clientName: String = "",
    val streaming: Boolean = false,
    val pictureSeen: Boolean = false,
    val dismissed: Boolean = false,
    val inPrompt: Boolean = false,
) {
    /** Whether a session is open. */
    val open: Boolean
        get() = openedAtMs != null

    /** Whether the card may still come for this session: open, no frame yet, not dismissed. */
    val armed: Boolean
        get() = open && !pictureSeen && !dismissed
}

object NoPictureReducers {
    /**
     * How long a connected session may stay without a picture before the card shows, in ms. A normal start
     * shows its first frame within a second or two of the connection; the stats that prove it are read once a
     * second and measure the frame rate over at least one second, so a frame can take up to two more seconds to
     * be seen. Six seconds leaves that margin and still comes well before a user gives up on a black screen.
     */
    const val NO_PICTURE_AFTER_MS: Long = 6_000L

    /** The watch after an engine [event] at [nowMs] (monotonic). */
    fun onEvent(watch: NoPictureWatch, event: EngineEvent, nowMs: Long): NoPictureWatch = when (event) {
        // An admitted client is a new session: the wait starts afresh. The same client on a session still open is
        // that session seen late (its stream's state can be read before its connection event): it keeps its wait.
        is EngineEvent.ClientConnected ->
            if (watch.open && watch.clientName == event.client.name) {
                watch
            } else {
                NoPictureWatch(openedAtMs = nowMs, clientName = event.client.name, inPrompt = watch.inPrompt)
            }
        // The session's stream or connection ended (on purpose, by a loss or by a restart): nothing to wait for.
        is EngineEvent.VideoStopped, is EngineEvent.ConnectionClosed -> closed(watch)
        else -> watch
    }

    /** The watch after the engine's [state] changed, at [nowMs] (monotonic). */
    fun onState(watch: NoPictureWatch, state: ReceiverState, nowMs: Long): NoPictureWatch = when (state) {
        is ReceiverState.PinShown, is ReceiverState.AskPending, is ReceiverState.PinBraked -> watch.copy(inPrompt = true)
        is ReceiverState.Mirroring -> {
            val resumed = resumed(watch, nowMs)
            if (resumed.open) {
                resumed.copy(streaming = true, clientName = resumed.clientName.ifEmpty { state.client.name })
            } else {
                // The stream came without its connection being seen (the screen opened later): wait from now.
                NoPictureWatch(openedAtMs = nowMs, clientName = state.client.name, streaming = true)
            }
        }
        // Back to Home: a session that streamed is over; one only admitted so far still waits for its stream.
        is ReceiverState.Idle -> {
            val resumed = resumed(watch, nowMs)
            if (resumed.streaming) closed(resumed) else resumed
        }
        // A loss, an error or audio: no mirrored picture to wait for.
        is ReceiverState.ConnectionLost, is ReceiverState.Error, is ReceiverState.AudioOnly -> closed(watch)
    }

    /** The watch after a stats reading: a measured frame rate above zero proves a frame was shown. */
    fun onStats(watch: NoPictureWatch, stats: StreamStats?): NoPictureWatch {
        val fps = stats?.video?.framesPerSecond ?: return watch
        return if (watch.open && fps > 0.0) watch.copy(pictureSeen = true) else watch
    }

    /** The user closed the card: it stays closed for this session. */
    fun dismiss(watch: NoPictureWatch): NoPictureWatch = if (watch.open) watch.copy(dismissed = true) else watch

    /**
     * The card to show over [state] at [nowMs], or null: only over Home or the mirrored layer, never over a
     * prompt, and only once the session waited [NO_PICTURE_AFTER_MS] without a frame.
     */
    fun card(watch: NoPictureWatch, state: ReceiverState, nowMs: Long): NoPictureUiState? {
        val opened = watch.openedAtMs ?: return null
        if (!watch.armed || watch.inPrompt) return null
        if (state !is ReceiverState.Mirroring && state !is ReceiverState.Idle) return null
        if (nowMs - opened < NO_PICTURE_AFTER_MS) return null
        return NoPictureUiState(ClientName.display(watch.clientName))
    }

    /** A prompt that ended gives the session a fresh wait: the client could not stream while it was asked. */
    private fun resumed(watch: NoPictureWatch, nowMs: Long): NoPictureWatch =
        if (!watch.inPrompt) watch else watch.copy(inPrompt = false, openedAtMs = watch.openedAtMs?.let { nowMs })

    private fun closed(watch: NoPictureWatch): NoPictureWatch = NoPictureWatch(inPrompt = watch.inPrompt)
}
