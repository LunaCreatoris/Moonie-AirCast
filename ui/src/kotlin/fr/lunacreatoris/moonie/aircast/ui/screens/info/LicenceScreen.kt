package fr.lunacreatoris.moonie.aircast.ui.screens.info

import android.content.res.Resources
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import fr.lunacreatoris.moonie.aircast.core.ui.AppLinks
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.AircastButton
import fr.lunacreatoris.moonie.aircast.ui.components.BackLink
import fr.lunacreatoris.moonie.aircast.ui.components.ScreenTitle
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import fr.lunacreatoris.moonie.aircast.ui.theme.msp

/** Test tags of the licence screens. */
object LicenceTags {
    const val FULL_TEXT: String = "info-licence-full-text"
}

/** The software bundled in the app and its licence, as SPDX identifiers (names, never translated). */
val BundledSoftware: List<Pair<String, String>> = listOf(
    "UxPlay" to "GPL-3.0",
    "OpenSSL" to "Apache-2.0",
    "libplist" to "LGPL-2.1",
    "Apple ALAC" to "Apache-2.0",
    "Material Symbols" to "Apache-2.0",
    "Ms Madi" to "OFL-1.1",
    "Bricolage Grotesque" to "OFL-1.1",
    "Nunito Sans" to "OFL-1.1",
    "IBM Plex Mono" to "OFL-1.1",
    "llhttp" to "MIT",
)

/**
 * The bundled components whose licence asks for its text to ship with the app, each with its licence file packaged
 * as a raw resource: a byte-for-byte copy of the file in the vendored upstream source, never a text written here.
 * llhttp is the HTTP parser the native engine links from UxPlay's lib/llhttp.
 */
val BundledNotices: List<Pair<String, Int>> = listOf(
    "llhttp" to R.raw.aircast_llhttp_licence,
)

/** The app's licence text: the repository's LICENSE file, packaged as the raw resource aircast_licence. */
object LicenceText {
    fun read(resources: Resources): String = raw(resources, R.raw.aircast_licence)

    /** The full text screen's text: the app's licence, then each of [BundledNotices] under its component's name. */
    fun full(resources: Resources): String =
        read(resources) + BundledNotices.joinToString("") { (name, id) -> "\n\n" + name + "\n\n" + raw(resources, id) }

    private fun raw(resources: Resources, id: Int): String =
        resources.openRawResource(id).use { it.readBytes().decodeToString() }
}

/**
 * The licence, with its full text one press away: holds whether the full text is open. Back (the link or the
 * remote's key) on the full text returns to the summary; on the summary it calls [onBack].
 */
@Composable
fun LicenceRoute(onBack: () -> Unit, modifier: Modifier = Modifier) {
    var full by rememberSaveable { mutableStateOf(false) }
    if (full) {
        val resources = LocalContext.current.resources
        val text = remember(resources) { LicenceText.full(resources) }
        LicenceTextScreen(text, onBack = { full = false }, modifier = modifier)
    } else {
        LicenceScreen(onReadFullText = { full = true }, onBack = onBack, modifier = modifier)
    }
}

/** Test tags of the licence summary. */
object LicenceSummaryTags {
    const val TABLE: String = "info-licence-table"

    /** The table row of the component at [index] in [BundledSoftware]. */
    fun row(index: Int): String = "info-licence-row-$index"
}

/**
 * Licence (Licence.dc.html): the GPL summary and "Read the full text" (focused) on the left, the bundled
 * software and their licences on the right.
 */
@Composable
fun LicenceScreen(onReadFullText: () -> Unit, onBack: () -> Unit, modifier: Modifier = Modifier) {
    BackHandler(onBack = onBack)
    val read = remember { FocusRequester() }
    FocusOnShow(read)
    val inks = LocalInks.current
    Row(modifier.fillMaxSize().then(InfoScreenPadding), horizontalArrangement = Arrangement.spacedBy(48.mpx)) {
        Column(Modifier.width(460.mpx).fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(18.mpx)) {
            BackLink(onBack, text = stringResource(R.string.info_back_settings))
            ScreenTitle(stringResource(R.string.info_licence_title), Modifier.fillMaxWidth())
            AircastText(AppLinks.LICENCE_ID, style = AircastType.Mono, color = inks.ink)
            AircastText(stringResource(R.string.info_licence_free), style = AircastType.Body, color = inks.soft)
            AircastText(stringResource(R.string.info_licence_warranty), style = AircastType.Body, color = inks.soft)
            AircastButton(
                stringResource(R.string.info_licence_read_full),
                onReadFullText,
                Modifier.padding(top = 8.mpx).focusRequester(read),
            )
        }
        Column(Modifier.weight(1f).fillMaxHeight().testTag(LicenceSummaryTags.TABLE)) {
            InfoSubhead(stringResource(R.string.info_licence_bundled), Modifier.padding(start = 24.mpx, bottom = 4.mpx))
            BundledTable()
        }
    }
}

/**
 * The bundled software table, flat: a header row in muted detail, then one row per component (its name, its SPDX
 * licence in mono), each over a 1 px line.
 */
@Composable
private fun BundledTable() {
    val inks = LocalInks.current
    TableRow(
        Modifier,
        { AircastText(stringResource(R.string.info_licence_component), style = AircastType.Detail, color = inks.muted) },
        { AircastText(stringResource(R.string.info_licence_licence), style = AircastType.Detail, color = inks.muted) },
    )
    for ((index, entry) in BundledSoftware.withIndex()) {
        val (component, spdx) = entry
        TableRow(
            Modifier.testTag(LicenceSummaryTags.row(index)),
            { AircastText(component, style = AircastType.Body, color = inks.ink) },
            { AircastText(spdx, style = AircastType.MonoSmall, color = inks.soft) },
        )
    }
}

@Composable
private fun TableRow(modifier: Modifier, first: @Composable () -> Unit, second: @Composable () -> Unit) {
    Column(modifier.fillMaxWidth()) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.weight(1f).padding(horizontal = 24.mpx, vertical = 6.mpx)) { first() }
            Box(Modifier.weight(1f).padding(horizontal = 24.mpx, vertical = 6.mpx)) { second() }
        }
        Box(Modifier.fillMaxWidth().height(1.mpx).background(AircastColors.Line))
    }
}

/** The full text is 18 px monospaced on 28 px lines, so its own line breaks and indents hold; a press moves ten lines. */
private val FullTextLineHeight = 28.mpx
private const val FULL_TEXT_STEP_LINES = 10
private val FullTextStyle = AircastType.MonoDetail.copy(lineHeight = 28.msp)

/**
 * The licence's full text ([text], the repository's LICENSE and the bundled notices), scrolled with up and down. The text panel has the
 * focus; [scroll] is hoisted so tests and goldens can set its position.
 */
@Composable
fun LicenceTextScreen(
    text: String,
    onBack: () -> Unit,
    modifier: Modifier = Modifier,
    scroll: ScrollState = rememberScrollState(),
) {
    BackHandler(onBack = onBack)
    val panel = remember { FocusRequester() }
    FocusOnShow(panel)
    Column(modifier.fillMaxSize().then(InfoScreenPadding), verticalArrangement = Arrangement.spacedBy(24.mpx)) {
        BackLink(onBack, text = stringResource(R.string.info_back_licence))
        ScrollPanel(
            scroll = scroll,
            lineHeight = FullTextLineHeight,
            stepLines = FULL_TEXT_STEP_LINES,
            modifier = Modifier.weight(1f).fillMaxWidth().testTag(LicenceTags.FULL_TEXT),
            focusRequester = panel,
        ) {
            AircastText(text, style = FullTextStyle, color = LocalInks.current.soft)
        }
    }
}
