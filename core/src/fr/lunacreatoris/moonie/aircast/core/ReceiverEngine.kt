package fr.lunacreatoris.moonie.aircast.core

import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow

/**
 * The receiver as the UI sees it. The real engine (app/, over JNI) and the fake engine (tests, goldens) both
 * implement it, so every screen is written and tested against this interface only.
 *
 * Calls that need the engine running and arrive while it is stopped are ignored.
 */
interface ReceiverEngine {
    /** What the screen shows now. */
    val state: StateFlow<ReceiverState>

    /** One-off events (a client paired, a failure to report). */
    val events: SharedFlow<EngineEvent>

    /** Live stream statistics for the nerd strip, or null when nothing is streaming. */
    val stats: StateFlow<StreamStats?>

    /** What this engine can do. Internal: it drives no UI (every control is always present). */
    val capabilities: Set<Capability>

    /** Starts listening and publishes the receiver on the network. */
    suspend fun start(config: ReceiverConfig)

    /** Disconnects every client, clears the screen and stops listening. */
    fun stop()

    /** Applies a changed configuration (rename republishes; size, frame rate or codec restarts the engine). */
    fun apply(config: ReceiverConfig)

    /** Answers an [ReceiverState.AskPending] request. */
    fun decide(requestId: Int, admit: Boolean)

    /** Disconnects the current client. */
    fun disconnect()

    /** Mutes the current session. Never persisted: a new session starts unmuted. */
    fun setMuted(muted: Boolean)

    /** Sets the audio to video offset, within [ReceiverSettings.AV_OFFSET_RANGE_MS]. */
    fun setAvOffsetMs(offsetMs: Int)

    /** The paired clients, blocked ones included. */
    suspend fun pairedDevices(): List<PairedDevice>

    /** Forgets a paired client: it must pair again. */
    fun removeDevice(id: DeviceId)

    /** Blocks or unblocks a paired client. */
    fun setBlocked(id: DeviceId, blocked: Boolean)

    /** A snapshot of the receiver's technical state, for the Diagnostics screen. */
    fun diagnostics(): Diagnostics
}
