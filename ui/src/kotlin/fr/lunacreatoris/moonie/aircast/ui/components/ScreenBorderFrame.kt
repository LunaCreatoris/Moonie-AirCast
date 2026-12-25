package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.testTag
import fr.lunacreatoris.moonie.aircast.core.ui.borderMargin
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/** Test tag of the screen border's calibration frame. */
object ScreenBorderTags {
    const val FRAME: String = "screen-border-frame"
}

/** The frame line's width, thin but bright enough to see on the TV from the couch. */
private val FrameLine = 3.mpx

/**
 * The calibration view of the screen border, drawn over the whole screen while the border is being changed: a thin
 * ink line runs just inside the border, where the mirrored picture will end. On a TV that crops its edges, the
 * user raises the border until the four sides of the line show. [permille] is the border in per mille of the screen's shorter side ([borderMargin]),
 * reckoned in real pixels from the space this is given, so the line falls exactly where the picture's edge will.
 */
@Composable
fun ScreenBorderFrame(permille: Int, modifier: Modifier = Modifier) {
    Canvas(modifier.fillMaxSize().testTag(ScreenBorderTags.FRAME)) {
        val inset = borderMargin(size.width.toInt(), size.height.toInt(), permille).toFloat()
        val inner = Size(size.width - 2 * inset, size.height - 2 * inset)
        // The stroke is centred on its path: half a line in from the inner edge keeps the whole line inside.
        val line = FrameLine.toPx()
        drawRect(
            color = AircastColors.Ink,
            topLeft = Offset(inset + line / 2, inset + line / 2),
            size = Size(inner.width - line, inner.height - line),
            style = Stroke(width = line),
        )
    }
}
