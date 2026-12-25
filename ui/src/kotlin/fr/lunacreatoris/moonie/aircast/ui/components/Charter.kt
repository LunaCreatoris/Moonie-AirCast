package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.text.TextMeasurer
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.TextUnit
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.FloatShape
import fr.lunacreatoris.moonie.aircast.ui.theme.Inks
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import fr.lunacreatoris.moonie.aircast.ui.theme.msp

/*
 * The charter's shared pieces: titles in Ms Madi, the state label, the app trait and brand, floating panels, the
 * PIN cells and the countdown bar. Texts come from the screens (string resources), never from here.
 */

/** Ms Madi's strokes are thin for a TV: titles draw a stroke of 2 % of their size over the fill. */
private const val TITLE_STROKE_RATIO = 0.02f

/**
 * [text] drawn twice in [style]: the fill, then a stroke [TITLE_STROKE_RATIO] of the size wide over it. The stroke
 * copy carries no semantics, so the title is read and found once.
 */
@Composable
private fun StrokedText(text: String, style: TextStyle, maxLines: Int, textAlign: TextAlign?, modifier: Modifier = Modifier) {
    val density = LocalDensity.current
    val stroke = strokeWidth(style, density)
    val color = LocalInks.current.ink
    Box(modifier) {
        AircastText(text, style = style, color = color, textAlign = textAlign, maxLines = maxLines)
        if (stroke > 0f) AircastText(
            text,
            modifier = Modifier.clearAndSetSemantics {},
            style = style.copy(drawStyle = Stroke(width = stroke)),
            color = color,
            textAlign = textAlign,
            maxLines = maxLines,
        )
    }
}

/**
 * The stroke's width for [style], or 0 when its size is not in sp (unspecified, or in em, which only the text layout
 * resolves): such a title is drawn without its stroke rather than failing.
 */
private fun strokeWidth(style: TextStyle, density: Density): Float =
    if (style.fontSize.isSp) with(density) { style.fontSize.toPx() } * TITLE_STROKE_RATIO else 0f

/**
 * A screen's title in Ms Madi (84 px), shrunk down to [minFontSize] rather than splitting a word across two lines
 * in a long translation (see [fitWords]). Its width is the one its parent gives it.
 */
@Composable
fun ScreenTitle(
    text: String,
    modifier: Modifier = Modifier,
    style: TextStyle = AircastType.Title,
    minFontSize: TextUnit = 56.msp,
) {
    BoxWithConstraints(modifier) {
        val measurer = rememberTextMeasurer()
        val width = constraints.maxWidth
        val fitted = remember(text, style, width, minFontSize, measurer) {
            fitWords(measurer, text, style, width, minFontSize)
        }
        StrokedText(text, fitted, maxLines = Int.MAX_VALUE, textAlign = null)
    }
}

/**
 * Home's receiver name in Ms Madi (132 px) on one line: a long name shrinks down to [minFontSize] (see
 * [fitOneLine]), and what still does not fit ends in an ellipsis. Centred in the width its parent gives it.
 */
@Composable
fun HeroTitle(text: String, modifier: Modifier = Modifier, minFontSize: TextUnit = 84.msp) {
    BoxWithConstraints(modifier, contentAlignment = Alignment.Center) {
        val measurer: TextMeasurer = rememberTextMeasurer()
        val width = constraints.maxWidth
        val fitted = remember(text, width, minFontSize, measurer) {
            fitOneLine(measurer, text, AircastType.Hero, width, minFontSize)
        }
        StrokedText(text, fitted, maxLines = 1, textAlign = TextAlign.Center)
    }
}

/** The four states a [StateLabel] shows. */
enum class StateKind { Info, Success, Warning, Danger }

/** The word colour and the dot colour of [kind] in [inks]. */
internal fun stateColors(kind: StateKind, inks: Inks): Pair<Color, Color> = when (kind) {
    StateKind.Info -> inks.info to inks.infoDot
    StateKind.Success -> inks.success to inks.successDot
    StateKind.Warning -> inks.warning to inks.warningDot
    StateKind.Danger -> inks.danger to inks.dangerDot
}

/**
 * A state in a word after an 11 px dot ("Ready to receive" a success, "Failed" a danger), both in the current
 * inks: one light tint on the ground; on chalk, a vivid dot beside a darker word.
 */
@Composable
fun StateLabel(text: String, kind: StateKind, modifier: Modifier = Modifier) {
    val (word, dot) = stateColors(kind, LocalInks.current)
    Row(modifier, verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.mpx)) {
        Box(Modifier.size(11.mpx).clip(CircleShape).background(dot))
        AircastText(text, style = AircastType.Detail, color = word, maxLines = 1)
    }
}

/** The app's trait: a 3 px underline in the app colour, as wide as its parent unless [modifier] sets a width. */
@Composable
fun AppTrait(modifier: Modifier = Modifier) {
    Box(modifier.fillMaxWidth().height(3.mpx).background(AircastColors.App))
}

/**
 * The app's brand: its mark ([markSize]), then its [name] in the brand style with the app trait under it, and
 * [version] (if any) under that in small mono, muted.
 */
@Composable
fun Brand(name: String, version: String?, markSize: Dp, modifier: Modifier = Modifier) {
    Row(modifier, verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.mpx)) {
        Image(painterResource(R.drawable.aircast_mark), contentDescription = null, modifier = Modifier.size(markSize))
        Column(verticalArrangement = Arrangement.spacedBy(4.mpx)) {
            Column(Modifier.width(IntrinsicSize.Max), verticalArrangement = Arrangement.spacedBy(4.mpx)) {
                AircastText(name, style = AircastType.Brand, maxLines = 1)
                AppTrait()
            }
            if (!version.isNullOrEmpty()) {
                AircastText(version, style = AircastType.MonoDetail, color = LocalInks.current.muted, maxLines = 1)
            }
        }
    }
}

/**
 * A panel floating over the ground or a stream (the quick menu, the nerd strip): [background] (raised, or the
 * veil over a stream), rounded [FloatShape], padded 12 px.
 */
@Composable
fun FloatingPanel(
    modifier: Modifier = Modifier,
    background: Color = AircastColors.Raised,
    content: @Composable ColumnScope.() -> Unit,
) {
    Column(modifier.background(background, FloatShape).padding(12.mpx), content = content)
}

/** The PIN's digits: one 88 x 112 px raised square cell per digit, 16 px apart, the digit in the code style. */
@Composable
fun PinDigits(digits: List<Char>, modifier: Modifier = Modifier) {
    Row(modifier, horizontalArrangement = Arrangement.spacedBy(16.mpx)) {
        for (digit in digits) {
            Box(Modifier.size(88.mpx, 112.mpx).background(AircastColors.Raised), contentAlignment = Alignment.Center) {
                AircastText(digit.toString(), style = AircastType.Code, maxLines = 1)
            }
        }
    }
}

/**
 * A 4 px countdown bar: the line colour's track, filled in ink from the start for the [remaining] share (0 to 1,
 * clamped). As wide as its parent unless [modifier] sets a width.
 */
@Composable
fun CountdownBar(remaining: Float, modifier: Modifier = Modifier) {
    val share = if (remaining.isNaN()) 0f else remaining.coerceIn(0f, 1f)
    Box(modifier.fillMaxWidth().height(4.mpx).background(AircastColors.Line)) {
        if (share > 0f) Box(Modifier.fillMaxWidth(share).height(4.mpx).background(AircastColors.Ink))
    }
}
