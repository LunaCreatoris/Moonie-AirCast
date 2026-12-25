package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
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
import androidx.compose.ui.unit.Dp
import fr.lunacreatoris.moonie.aircast.core.Clock
import fr.lunacreatoris.moonie.aircast.core.ui.LostUiState
import fr.lunacreatoris.moonie.aircast.core.ui.StreamReducers
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.AircastButton
import fr.lunacreatoris.moonie.aircast.ui.components.Brand
import fr.lunacreatoris.moonie.aircast.ui.components.ButtonKind
import fr.lunacreatoris.moonie.aircast.ui.components.ScreenTitle
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/** Test tags of Connection lost. */
object LostTags {
    const val HOME = "stream-lost-home"
    const val CENTRE = "stream-lost-centre"
    const val BOTTOM = "stream-lost-bottom"
}

/** The space between the title, the body and the countdown of Connection lost. */
internal val LOST_GAP: Dp = 22.mpx

/**
 * Connection lost: the picture is already cleared and the receiver is about to wait again, so the screen stands on
 * Home's Moon backdrop. On the photo, the title in Ms Madi, the device that stopped sending and the countdown
 * [secondsLeft] to Home; on the solid night at the bottom, Back to home, which takes the focus.
 */
@Composable
fun ConnectionLostScreen(state: LostUiState, secondsLeft: Int, onBackHome: () -> Unit, modifier: Modifier = Modifier) {
    val homeFocus = remember { FocusRequester() }
    LaunchedEffect(Unit) { homeFocus.requestFocus() }
    MoonBackdrop(modifier) {
        Column(
            Modifier.fillMaxSize().padding(horizontal = 64.mpx, vertical = 48.mpx),
            verticalArrangement = Arrangement.SpaceBetween,
        ) {
            Brand(stringResource(R.string.stream_app_name), version = null, markSize = 56.mpx)
            Column(
                Modifier.fillMaxWidth().testTag(LostTags.CENTRE),
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(LOST_GAP),
            ) {
                ScreenTitle(stringResource(R.string.stream_lost_title))
                // Holds the client's name: bounded, so it never pushes the countdown and button away.
                ClientBody(
                    if (state.clientName.isEmpty()) {
                        stringResource(R.string.stream_lost_body_unnamed)
                    } else {
                        stringResource(R.string.stream_lost_body, isolated(state.clientName))
                    },
                    style = AircastType.Lead,
                    inkBelow = LOST_GAP / 2,
                    modifier = Modifier.widthIn(max = 820.mpx),
                )
                AircastText(
                    stringResource(R.string.stream_lost_countdown, secondsLeft),
                    style = AircastType.Detail,
                    color = AircastColors.Muted,
                    textAlign = TextAlign.Center,
                )
            }
            Row(Modifier.fillMaxWidth().testTag(LostTags.BOTTOM), horizontalArrangement = Arrangement.End) {
                AircastButton(
                    stringResource(R.string.stream_lost_home),
                    onClick = onBackHome,
                    modifier = Modifier.focusRequester(homeFocus).testTag(LostTags.HOME),
                    kind = ButtonKind.Secondary,
                )
            }
        }
    }
}

/**
 * [ConnectionLostScreen] with its countdown: it starts when the loss first shows, read from [clock], and at
 * zero [onBackHome] runs once (as it does on OK).
 */
@Composable
fun ConnectionLostRoute(state: LostUiState, clock: Clock, onBackHome: () -> Unit, modifier: Modifier = Modifier) {
    val countdown = remember(state, clock) { StreamReducers.lostCountdown(clock.nowMonotonicMs()) }
    val left = rememberSecondsLeft(countdown, clock, onBackHome)
    ConnectionLostScreen(state, left, onBackHome, modifier)
}
