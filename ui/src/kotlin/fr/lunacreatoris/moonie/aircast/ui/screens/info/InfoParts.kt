package fr.lunacreatoris.moonie.aircast.ui.screens.info

import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.focusable
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsFocusedAsState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Dp
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.FocusInks
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.focusFill
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/*
 * Pieces shared by the info screens only. If another area needs one, the orchestrator promotes it to
 * ui/components.
 */

/** The outer padding of every info screen, the same 44 x 64 px safe area as Settings. */
internal val InfoScreenPadding = Modifier.padding(horizontal = 64.mpx, vertical = 44.mpx)

/** A group heading in the subhead style, soft ("Decoders on this box", "Recent logs"), written as translated. */
@Composable
internal fun InfoSubhead(text: String, modifier: Modifier = Modifier, maxLines: Int = 1) {
    AircastText(text, modifier, style = AircastType.Subhead, color = LocalInks.current.soft, maxLines = maxLines)
}

/**
 * One flat entry of an info list (a credit, a fact): no background, padded [vertical] x 24 px, with a 1 px line
 * under it, like the settings rows.
 */
@Composable
internal fun InfoCard(
    modifier: Modifier = Modifier,
    spacing: Dp = 2.mpx,
    vertical: Dp = 12.mpx,
    content: @Composable () -> Unit,
) {
    Column(
        modifier
            .fillMaxWidth()
            .drawBehind {
                val line = 1.mpx.toPx()
                drawRect(AircastColors.Line, topLeft = Offset(0f, size.height - line), size = Size(size.width, line))
            }
            .padding(horizontal = 24.mpx, vertical = vertical),
        verticalArrangement = Arrangement.spacedBy(spacing),
    ) { content() }
}

/** Gives [requester] the focus once the screen is shown, so the remote always has a place to start. */
@Composable
internal fun FocusOnShow(requester: FocusRequester) {
    LaunchedEffect(requester) { requester.requestFocus() }
}

/**
 * A sunken text panel scrolled with the remote's up and down: each press moves [stepLines] lines of
 * [lineHeight]. A press that cannot move (already at that end) is not consumed, so the focus can leave the
 * panel in that direction. [reversed]: the panel starts at its end (newest log last) and up goes back in time.
 * Flat and square on the raised tone; focused, it is filled in chalk and its text takes the inks readable on chalk
 * ([FocusInks]), so the content must read its colours from [LocalInks].
 */
@Composable
internal fun ScrollPanel(
    scroll: ScrollState,
    lineHeight: Dp,
    stepLines: Int,
    modifier: Modifier = Modifier,
    reversed: Boolean = false,
    focusRequester: FocusRequester = remember { FocusRequester() },
    content: @Composable () -> Unit,
) {
    val interactions = remember { MutableInteractionSource() }
    val focused by interactions.collectIsFocusedAsState()
    val step = with(LocalDensity.current) { (lineHeight * stepLines).toPx() }
    Column(
        modifier
            .focusRequester(focusRequester)
            .onPreviewKeyEvent { event ->
                if (event.type != KeyEventType.KeyDown) return@onPreviewKeyEvent false
                // Moving towards the top of the text: forward in a reversed panel, backward otherwise.
                val towardsTop = when (event.key) {
                    Key.DirectionUp -> true
                    Key.DirectionDown -> false
                    else -> return@onPreviewKeyEvent false
                }
                val delta = if (towardsTop == reversed) step else -step
                val canMove = if (delta > 0) scroll.value < scroll.maxValue else scroll.value > 0
                if (canMove) scroll.dispatchRawDelta(delta)
                canMove
            }
            .focusable(interactionSource = interactions)
            .focusFill(focused, idle = AircastColors.Raised)
            .padding(horizontal = 24.mpx, vertical = 16.mpx),
    ) {
        FocusInks(focused) {
            Column(
                Modifier
                    .fillMaxWidth()
                    // Only the remote moves it (dispatchRawDelta above), never a gesture.
                    .verticalScroll(scroll, enabled = false, reverseScrolling = reversed),
            ) { content() }
        }
    }
}
