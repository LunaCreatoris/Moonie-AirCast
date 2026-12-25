package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import fr.lunacreatoris.moonie.aircast.core.Clock
import fr.lunacreatoris.moonie.aircast.core.ui.AskUiState
import fr.lunacreatoris.moonie.aircast.core.ui.StreamReducers
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.AircastButton
import fr.lunacreatoris.moonie.aircast.ui.components.ButtonKind
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/** Test tags of the Ask overlay. */
object AskTags {
    const val ALLOW = "stream-ask-allow"
    const val DENY = "stream-ask-deny"
    const val BUTTONS = "stream-ask-buttons"
    const val TITLE = "stream-ask-title"
}

/** The space between the Ask screen's lines, the header and the title among them. */
internal val ASK_GAP: Dp = 26.mpx

/**
 * How far above its own box the Ask title may still draw: half of [ASK_GAP]. Accents on capitals rise a little
 * past the line and keep showing; combining marks a client stacks in its name, up to the cap, are cut there, so
 * they never cover the receiver's name above.
 */
internal val ASK_TITLE_INK_ABOVE: Dp = ASK_GAP / 2

/**
 * How far below its own box the Ask title may still draw: half of [ASK_GAP], as above. Combining marks a client
 * hangs under its name are cut there, so they never run onto the body below.
 */
internal val ASK_TITLE_INK_BELOW: Dp = ASK_GAP / 2

/**
 * Access Ask: a new client waits for a yes or no, in the PIN screen's uncarded pattern. Allow takes the focus first
 * (right, or down when a translation stacks the buttons, then Deny), and each calls [onDecide] with the request's
 * id. [secondsLeft] is the time before the request is denied.
 */
@Composable
fun AskOverlay(
    state: AskUiState,
    secondsLeft: Int,
    onDecide: (requestId: Int, admit: Boolean) -> Unit,
    modifier: Modifier = Modifier,
) {
    val allowFocus = remember { FocusRequester() }
    LaunchedEffect(state.requestId) { allowFocus.requestFocus() }
    StreamDialog(modifier, gap = ASK_GAP) {
        DialogHeader(state.receiverName)
        AircastText(
            if (state.clientName.isEmpty()) {
                stringResource(R.string.stream_ask_title_unnamed)
            } else {
                stringResource(R.string.stream_ask_title, isolated(state.clientName))
            },
            modifier = Modifier.testTag(AskTags.TITLE).clipInk(above = ASK_TITLE_INK_ABOVE, below = ASK_TITLE_INK_BELOW),
            style = AircastType.Heading,
            textAlign = TextAlign.Center,
            // The client picks its own name: however long it is, the title never pushes the buttons away.
            maxLines = CLIENT_TEXT_MAX_LINES,
        )
        AircastText(
            stringResource(R.string.stream_ask_body),
            style = AircastType.Body,
            color = AircastColors.InkSoft,
            textAlign = TextAlign.Center,
        )
        ButtonRow(Modifier.testTag(AskTags.BUTTONS)) {
            AircastButton(
                stringResource(R.string.stream_ask_allow),
                onClick = { onDecide(state.requestId, true) },
                modifier = Modifier.focusRequester(allowFocus).testTag(AskTags.ALLOW),
                kind = ButtonKind.Primary,
            )
            AircastButton(
                stringResource(R.string.stream_ask_deny),
                onClick = { onDecide(state.requestId, false) },
                modifier = Modifier.testTag(AskTags.DENY),
                kind = ButtonKind.Secondary,
            )
        }
        AircastText(
            stringResource(R.string.stream_ask_countdown, secondsLeft),
            style = AircastType.Detail,
            color = AircastColors.Muted,
            textAlign = TextAlign.Center,
        )
    }
}

/**
 * [AskOverlay] with its countdown: it starts when the request first shows, read from [clock], and at zero the
 * request is denied ([onDecide] with admit false), as the screen says. The engine keeps its own wait too; a
 * second answer to a finished request is ignored by the engine contract.
 */
@Composable
fun AskRoute(state: AskUiState, clock: Clock, onDecide: (requestId: Int, admit: Boolean) -> Unit, modifier: Modifier = Modifier) {
    val countdown = remember(state.requestId, clock) { StreamReducers.askCountdown(clock.nowMonotonicMs()) }
    val left = rememberSecondsLeft(countdown, clock) { onDecide(state.requestId, false) }
    AskOverlay(state, left, onDecide, modifier)
}
