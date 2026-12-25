package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import fr.lunacreatoris.moonie.aircast.core.ui.PinBrakedUiState
import fr.lunacreatoris.moonie.aircast.core.ui.PinUiState
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.AircastButton
import fr.lunacreatoris.moonie.aircast.ui.components.ButtonKind
import fr.lunacreatoris.moonie.aircast.ui.components.CountdownBar
import fr.lunacreatoris.moonie.aircast.ui.components.PinDigits
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/** Test tags of the PIN overlay. */
object PinTags {
    const val CODE = "stream-pin-code"
    const val CANCEL = "stream-pin-cancel"
    const val WRONG = "stream-pin-wrong"
    const val CLOSE = "stream-pin-close"
}

/**
 * Access PIN (AirCastPin.dc.html): no card, everything centred on the ground. The receiver's name, the title, how
 * to use the code (the warning after a wrong code), the code one digit per cell, the bar of the time left before a
 * new code, and how long the pairing lasts. Cancel takes the focus and calls [onCancel]. The countdown comes from
 * the engine (secondsLeft), not a timer.
 */
@Composable
fun PinOverlay(state: PinUiState, onCancel: () -> Unit, modifier: Modifier = Modifier) {
    val cancelFocus = remember { FocusRequester() }
    LaunchedEffect(Unit) { cancelFocus.requestFocus() }
    StreamDialog(modifier) {
        DialogHeader(state.receiverName)
        AircastText(stringResource(R.string.stream_pin_title), style = AircastType.Heading, textAlign = TextAlign.Center)
        if (state.wrongTries > 0) {
            AircastText(
                stringResource(R.string.stream_pin_wrong),
                modifier = Modifier.testTag(PinTags.WRONG),
                style = AircastType.Body,
                color = AircastColors.Warning,
                textAlign = TextAlign.Center,
            )
        } else {
            AircastText(
                stringResource(R.string.stream_pin_body),
                style = AircastType.Body,
                color = AircastColors.InkSoft,
                textAlign = TextAlign.Center,
            )
        }
        val code = state.digits.joinToString(" ")
        PinDigits(
            state.digits,
            Modifier.testTag(PinTags.CODE).semantics(mergeDescendants = true) { contentDescription = code },
        )
        CountdownBar(state.remaining, Modifier.width(464.mpx))
        AircastText(
            stringResource(R.string.stream_pin_countdown, state.secondsLeft),
            style = AircastType.Detail,
            color = AircastColors.Muted,
            textAlign = TextAlign.Center,
        )
        AircastText(
            pairingNote(state.pairingDays),
            style = AircastType.Detail,
            color = AircastColors.Muted,
            textAlign = TextAlign.Center,
        )
        AircastButton(
            stringResource(R.string.stream_pin_cancel),
            onClick = onCancel,
            modifier = Modifier.focusRequester(cancelFocus).testTag(PinTags.CANCEL),
            kind = ButtonKind.Secondary,
        )
    }
}

@Composable
private fun pairingNote(days: Int?): String =
    if (days == null) {
        stringResource(R.string.stream_pin_note_forever)
    } else {
        pluralStringResource(R.plurals.stream_pin_note, days, days)
    }

/**
 * The PIN screen while pairing is braked after too many wrong codes: no code is shown, the screen says to wait.
 * Close takes the focus and calls [onClose].
 */
@Composable
fun PinBrakedOverlay(state: PinBrakedUiState, onClose: () -> Unit, modifier: Modifier = Modifier) {
    val closeFocus = remember { FocusRequester() }
    LaunchedEffect(Unit) { closeFocus.requestFocus() }
    StreamDialog(modifier) {
        DialogHeader(state.receiverName)
        AircastText(
            stringResource(R.string.stream_pin_braked_title),
            style = AircastType.Heading,
            textAlign = TextAlign.Center,
        )
        AircastText(
            stringResource(R.string.stream_pin_braked_body),
            style = AircastType.Body,
            color = AircastColors.InkSoft,
            textAlign = TextAlign.Center,
        )
        AircastButton(
            stringResource(R.string.stream_pin_close),
            onClick = onClose,
            modifier = Modifier.focusRequester(closeFocus).testTag(PinTags.CLOSE),
            kind = ButtonKind.Secondary,
        )
    }
}
