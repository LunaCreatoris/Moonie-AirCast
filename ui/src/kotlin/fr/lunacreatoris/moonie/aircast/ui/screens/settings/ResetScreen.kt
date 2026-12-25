package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.AircastButton
import fr.lunacreatoris.moonie.aircast.ui.components.ButtonKind
import fr.lunacreatoris.moonie.aircast.ui.components.OverlayCard
import fr.lunacreatoris.moonie.aircast.ui.components.OverlayScreen
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/** Test tags of the reset screen. */
object ResetTags {
    const val CANCEL: String = "settings-reset-cancel"
    const val CONFIRM: String = "settings-reset-confirm"
}

/**
 * Reset Moonie AirCast? (Reset.dc.html): the question and what it erases, centred on the ground with no card, then
 * Cancel, focused first so a stray OK never erases anything, and Reset, 12 px apart. The buttons wrap to a second
 * line rather than run off the screen in a language with long labels.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun ResetScreen(onCancel: () -> Unit, onReset: () -> Unit, modifier: Modifier = Modifier) {
    val cancelFocus = remember { FocusRequester() }
    OverlayScreen(modifier) {
        OverlayCard(width = 820.mpx, gap = 18.mpx) {
            AircastText(
                stringResource(R.string.settings_reset_title),
                modifier = Modifier.fillMaxWidth(),
                style = AircastType.Heading,
                textAlign = TextAlign.Center,
            )
            AircastText(
                stringResource(R.string.settings_reset_body),
                modifier = Modifier.fillMaxWidth(),
                style = AircastType.Body,
                color = AircastColors.InkSoft,
                textAlign = TextAlign.Center,
            )
            FlowRow(
                Modifier.fillMaxWidth().padding(top = 12.mpx),
                horizontalArrangement = Arrangement.spacedBy(12.mpx, Alignment.CenterHorizontally),
                verticalArrangement = Arrangement.spacedBy(12.mpx),
            ) {
                AircastButton(
                    stringResource(R.string.settings_reset_cancel),
                    onCancel,
                    modifier = Modifier.focusRequester(cancelFocus).testTag(ResetTags.CANCEL),
                    kind = ButtonKind.Secondary,
                )
                AircastButton(
                    stringResource(R.string.settings_reset_confirm),
                    onReset,
                    modifier = Modifier.testTag(ResetTags.CONFIRM),
                    kind = ButtonKind.Danger,
                )
            }
        }
    }
    LaunchedEffect(Unit) { cancelFocus.requestFocus() }
}
