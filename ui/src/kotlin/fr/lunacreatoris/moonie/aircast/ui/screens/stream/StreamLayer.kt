package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import fr.lunacreatoris.moonie.aircast.core.Clock
import fr.lunacreatoris.moonie.aircast.core.ui.AudioProgress
import fr.lunacreatoris.moonie.aircast.core.ui.StreamUiState

/** What the stream screens ask of the app: each callback maps to a navigation step or an engine call. */
class StreamCallbacks(
    /** Home's Settings button. */
    val onSettings: () -> Unit = {},
    /** The PIN overlay's Cancel. */
    val onPinCancel: () -> Unit = {},
    /** The Ask overlay's answer: ReceiverEngine.decide. */
    val onDecide: (requestId: Int, admit: Boolean) -> Unit = { _, _ -> },
    /** Connection lost's Back to home, by OK or at the end of its countdown. */
    val onBackHome: () -> Unit = {},
)

/**
 * The stream layer: the screen for [state], its timers read from [clock]. Mirroring draws nothing here: the
 * picture and its overlays (nerd strip, quick menu) belong to the in-stream screens. [audioProgress], when given,
 * overrides the audio state's.
 */
@Composable
fun StreamLayer(
    state: StreamUiState,
    clock: Clock,
    callbacks: StreamCallbacks,
    modifier: Modifier = Modifier,
    audioProgress: AudioProgress? = null,
) {
    when (state) {
        is StreamUiState.Home -> HomeScreen(state.home, callbacks.onSettings, modifier)
        is StreamUiState.Pin -> PinOverlay(state.pin, callbacks.onPinCancel, modifier)
        is StreamUiState.Ask -> AskRoute(state.ask, clock, callbacks.onDecide, modifier)
        is StreamUiState.Lost -> ConnectionLostRoute(state.lost, clock, callbacks.onBackHome, modifier)
        is StreamUiState.Audio -> AudioScreen(state.audio, modifier, audioProgress ?: state.audio.progress)
        is StreamUiState.Mirroring -> Unit
    }
}
