package fr.lunacreatoris.moonie.aircast.ui.screens.info

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import fr.lunacreatoris.moonie.aircast.core.ui.AppLinks
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.AircastButton
import fr.lunacreatoris.moonie.aircast.ui.components.BackLink
import fr.lunacreatoris.moonie.aircast.ui.components.ScreenTitle
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/**
 * Source code (Source.dc.html): the QR of the public repository (a derived drawable, never drawn at run time),
 * its address and Done, which has the focus and goes back like Back does.
 */
@Composable
fun SourceScreen(onBack: () -> Unit, modifier: Modifier = Modifier) {
    BackHandler(onBack = onBack)
    val done = remember { FocusRequester() }
    FocusOnShow(done)
    Column(modifier.fillMaxSize().then(InfoScreenPadding), verticalArrangement = Arrangement.spacedBy(24.mpx)) {
        BackLink(onBack, text = stringResource(R.string.info_back_settings))
        Row(
            Modifier.weight(1f).fillMaxWidth().padding(horizontal = 40.mpx),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(72.mpx),
        ) {
            Image(
                painterResource(R.drawable.aircast_source_qr),
                contentDescription = stringResource(R.string.info_source_qr, AppLinks.SOURCE_LABEL),
                // Square, like every control of the charter: the QR's own light margin frames it.
                modifier = Modifier.size(400.mpx),
            )
            Column(verticalArrangement = Arrangement.spacedBy(20.mpx)) {
                ScreenTitle(stringResource(R.string.info_source_title), Modifier.fillMaxWidth())
                AircastText(stringResource(R.string.info_source_body), style = AircastType.Lead, color = LocalInks.current.soft)
                AircastText(AppLinks.SOURCE_LABEL, style = AircastType.Mono, color = LocalInks.current.ink)
                AircastButton(
                    stringResource(R.string.info_source_done),
                    onBack,
                    Modifier.padding(top = 8.mpx).focusRequester(done),
                )
            }
        }
    }
}
