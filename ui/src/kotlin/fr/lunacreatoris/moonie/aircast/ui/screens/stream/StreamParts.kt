package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithCache
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.layout.Layout
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.isSpecified
import fr.lunacreatoris.moonie.aircast.core.Clock
import fr.lunacreatoris.moonie.aircast.core.ui.Countdown
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import kotlinx.coroutines.delay

/*
 * Pieces shared by the stream screens: the Moon backdrop and its veil, the uncarded dialog column and its header,
 * the row of buttons, the audio progress bar, and the countdown driver of the Ask and Connection lost screens.
 */

/** Test tags of the shared pieces. */
object StreamTags {
    const val MOON = "stream-moon"
}

/**
 * The veil over the Moon photograph, as shares of the screen's height: solid night down to [VEIL_SOLID_TOP] and
 * from [VEIL_SOLID_BOTTOM], where the controls sit, and [VEIL_MIDDLE_ALPHA] between [VEIL_OPEN_TOP] and
 * [VEIL_OPEN_BOTTOM], where the photo shows. A radial veil over the centre, where the text is, brings it up to
 * [VEIL_CENTRE_ALPHA] there, and leaves the sides of the photo visible.
 */
internal const val VEIL_SOLID_TOP = 0.16f
internal const val VEIL_OPEN_TOP = 0.36f
internal const val VEIL_OPEN_BOTTOM = 0.64f
internal const val VEIL_SOLID_BOTTOM = 0.84f
internal const val VEIL_MIDDLE_ALPHA = 0.6f
internal const val VEIL_CENTRE_ALPHA = 0.78f

/** The radial veil's radius, as a share of the screen's width. */
private const val VEIL_CENTRE_RADIUS = 0.42f

/**
 * The radial veil's own opacity at the centre: over the middle veil, it brings the centre to [VEIL_CENTRE_ALPHA]
 * (the two veils stack: 1 - (1 - a) (1 - b)).
 */
internal val VEIL_RADIAL_ALPHA: Float = 1f - (1f - VEIL_CENTRE_ALPHA) / (1f - VEIL_MIDDLE_ALPHA)

/**
 * The charter's Moon background, for the screens where one waits or arrives (Home, Connection lost): the site's
 * photograph cropped to the screen, under a veil that ends in solid night at the top and the bottom and darkens
 * the centre. Nothing but the centre's text is drawn on the photo: [content] keeps its controls on the solid parts.
 */
@Composable
internal fun MoonBackdrop(modifier: Modifier = Modifier, content: @Composable BoxScope.() -> Unit) {
    Box(modifier.fillMaxSize().background(AircastColors.Ground)) {
        Image(
            painterResource(R.drawable.aircast_home_moon),
            contentDescription = null,
            modifier = Modifier.fillMaxSize().testTag(StreamTags.MOON),
            contentScale = ContentScale.Crop,
        )
        Box(Modifier.fillMaxSize().moonVeil())
        content()
    }
}

private fun Modifier.moonVeil(): Modifier = drawWithCache {
    val night = AircastColors.Ground
    val vertical = Brush.verticalGradient(
        0f to night,
        VEIL_SOLID_TOP to night,
        VEIL_OPEN_TOP to night.copy(alpha = VEIL_MIDDLE_ALPHA),
        VEIL_OPEN_BOTTOM to night.copy(alpha = VEIL_MIDDLE_ALPHA),
        VEIL_SOLID_BOTTOM to night,
        1f to night,
    )
    val radial = Brush.radialGradient(
        0f to night.copy(alpha = VEIL_RADIAL_ALPHA),
        1f to Color.Transparent,
        center = Offset(size.width / 2f, size.height / 2f),
        radius = size.width * VEIL_CENTRE_RADIUS,
    )
    onDrawBehind {
        drawRect(vertical)
        drawRect(radial)
    }
}

/**
 * The frame of the PIN, Ask and No picture screens: no card, the content centred on the ground [gap] apart, at
 * most [maxWidth] wide, inside the TV's 64 x 48 px safe area.
 */
@Composable
internal fun StreamDialog(
    modifier: Modifier = Modifier,
    gap: Dp = 26.mpx,
    maxWidth: Dp = 900.mpx,
    content: @Composable ColumnScope.() -> Unit,
) {
    Box(
        modifier.fillMaxSize().background(AircastColors.Ground).padding(horizontal = 64.mpx, vertical = 48.mpx),
        contentAlignment = Alignment.Center,
    ) {
        Column(
            Modifier.widthIn(max = maxWidth),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(gap),
            content = content,
        )
    }
}

/**
 * The most lines of a title or a body that holds a client's name. The reducers already clean the name (no line
 * breaks, at most an mDNS label's size), and these bounds keep the screens whole even so: text past them ends in
 * an ellipsis rather than pushing the buttons off the screen.
 */
internal const val CLIENT_TEXT_MAX_LINES = 2
internal const val CLIENT_BODY_MAX_LINES = 4

/**
 * A body that holds a client's name, soft and centred, at most [CLIENT_BODY_MAX_LINES] lines. Its ink may reach
 * [inkBelow] under its box, so ordinary descenders keep showing; combining marks a client hangs under its name on
 * the last line are cut there and never run onto what follows.
 */
@Composable
internal fun ClientBody(text: String, style: TextStyle, inkBelow: Dp, modifier: Modifier = Modifier) {
    AircastText(
        text,
        modifier = modifier.clipInk(below = inkBelow),
        style = style,
        color = AircastColors.InkSoft,
        textAlign = TextAlign.Center,
        maxLines = CLIENT_BODY_MAX_LINES,
    )
}

/**
 * Clips what this element draws to [above] over its top and [below] under its bottom; a side left unspecified,
 * like the left and right ones, keeps its ink up to one box past it, so only what reaches toward the lines above
 * or below is cut.
 */
internal fun Modifier.clipInk(above: Dp = Dp.Unspecified, below: Dp = Dp.Unspecified): Modifier = drawWithContent {
    val top = if (above.isSpecified) -above.toPx() else -size.height
    val bottom = size.height + if (below.isSpecified) below.toPx() else size.height
    clipRect(left = -size.width, top = top, right = size.width * 2, bottom = bottom) {
        this@drawWithContent.drawContent()
    }
}

/**
 * [name] (a client's, already cleaned by the reducers) between a first strong isolate and its pop (U+2068,
 * U+2069), for insertion into a sentence: a name in a right-to-left script then reads as one unit and cannot
 * reorder the punctuation or the words around it.
 */
internal fun isolated(name: String): String = "\u2068$name\u2069"

/** The Moonie AirCast mark at [size]; decorative. */
@Composable
internal fun Mark(size: Dp, modifier: Modifier = Modifier) {
    Image(painterResource(R.drawable.aircast_mark), contentDescription = null, modifier = modifier.size(size))
}

/** The top of the PIN and Ask screens: the mark and the receiver's name, soft. */
@Composable
internal fun DialogHeader(receiverName: String) {
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.mpx)) {
        Mark(40.mpx)
        AircastText(receiverName, style = AircastType.Body, color = AircastColors.InkSoft, maxLines = 1)
    }
}

/**
 * Buttons side by side, [gap] apart and centred; stacked one under the other, centred, when a translation makes
 * them wider together than the room they have, so no button is ever cut or pushed off the screen.
 */
@Composable
internal fun ButtonRow(modifier: Modifier = Modifier, gap: Dp = 12.mpx, content: @Composable () -> Unit) {
    Layout(content, modifier) { measurables, constraints ->
        val space = gap.roundToPx()
        val loose = constraints.copy(minWidth = 0, minHeight = 0)
        val placeables = measurables.map { it.measure(loose) }
        val gaps = space * (placeables.size - 1).coerceAtLeast(0)
        val rowWidth = placeables.sumOf { it.width } + gaps
        if (rowWidth <= constraints.maxWidth) {
            val height = placeables.maxOfOrNull { it.height } ?: 0
            layout(rowWidth.coerceAtLeast(constraints.minWidth), height.coerceAtLeast(constraints.minHeight)) {
                var x = 0
                for (placeable in placeables) {
                    placeable.placeRelative(x, (height - placeable.height) / 2)
                    x += placeable.width + space
                }
            }
        } else {
            val width = (placeables.maxOfOrNull { it.width } ?: 0).coerceAtMost(constraints.maxWidth)
            val height = placeables.sumOf { it.height } + gaps
            layout(width.coerceAtLeast(constraints.minWidth), height.coerceAtLeast(constraints.minHeight)) {
                var y = 0
                for (placeable in placeables) {
                    placeable.placeRelative((width - placeable.width) / 2, y)
                    y += placeable.height + space
                }
            }
        }
    }
}

/** A 4 px square bar on the line colour, filled with [fill] (the Moon blue, progress only) up to [fraction]. */
@Composable
internal fun ProgressBar(fraction: Float, modifier: Modifier = Modifier, fill: Color = AircastColors.Lune) {
    Box(modifier.fillMaxWidth().height(4.mpx).background(AircastColors.Line)) {
        val filled = if (fraction.isNaN()) 0f else fraction.coerceIn(0f, 1f)
        if (filled > 0f) {
            Box(Modifier.fillMaxWidth(filled).fillMaxHeight().background(fill))
        }
    }
}

/** How often a running countdown reads the clock again, in milliseconds. */
internal const val COUNTDOWN_TICK_MS: Long = 200L

/**
 * The seconds left on [countdown], read from [clock] every [COUNTDOWN_TICK_MS]. [onExpired] runs once when it
 * reaches zero. The clock is injected, so tests move it by hand (ManualClock) and the screen follows.
 */
@Composable
internal fun rememberSecondsLeft(countdown: Countdown, clock: Clock, onExpired: () -> Unit): Int {
    var left by remember(countdown, clock) { mutableIntStateOf(countdown.secondsLeft(clock.nowMonotonicMs())) }
    val expired by rememberUpdatedState(onExpired)
    LaunchedEffect(countdown, clock) {
        while (true) {
            left = countdown.secondsLeft(clock.nowMonotonicMs())
            if (left == 0) {
                expired()
                break
            }
            delay(COUNTDOWN_TICK_MS)
        }
    }
    return left
}
