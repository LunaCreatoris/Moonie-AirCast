package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import fr.lunacreatoris.moonie.aircast.core.Clock

/**
 * What the in-stream controls remember while one stream plays: whether the quick menu is open, when a key was
 * last pressed in it, the session's mute and the fps history. It lives as long as the stream, so the mute is
 * never stored anywhere and a new stream starts unmuted. Time comes from [clock] only (a ManualClock in tests).
 */
class StreamControlsState(private val clock: Clock, val idleCloseMs: Long = IDLE_CLOSE_MS) {
    init {
        require(idleCloseMs > 0) { "the idle delay must be positive" }
    }

    var menuOpen: Boolean by mutableStateOf(false)
        private set

    /** The session's mute: shown by the menu, sent to the engine, never persisted. */
    var muted: Boolean by mutableStateOf(false)
        private set

    var fpsHistory: FpsHistory by mutableStateOf(FpsHistory())
        private set

    private var lastKeyMs: Long = clock.nowMonotonicMs()

    /** Opens the quick menu and starts its idle countdown. */
    fun open() {
        menuOpen = true
        lastKeyMs = clock.nowMonotonicMs()
    }

    fun close() {
        menuOpen = false
    }

    /** A key was pressed while the menu is open: the idle countdown starts again. */
    fun onKey() {
        if (menuOpen) lastKeyMs = clock.nowMonotonicMs()
    }

    /** How long until the open menu closes by itself, in ms (0 when due, or when the menu is closed). */
    fun msUntilIdleClose(): Long =
        if (!menuOpen) 0 else (lastKeyMs + idleCloseMs - clock.nowMonotonicMs()).coerceAtLeast(0)

    /** Closes the menu when no key came for [idleCloseMs]; returns whether it closed it. */
    fun closeIfIdle(): Boolean {
        if (!menuOpen || msUntilIdleClose() > 0) return false
        close()
        return true
    }

    /** Records the session's mute; the caller sends it to the engine. */
    fun updateMuted(muted: Boolean) {
        this.muted = muted
    }

    /** Adds the latest measured frame rate to the graph. */
    fun recordFps(framesPerSecond: Double) {
        fpsHistory = fpsHistory.push(framesPerSecond)
    }

    companion object {
        /** The quick menu closes after this long without a key. */
        const val IDLE_CLOSE_MS: Long = 5_000L
    }
}
