package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.activity.compose.BackHandler
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import fr.lunacreatoris.moonie.aircast.core.Clock
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StreamStats
import fr.lunacreatoris.moonie.aircast.core.ui.NoPictureReducers
import fr.lunacreatoris.moonie.aircast.core.ui.NoPictureUiState
import fr.lunacreatoris.moonie.aircast.core.ui.NoPictureWatch
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.AircastButton
import fr.lunacreatoris.moonie.aircast.ui.components.ButtonKind
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import kotlinx.coroutines.delay

/** Test tags of the "No picture yet" card. */
object NoPictureTags {
    const val CARD = "stream-no-picture"
    const val RESTART = "stream-no-picture-restart"
    const val BACK = "stream-no-picture-back"
    const val BUTTONS = "stream-no-picture-buttons"
}

/** The space between the title, the body and the buttons of the card. */
internal val NO_PICTURE_GAP: Dp = 26.mpx

/** How often an armed watch reads the clock to see whether its delay ran out, in ms. */
const val NO_PICTURE_POLL_MS: Long = 250L

/**
 * "No picture yet", in the PIN screen's uncarded pattern: a client is connected but no frame came. Restart takes
 * the focus; Back (the button or the remote's key) closes the card for this session.
 */
@Composable
fun NoPictureCard(
    state: NoPictureUiState,
    onRestart: () -> Unit,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val restartFocus = remember { FocusRequester() }
    LaunchedEffect(Unit) { restartFocus.requestFocus() }
    BackHandler(onBack = onDismiss)
    val body =
        if (state.clientName.isEmpty()) {
            stringResource(R.string.stream_no_picture_body_unnamed)
        } else {
            stringResource(R.string.stream_no_picture_body, isolated(state.clientName))
        }
    StreamDialog(modifier.testTag(NoPictureTags.CARD), gap = NO_PICTURE_GAP) {
        AircastText(
            stringResource(R.string.stream_no_picture_title),
            style = AircastType.Heading,
            textAlign = TextAlign.Center,
        )
        // Holds the client's name: bounded, so it never pushes the buttons away.
        ClientBody(body, style = AircastType.Body, inkBelow = NO_PICTURE_GAP / 2)
        ButtonRow(Modifier.testTag(NoPictureTags.BUTTONS)) {
            AircastButton(
                stringResource(R.string.stream_no_picture_restart),
                onClick = onRestart,
                modifier = Modifier.focusRequester(restartFocus).testTag(NoPictureTags.RESTART),
                kind = ButtonKind.Primary,
            )
            AircastButton(
                stringResource(R.string.aircast_back),
                onClick = onDismiss,
                modifier = Modifier.testTag(NoPictureTags.BACK),
                kind = ButtonKind.Secondary,
            )
        }
    }
}

/**
 * The app's watch for the "No picture yet" card: it follows the engine's state, events and stats (feed them in
 * with [onState], [onEvent] and [onStats]) and reads the time from [clock] only, monotonic, so tests move it by
 * hand. [card] is what to draw now; [Poll] keeps it current while the watch waits.
 */
class NoPictureState(private val clock: Clock) {
    var watch: NoPictureWatch by mutableStateOf(NoPictureWatch())
        private set

    // The last time read, so the card shows once the delay runs out without any other change.
    private var nowMs by mutableLongStateOf(clock.nowMonotonicMs())

    fun onEvent(event: EngineEvent) {
        watch = NoPictureReducers.onEvent(watch, event, tick())
    }

    fun onState(state: ReceiverState) {
        watch = NoPictureReducers.onState(watch, state, tick())
    }

    fun onStats(stats: StreamStats?) {
        watch = NoPictureReducers.onStats(watch, stats)
    }

    /** The user closed the card, or restarted the receiver: no card until the next session. */
    fun dismiss() {
        watch = NoPictureReducers.dismiss(watch)
    }

    /** The card to draw over [state], or null. */
    fun card(state: ReceiverState): NoPictureUiState? = NoPictureReducers.card(watch, state, nowMs)

    /** Reads the clock again; returns the time read. */
    fun tick(): Long = clock.nowMonotonicMs().also { nowMs = it }

    /** Reads the clock every [NO_PICTURE_POLL_MS] while the watch may still show its card. */
    @Composable
    fun Poll() {
        val armed = watch.armed
        LaunchedEffect(armed) {
            while (armed) {
                tick()
                delay(NO_PICTURE_POLL_MS)
            }
        }
    }
}
