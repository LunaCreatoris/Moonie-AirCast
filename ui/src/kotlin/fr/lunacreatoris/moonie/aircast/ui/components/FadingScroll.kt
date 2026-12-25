package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.composed
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntSize
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import kotlinx.coroutines.launch

/** How far a list's edge fades into the ground while more of it is past that edge. */
val EdgeFadeHeight: Dp = 48.mpx

/**
 * A column scrolled by [state], [spacing] apart, that the remote scrolls by moving the focus. A list can be cut
 * wherever the screen ends (its intro takes one line or two, by language): while more of it is above or below the
 * visible part, that edge fades into the ground, tagged [moreAboveTag] or [moreBelowTag], and the fade goes once
 * the focus has scrolled to that end. Children that take the focus add [revealWhenFocused], so the focused one
 * scrolls into view whole and clear of the fades.
 */
@Composable
fun FadingScrollColumn(
    state: ScrollState,
    modifier: Modifier,
    moreAboveTag: String,
    moreBelowTag: String,
    spacing: Dp,
    content: @Composable ColumnScope.() -> Unit,
) {
    Box(modifier) {
        Column(
            Modifier.fillMaxSize().verticalScroll(state),
            verticalArrangement = Arrangement.spacedBy(spacing),
            content = content,
        )
        if (state.canScrollBackward) EdgeFade(Modifier.align(Alignment.TopCenter).testTag(moreAboveTag), towardsTop = true)
        if (state.canScrollForward) EdgeFade(Modifier.align(Alignment.BottomCenter).testTag(moreBelowTag), towardsTop = false)
    }
}

/** A band that fades the list into the ground at its top edge ([towardsTop]) or its bottom edge. */
@Composable
private fun EdgeFade(modifier: Modifier, towardsTop: Boolean) {
    val clear = AircastColors.Ground.copy(alpha = 0f)
    val colors = if (towardsTop) listOf(AircastColors.Ground, clear) else listOf(clear, AircastColors.Ground)
    Box(modifier.fillMaxWidth().height(EdgeFadeHeight).background(Brush.verticalGradient(colors)))
}

/**
 * When this element or anything inside it takes the focus, scrolls the whole element into view in the enclosing
 * [FadingScrollColumn], with [EdgeFadeHeight] to spare on each side so no fade covers it. A focused button scrolls
 * its whole row, not only itself.
 */
fun Modifier.revealWhenFocused(): Modifier = composed {
    val bring = remember { BringIntoViewRequester() }
    val scope = rememberCoroutineScope()
    var size by remember { mutableStateOf(IntSize.Zero) }
    val fade = with(LocalDensity.current) { EdgeFadeHeight.toPx() }
    this
        .onSizeChanged { size = it }
        .bringIntoViewRequester(bring)
        .onFocusChanged { focus ->
            if (focus.hasFocus) {
                scope.launch { bring.bringIntoView(Rect(0f, -fade, size.width.toFloat(), size.height + fade)) }
            }
        }
}
