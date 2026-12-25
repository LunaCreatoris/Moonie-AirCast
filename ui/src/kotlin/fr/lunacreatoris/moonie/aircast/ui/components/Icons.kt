package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.graphics.vector.PathParser
import androidx.compose.ui.unit.Dp

/**
 * A line icon drawn from SVG path data in a 24 x 24 box, stroked round like the mockups' icons. [pathData] comes
 * from the approved mockups; new icons come from Google Material Symbols (vendored), never drawn by hand.
 */
@Composable
fun LineIcon(pathData: String, color: Color, size: Dp, modifier: Modifier = Modifier, strokeWidth: Float = 2f) {
    val path = PathParser().parsePathString(pathData).toPath()
    Canvas(modifier.size(size)) {
        val scale = this.size.minDimension / 24f
        scale(scale, pivot = Offset.Zero) {
            drawPath(path, color, style = Stroke(width = strokeWidth, cap = StrokeCap.Round, join = StrokeJoin.Round))
        }
    }
}

/** Path data of the mockups' icons. */
object IconPaths {
    const val CHEVRON_LEFT = "M15 18l-6-6 6-6"
    const val CHEVRON_RIGHT = "M9 18l6-6-6-6"
}
