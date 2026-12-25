package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.Dp
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/**
 * The content column of the PIN, Ask, Reset and Connection lost screens: 640 px wide (or [width]), padded 40 x 48
 * px, its content centred [gap] apart. The charter draws no card: the content stands on the ground.
 */
@Composable
fun OverlayCard(
    modifier: Modifier = Modifier,
    width: Dp = 640.mpx,
    gap: Dp = 20.mpx,
    content: @Composable ColumnScope.() -> Unit,
) {
    Column(
        modifier
            .width(width)
            .padding(horizontal = 48.mpx, vertical = 40.mpx),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(gap),
        content = content,
    )
}

/** A full screen [backdrop] with [content] centred on it: the frame of every overlay screen. */
@Composable
fun OverlayScreen(
    modifier: Modifier = Modifier,
    backdrop: Color = AircastColors.Ground,
    content: @Composable () -> Unit,
) {
    Box(modifier.fillMaxSize().background(backdrop), contentAlignment = Alignment.Center) { content() }
}
