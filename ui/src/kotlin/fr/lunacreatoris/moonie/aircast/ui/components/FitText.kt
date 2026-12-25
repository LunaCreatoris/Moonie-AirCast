package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextLayoutResult
import androidx.compose.ui.text.TextMeasurer
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.sp
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalTextStyle

/*
 * Text that never breaks a line inside a word. Translations make words longer than the column a mockup sized for
 * English ("Configurações" in a 280 px nav column): rather than splitting the word, the text shrinks until every
 * word fits its line, down to a floor. Lines still wrap between words as usual.
 */

/** How much [WordFitText] shrinks the font at each try, in sp: small enough that the result looks chosen. */
private const val FIT_STEP_SP = 0.5f

/** The largest size a fit works on, in sp: far above any TV text, and small enough that every step counts. */
internal const val MAX_FIT_SP = 4096f

/** How many steps of [FIT_STEP_SP] lie between [full] and [floor] (both in sp, floor no higher than full). */
private fun fitSteps(full: Float, floor: Float): Int = kotlin.math.ceil((full - floor) / FIT_STEP_SP).toInt()

/**
 * Whether this layout breaks a line inside a word: a line that starts between two letters or digits, so not after
 * a space, a hyphen or another separator.
 */
fun TextLayoutResult.breaksInsideWord(): Boolean {
    val text = layoutInput.text.text
    for (line in 1 until lineCount) {
        val start = getLineStart(line)
        if (start <= 0 || start >= text.length) continue
        if (text[start - 1].isLetterOrDigit() && text[start].isLetterOrDigit()) return true
    }
    return false
}

/**
 * The sizes a fit runs between, in sp: from [fontSize] down to [minFontSize] (never above [fontSize]), or null when
 * there is nothing to fit: a size that is not in sp (unspecified, or in em, which only the layout resolves), not
 * positive and finite, or above [MAX_FIT_SP]. A floor that is not a positive, finite sp size means no shrinking at all.
 */
internal fun fitRange(fontSize: TextUnit, minFontSize: TextUnit): Pair<Float, Float>? {
    if (!fontSize.isSp) return null
    val full = fontSize.value
    if (!full.isFinite() || full <= 0f || full > MAX_FIT_SP) return null
    val floor = if (minFontSize.isSp && minFontSize.value.isFinite() && minFontSize.value > 0f) minFontSize.value else full
    return full to minOf(floor, full)
}

/**
 * The largest form of [style], from its own size down to [minFontSize], in which [text] laid out [maxWidth] px wide
 * breaks no word. The line height shrinks in the same ratio. When even the floor splits a word (a single word far
 * too long for the width), the floor is returned: the smallest break that can be had.
 */
fun fitWords(measurer: TextMeasurer, text: String, style: TextStyle, maxWidth: Int, minFontSize: TextUnit): TextStyle {
    val (full, floor) = fitRange(style.fontSize, minFontSize) ?: return style
    if (maxWidth <= 0 || maxWidth == Constraints.Infinity) return style
    // Each try is counted from the full size, never by subtracting step after step, so the number of tries is
    // known before starting and every one moves (a step lost in a large float would loop for ever).
    for (step in 0..fitSteps(full, floor)) {
        val size = full - step * FIT_STEP_SP
        if (size < floor) break
        val candidate = scaled(style, size / full)
        val layout = measurer.measure(text, candidate, constraints = Constraints(maxWidth = maxWidth))
        if (!layout.breaksInsideWord()) return candidate
    }
    return scaled(style, floor / full)
}

internal fun scaled(style: TextStyle, ratio: Float): TextStyle {
    if (ratio == 1f) return style
    val line = style.lineHeight
    return style.copy(
        fontSize = (style.fontSize.value * ratio).sp,
        // A line height in em follows the font size by itself; only one in sp is scaled.
        lineHeight = if (line.isSp) (line.value * ratio).sp else line,
    )
}

/**
 * The largest form of [style], from its own size down to [minFontSize], in which [text] fits one line [maxWidth] px
 * wide. When even the floor is too wide, the floor is returned (the caller ellipsizes what is left).
 */
fun fitOneLine(measurer: TextMeasurer, text: String, style: TextStyle, maxWidth: Int, minFontSize: TextUnit): TextStyle {
    val (full, floor) = fitRange(style.fontSize, minFontSize) ?: return style
    if (maxWidth <= 0 || maxWidth == Constraints.Infinity) return style
    // Each try is counted from the full size, never by subtracting step after step, so the number of tries is
    // known before starting and every one moves (a step lost in a large float would loop for ever).
    for (step in 0..fitSteps(full, floor)) {
        val size = full - step * FIT_STEP_SP
        if (size < floor) break
        val candidate = scaled(style, size / full)
        val layout = measurer.measure(text, candidate, softWrap = false, maxLines = 1)
        if (layout.size.width <= maxWidth) return candidate
    }
    return scaled(style, floor / full)
}

/**
 * [AircastText] that shrinks [text] until no word is split across two lines, down to [minFontSize] (see
 * [fitWords]). Its width is the one its parent gives it.
 */
@Composable
fun WordFitText(
    text: String,
    minFontSize: TextUnit,
    modifier: Modifier = Modifier,
    style: TextStyle = LocalTextStyle.current,
    color: Color = Color.Unspecified,
) {
    BoxWithConstraints(modifier) {
        val measurer = rememberTextMeasurer()
        val width = constraints.maxWidth
        val fitted = remember(text, style, width, minFontSize, measurer) {
            fitWords(measurer, text, style, width, minFontSize)
        }
        AircastText(text, style = fitted, color = color)
    }
}
