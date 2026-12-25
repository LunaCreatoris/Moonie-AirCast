package fr.lunacreatoris.moonie.aircast.ui.screens.info

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.BackLink
import fr.lunacreatoris.moonie.aircast.ui.components.Brand
import fr.lunacreatoris.moonie.aircast.ui.components.ScreenTitle
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/** Test tags of the Credits screen. */
object CreditsTags {
    const val LIST: String = "info-credits-list"

    /** The entry of the credit at [index] in [Credits]. */
    fun entry(index: Int): String = "info-credits-entry-$index"
}

/** The "Built on" entries, title and body string resources, in the mockup's order; the Moon photograph last. */
internal val Credits = listOf(
    R.string.info_credits_uxplay to R.string.info_credits_uxplay_body,
    R.string.info_credits_origins to R.string.info_credits_origins_body,
    R.string.info_credits_libraries to R.string.info_credits_libraries_body,
    R.string.info_credits_media to R.string.info_credits_media_body,
    R.string.info_credits_fonts to R.string.info_credits_fonts_body,
    R.string.info_credits_moon to R.string.info_credits_moon_body,
)

/**
 * Credits: the app and its maker on the left, the projects and works it is built on on the right, as flat entries
 * over 1 px lines. The only control is Back, which has the focus.
 */
@Composable
fun CreditsScreen(onBack: () -> Unit, modifier: Modifier = Modifier) {
    BackHandler(onBack = onBack)
    val back = remember { FocusRequester() }
    FocusOnShow(back)
    Row(modifier.fillMaxSize().then(InfoScreenPadding), horizontalArrangement = Arrangement.spacedBy(48.mpx)) {
        Column(Modifier.width(360.mpx).fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(20.mpx)) {
            BackLink(onBack, Modifier.focusRequester(back), text = stringResource(R.string.info_back_settings))
            ScreenTitle(stringResource(R.string.info_credits_title), Modifier.fillMaxWidth())
            Column(Modifier.padding(top = 8.mpx), verticalArrangement = Arrangement.spacedBy(10.mpx)) {
                Brand(stringResource(R.string.info_credits_app), version = null, markSize = 64.mpx)
                AircastText(stringResource(R.string.info_credits_maker), style = AircastType.Detail, color = LocalInks.current.muted)
            }
            AircastText(stringResource(R.string.info_credits_intro), style = AircastType.Body, color = LocalInks.current.soft)
        }
        Column(Modifier.weight(1f).fillMaxHeight().testTag(CreditsTags.LIST)) {
            InfoSubhead(stringResource(R.string.info_credits_built_on), Modifier.padding(start = 24.mpx, bottom = 4.mpx))
            for ((index, credit) in Credits.withIndex()) {
                val (title, body) = credit
                InfoCard(Modifier.testTag(CreditsTags.entry(index)), vertical = 10.mpx) {
                    AircastText(stringResource(title), style = AircastType.Name)
                    AircastText(stringResource(body), style = AircastType.Detail, color = LocalInks.current.muted)
                }
            }
        }
    }
}
