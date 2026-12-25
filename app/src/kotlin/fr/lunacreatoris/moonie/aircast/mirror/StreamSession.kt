package fr.lunacreatoris.moonie.aircast.mirror

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.ReceiverState

/**
 * What the screens keep about the stream that plays, outside any composition or activity, so that a composition
 * made again (the activity recreated, or brought back by the launcher while a client streams) carries on where the
 * previous one was:
 * - [under]: the screen a prompt (PIN, braked PIN, Ask) is drawn over. With the app's own engine it is the
 *   engine's screen under its prompt ([observeUnder], see [fr.lunacreatoris.moonie.aircast.engine.ScreenUnderPrompt]),
 *   so a stream that ends under a kept PIN is seen; with an engine that gives none, the last state that was not a
 *   prompt;
 * - [id]: the stream's session, a new one each time a client starts streaming from no stream, or another client
 *   takes over (a stop and start, Restart, a new client). With
 *   the app's own engine it is the engine's count of stream sessions ([observeStream], see
 *   [fr.lunacreatoris.moonie.aircast.engine.StreamCounter]): the state is conflated and two phones of the same name
 *   and model give equal states, so it cannot tell sessions apart. With an engine that gives no count, a change of
 *   the streaming client in the state starts one;
 * - [muted]: the user's mute for that session, false when a session starts.
 *
 * The native engine keeps its mute for the next session (and across a stop and start), so a new session must
 * unmute it once: [takeUnmute] says so, once per session, whatever the number of compositions.
 *
 * [observe], [observeStream] and [observeUnder] take each state, count and screen the engine gives and are
 * idempotent: the process feeds them from the engine all the time (see AppGraph), and each composition and activity
 * feeds them as well, so a session boundary is never missed while the app is away and nothing happens twice. Main
 * thread only (it is snapshot state).
 */
class StreamSession {
    /** The screen under the prompt (see the class), or null before the first one. */
    var under: ReceiverState? by mutableStateOf(null)
        private set

    /** The current stream session; 0 before the first stream. */
    var id: Long by mutableLongStateOf(0L)
        private set

    /** The user's mute for the current session. Never persisted; written through [setMuted]. */
    var muted: Boolean by mutableStateOf(false)
        private set

    private var client: ClientInfo? = null
    private var unmuted = 0L

    /** Whether the engine gives its count of stream sessions: then only [observeStream] starts a session. */
    private var counted = false

    /** Whether the engine gives its screen under the prompt: then only [observeUnder] writes [under]. */
    private var screenFed = false

    /**
     * Takes the engine's [state]: a prompt leaves everything as it is. Once the engine's screen is fed
     * ([observeUnder]), it alone writes [under]: the state comes from another collector, which may deliver a state
     * older than the screen it already gave, and would bring back a stream that ended under a kept PIN.
     */
    fun observe(state: ReceiverState) {
        if (isPrompt(state)) return
        val now = streamClient(state)
        if (!counted && now != null && now != client) start(id + 1)
        client = now
        if (!screenFed) under = state
    }

    /**
     * Takes the engine's screen under its prompt (never a prompt itself): the stream under a prompt may end while
     * the prompt stays, which the published state alone never shows.
     */
    fun observeUnder(screen: ReceiverState) {
        screenFed = true
        if (!isPrompt(screen)) under = screen
    }

    /** Takes the engine's count of stream sessions: a new count is a new session, the count its [id]. */
    fun observeStream(count: Long) {
        counted = true
        if (count != id) start(count)
    }

    /**
     * Sets the user's mute for [session], the session the caller's controls were made for: once another session
     * started, a late write of older controls changes nothing.
     */
    fun setMuted(
        session: Long,
        value: Boolean,
    ) {
        if (session == id) muted = value
    }

    private fun start(session: Long) {
        id = session
        muted = false
    }

    /** Whether the engine must be unmuted for [session]: true once for each session, then false. */
    fun takeUnmute(session: Long): Boolean {
        if (session == 0L || session == unmuted || session != id) return false
        unmuted = session
        return true
    }
}

/** The client streaming in [state] (mirroring or audio), or null when none streams. */
internal fun streamClient(state: ReceiverState): ClientInfo? =
    when (state) {
        is ReceiverState.Mirroring -> state.client
        is ReceiverState.AudioOnly -> state.client
        else -> null
    }
