package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import kotlinx.coroutines.flow.StateFlow

/**
 * The engine's screen under its prompt, beside the frozen [fr.lunacreatoris.moonie.aircast.core.ReceiverEngine]
 * contract, which publishes only the prompt while one is up: the app's own engine gives it, a fake engine does not.
 * A newcomer's PIN may stay on screen after the streaming client has left (the native engine keeps the code until
 * it is used, expires or is cleared), and the app must then stop drawing that client's stream under the code.
 */
internal interface ScreenUnderPrompt {
    /**
     * What the receiver plays or shows on its own (Idle, Mirroring, AudioOnly, ConnectionLost, Error), never a
     * prompt (PinShown, PinBraked, AskPending). Equal to the published state while no prompt is up, and written
     * before it, so a reader that sees a new state sees its screen as well.
     */
    val under: StateFlow<ReceiverState>
}
