package fr.lunacreatoris.moonie.aircast.ui.screens.info

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.unit.Dp
import androidx.compose.foundation.text.BasicText
import fr.lunacreatoris.moonie.aircast.core.ui.DecoderInfo
import fr.lunacreatoris.moonie.aircast.core.ui.DecoderKind
import fr.lunacreatoris.moonie.aircast.core.ui.DiagnosticsUiState
import fr.lunacreatoris.moonie.aircast.core.ui.Discovery
import fr.lunacreatoris.moonie.aircast.core.ui.LogLevel
import fr.lunacreatoris.moonie.aircast.core.ui.LogLine
import fr.lunacreatoris.moonie.aircast.core.ui.NetworkLink
import fr.lunacreatoris.moonie.aircast.core.ui.discovery
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.BackLink
import fr.lunacreatoris.moonie.aircast.ui.components.ScreenTitle
import fr.lunacreatoris.moonie.aircast.ui.components.WordFitText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.Inks
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import fr.lunacreatoris.moonie.aircast.ui.theme.msp

/** Test tags of the Diagnostics screen. */
object DiagnosticsTags {
    const val LOGS: String = "info-diagnostics-logs"
    const val FACTS: String = "info-diagnostics-facts"
}

/** One log line is 26 px high (18 px monospaced, the smallest text of the charter); up and down move three lines. */
private val LogLineHeight = 26.mpx
private const val LOG_STEP_LINES = 3

private val LogStyle = AircastType.MonoDetail.copy(lineHeight = 26.msp)
private val FactStyle = AircastType.MonoDetail.copy(lineHeight = 26.msp)
private val FactLabelStyle = AircastType.Detail.copy(lineHeight = 26.msp)

/**
 * Diagnostics (Diagnostics.dc.html): the app, the box, the network and discovery, the overlay permission and
 * the decoders on the left; the recent logs on the right, newest last, scrolled with up and down. The logs panel
 * takes the focus when the screen opens. [logsScroll] is hoisted so tests and goldens can set its position; 0 is
 * the newest end.
 */
@Composable
fun DiagnosticsScreen(
    state: DiagnosticsUiState,
    onBack: () -> Unit,
    modifier: Modifier = Modifier,
    logsScroll: ScrollState = rememberScrollState(),
) {
    BackHandler(onBack = onBack)
    val logsFocus = remember { FocusRequester() }
    FocusOnShow(logsFocus)
    Row(modifier.fillMaxSize().then(InfoScreenPadding), horizontalArrangement = Arrangement.spacedBy(40.mpx)) {
        Column(Modifier.width(430.mpx).fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(12.mpx)) {
            BackLink(onBack, text = stringResource(R.string.info_back_settings))
            ScreenTitle(stringResource(R.string.info_diagnostics_title), Modifier.fillMaxWidth())
            Facts(state)
            InfoSubhead(stringResource(R.string.info_diagnostics_decoders), Modifier.padding(top = 4.mpx), maxLines = 2)
            Decoders(state.platform.decoders)
        }
        Column(Modifier.weight(1f).fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(10.mpx)) {
            Row(
                Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(24.mpx),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                InfoSubhead(stringResource(R.string.info_diagnostics_logs))
                AircastText(
                    stringResource(R.string.info_diagnostics_logs_hint),
                    Modifier.weight(1f),
                    style = AircastType.Detail,
                    color = LocalInks.current.muted,
                    textAlign = TextAlign.End,
                    maxLines = 2,
                )
            }
            ScrollPanel(
                scroll = logsScroll,
                lineHeight = LogLineHeight,
                stepLines = LOG_STEP_LINES,
                modifier = Modifier.weight(1f).fillMaxWidth().testTag(DiagnosticsTags.LOGS),
                reversed = true,
                focusRequester = logsFocus,
            ) {
                // Read inside the panel: on chalk while it has the focus, so the colours follow its inks.
                val inks = LocalInks.current
                if (state.platform.logs.isEmpty()) {
                    AircastText(stringResource(R.string.info_diagnostics_no_logs), style = LogStyle, color = inks.muted)
                }
                for (line in state.platform.logs) BasicText(logText(line, inks), style = LogStyle.copy(color = inks.soft))
            }
        }
    }
}

/** A log line in [inks]: its time muted, then the message in its level's colour. */
private fun logText(line: LogLine, inks: Inks): AnnotatedString = buildAnnotatedString {
    withStyle(SpanStyle(color = inks.muted)) { append(line.clock) }
    append(' ')
    val color = when (line.level) {
        LogLevel.Info -> inks.soft
        LogLevel.Warning -> inks.warning
        LogLevel.Error -> inks.danger
    }
    withStyle(SpanStyle(color = color)) { append(line.message) }
}

/** One line of the facts: its label, its value, whether the value is monospaced, and the value's colour. */
private data class FactLine(val label: String, val value: String, val mono: Boolean = false, val color: Color)

/** The label column is at least the mockup's 120 px, and at most this share of the card, whatever the language. */
private val FactLabelMinWidth = 120.mpx
private const val FACT_LABEL_MAX_SHARE = 0.45f

/** The side padding of an [InfoCard] entry. */
private val FactPadding = 24.mpx

/** The smallest a label shrinks to when a single word of it is wider than the widest label column (the charter's floor). */
private val FactLabelMinSize = 18.msp

/**
 * The facts, flat entries over 1 px lines: a label column as wide as the longest label of the current language (from 120 px up to
 * [FACT_LABEL_MAX_SHARE] of the card), then the values. A label never breaks inside a word: past the widest
 * column it wraps between words, and a single word still too long shrinks.
 */
@Composable
private fun Facts(state: DiagnosticsUiState) {
    val lines = factLines(state)
    BoxWithConstraints(Modifier.fillMaxWidth().testTag(DiagnosticsTags.FACTS)) {
        val measurer = rememberTextMeasurer()
        val labels = lines.map { it.label }
        val longest = remember(labels, measurer) { labels.maxOf { measurer.measure(it, FactLabelStyle).size.width } }
        val density = LocalDensity.current
        val min = with(density) { FactLabelMinWidth.roundToPx() }
        // The entries' 24 px side padding comes off the width the label column shares.
        val inner = constraints.maxWidth - with(density) { (FactPadding * 2).roundToPx() }
        val max = maxOf(min, (inner * FACT_LABEL_MAX_SHARE).toInt())
        // One spare pixel: the measured width is rounded, and the label must lay out in it on one line again.
        val labelWidth = with(density) { (longest + 1).coerceIn(min, max).toDp() }
        Column {
            for (line in lines) InfoCard(vertical = 6.mpx) { Fact(line, labelWidth) }
        }
    }
}

@Composable
private fun factLines(state: DiagnosticsUiState): List<FactLine> {
    val inks = LocalInks.current
    val box = state.platform.box
    val boxValue = if (box == null) {
        stringResource(R.string.info_diagnostics_unknown)
    } else {
        stringResource(R.string.info_diagnostics_pair, box.model, stringResource(R.string.info_diagnostics_android, box.androidRelease))
    }
    val address = state.address
    val link = when (state.platform.link) {
        NetworkLink.Ethernet -> stringResource(R.string.info_diagnostics_ethernet)
        NetworkLink.WiFi -> stringResource(R.string.info_diagnostics_wifi)
        null -> null
    }
    val network = when {
        address == null -> stringResource(R.string.info_diagnostics_no_network)
        link == null -> address
        else -> stringResource(R.string.info_diagnostics_pair, link, address)
    }
    val (discovery, discoveryColor) = when (state.discovery) {
        Discovery.Announced -> stringResource(R.string.info_diagnostics_announced) to inks.success
        Discovery.NoMulticast -> stringResource(R.string.info_diagnostics_no_multicast) to inks.warning
        Discovery.NotAnnounced -> stringResource(R.string.info_diagnostics_not_announced) to inks.danger
    }
    val overlay = if (state.overlayPermission) R.string.info_diagnostics_overlay_granted else R.string.info_diagnostics_overlay_missing
    return listOf(
        FactLine(
            stringResource(R.string.info_diagnostics_app),
            stringResource(R.string.info_diagnostics_pair, state.app.version, state.app.abi),
            mono = true,
            color = inks.ink,
        ),
        FactLine(stringResource(R.string.info_diagnostics_box), boxValue, mono = box != null, color = inks.ink),
        FactLine(
            stringResource(R.string.info_diagnostics_network),
            network,
            mono = address != null,
            color = if (address == null) inks.warning else inks.ink,
        ),
        FactLine(stringResource(R.string.info_diagnostics_discovery), discovery, color = discoveryColor),
        FactLine(
            stringResource(R.string.info_diagnostics_overlay),
            stringResource(overlay),
            color = if (state.overlayPermission) inks.success else inks.warning,
        ),
    )
}

@Composable
private fun Fact(line: FactLine, labelWidth: Dp) {
    Row(horizontalArrangement = Arrangement.spacedBy(12.mpx)) {
        WordFitText(line.label, FactLabelMinSize, Modifier.width(labelWidth), style = FactLabelStyle, color = LocalInks.current.muted)
        AircastText(line.value, Modifier.weight(1f), style = if (line.mono) FactStyle else FactLabelStyle, color = line.color)
    }
}

/**
 * The decoders as flat square tags outlined in the contour colour: hardware and audio decoders in the success tint,
 * bundled ones and software video in the warning tint.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun Decoders(decoders: List<DecoderInfo>) {
    val inks = LocalInks.current
    if (decoders.isEmpty()) {
        AircastText(stringResource(R.string.info_diagnostics_no_decoder), style = FactLabelStyle, color = inks.warning)
        return
    }
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.mpx), verticalArrangement = Arrangement.spacedBy(8.mpx)) {
        for (decoder in decoders) {
            val kind = stringResource(
                when (decoder.kind) {
                    DecoderKind.Hardware -> R.string.info_diagnostics_hw
                    DecoderKind.Software -> R.string.info_diagnostics_sw
                    DecoderKind.Bundled -> R.string.info_diagnostics_bundled
                },
            )
            val warn = decoder.kind == DecoderKind.Bundled || (decoder.kind == DecoderKind.Software && decoder.video)
            AircastText(
                stringResource(R.string.info_diagnostics_decoder, decoder.format, kind),
                Modifier
                    .border(1.mpx, AircastColors.Contour)
                    .padding(horizontal = 12.mpx, vertical = 4.mpx),
                style = AircastType.MonoDetail,
                color = if (warn) inks.warning else inks.success,
                maxLines = 1,
            )
        }
    }
}
