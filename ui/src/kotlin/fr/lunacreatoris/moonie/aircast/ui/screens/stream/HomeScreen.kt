package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.withStyle
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.ui.HomeStatus
import fr.lunacreatoris.moonie.aircast.core.ui.HomeUiState
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.AircastButton
import fr.lunacreatoris.moonie.aircast.ui.components.Brand
import fr.lunacreatoris.moonie.aircast.ui.components.ButtonKind
import fr.lunacreatoris.moonie.aircast.ui.components.HeroTitle
import fr.lunacreatoris.moonie.aircast.ui.components.StateKind
import fr.lunacreatoris.moonie.aircast.ui.components.StateLabel
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/** Test tags of Home's controls. */
object HomeTags {
    const val SETTINGS = "stream-home-settings"
    const val BADGE = "stream-home-badge"
    const val BRAND = "stream-home-brand"
    const val NAME = "stream-home-name"
    const val CENTRE = "stream-home-centre"
    const val BOTTOM = "stream-home-bottom"
    const val UPDATE = "stream-home-update"
}

/**
 * Home (AirCastHome.dc.html): the receiver waits for a client, on the Moon backdrop. On the solid night at the top,
 * the brand and who may connect; on the photo, in the middle, the status, the receiver's name in Ms Madi and how
 * to connect; on the solid night at the bottom, the version, the sign of a newer version when the update check
 * found one (not focusable: it says where to look, Settings > About), and the Settings button. Settings takes the
 * focus as the screen opens: it is the only control, and OK opens it.
 */
@Composable
fun HomeScreen(state: HomeUiState, onSettings: () -> Unit, modifier: Modifier = Modifier) {
    val settingsFocus = remember { FocusRequester() }
    LaunchedEffect(Unit) { settingsFocus.requestFocus() }
    MoonBackdrop(modifier) {
        Column(
            Modifier.fillMaxSize().padding(horizontal = 64.mpx, vertical = 48.mpx),
            verticalArrangement = Arrangement.SpaceBetween,
        ) {
            Row(
                Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(24.mpx),
            ) {
                Box(Modifier.weight(1f)) {
                    Brand(
                        stringResource(R.string.stream_app_name),
                        version = null,
                        markSize = 56.mpx,
                        modifier = Modifier.testTag(HomeTags.BRAND),
                    )
                }
                AccessLine(state.access)
            }

            Column(
                Modifier.fillMaxWidth().testTag(HomeTags.CENTRE),
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(22.mpx),
            ) {
                Status(state.status)
                HeroTitle(state.name, Modifier.fillMaxWidth().testTag(HomeTags.NAME))
                BasicText(
                    connectHint(state.name),
                    modifier = Modifier.widthIn(max = 820.mpx),
                    style = AircastType.Lead.copy(color = AircastColors.InkSoft, textAlign = TextAlign.Center),
                )
            }

            Row(
                Modifier.fillMaxWidth().testTag(HomeTags.BOTTOM),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(24.mpx),
            ) {
                AircastText(
                    stringResource(R.string.stream_version, state.app.version, state.app.abi),
                    modifier = Modifier.weight(1f),
                    style = AircastType.MonoSmall,
                    color = AircastColors.InkSoft,
                    maxLines = 1,
                )
                state.update?.let {
                    StateLabel(stringResource(R.string.update_available, it), StateKind.Info, Modifier.testTag(HomeTags.UPDATE))
                }
                AircastButton(
                    stringResource(R.string.stream_home_settings),
                    onClick = onSettings,
                    modifier = Modifier.focusRequester(settingsFocus).testTag(HomeTags.SETTINGS),
                    kind = ButtonKind.Secondary,
                )
            }
        }
    }
}

/**
 * "On your iPhone, iPad or Mac, open Screen Mirroring and pick <name>.", the two names in bold ink. The receiver's
 * name never breaks across lines: its spaces become no-break spaces. It is isolated ([isolated]) like a client's
 * name, so a name in a right-to-left script cannot reorder the sentence around it.
 */
@Composable
private fun connectHint(name: String): AnnotatedString {
    val template = stringResource(R.string.stream_home_hint, ARG_ONE, ARG_TWO)
    val mirroring = stringResource(R.string.stream_home_screen_mirroring)
    val strong = SpanStyle(color = AircastColors.Ink, fontWeight = FontWeight.W600)
    return buildAnnotatedString {
        var rest = template
        while (rest.isNotEmpty()) {
            val one = rest.indexOf(ARG_ONE)
            val two = rest.indexOf(ARG_TWO)
            val next = listOf(one, two).filter { it >= 0 }.minOrNull()
            if (next == null) {
                append(rest)
                break
            }
            append(rest.substring(0, next))
            withStyle(strong) { append(if (next == one) mirroring else isolated(name.replace(' ', NO_BREAK_SPACE))) }
            rest = rest.substring(next + ARG_ONE.length)
        }
    }
}

/* Markers put in the hint's placeholders, then replaced by the styled names (same length on purpose). */
private const val ARG_ONE = "\u0000one\u0000"
private const val ARG_TWO = "\u0000two\u0000"
private const val NO_BREAK_SPACE = '\u00a0'

/** Ready (a success state) or failed (a danger state), as the status line above the name. */
@Composable
private fun Status(status: HomeStatus) {
    when (status) {
        HomeStatus.Ready -> StateLabel(stringResource(R.string.stream_home_ready), StateKind.Success)
        is HomeStatus.Failed -> StateLabel(stringResource(R.string.stream_home_failed, status.code), StateKind.Danger)
    }
}

/**
 * Who may connect, as a soft line: PIN and Ask are private; Open is a warning state, since anyone on the network
 * can then mirror.
 */
@Composable
private fun AccessLine(access: AccessMode) {
    val text = stringResource(
        when (access) {
            AccessMode.PIN -> R.string.stream_access_pin
            AccessMode.ASK -> R.string.stream_access_ask
            AccessMode.OPEN -> R.string.stream_access_open
        },
    )
    if (access == AccessMode.OPEN) {
        StateLabel(text, StateKind.Warning, Modifier.testTag(HomeTags.BADGE))
    } else {
        AircastText(
            text,
            modifier = Modifier.testTag(HomeTags.BADGE),
            style = AircastType.Detail,
            color = AircastColors.InkSoft,
            maxLines = 1,
        )
    }
}
