package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toArgb
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import java.awt.image.BufferedImage
import kotlin.math.abs

/** Reads ink off a rendered screen, for the tests that check where text may draw. */
internal object InkPixels {
    /** Pixels of [image] in rows [top] until [bottom] and columns [left] until [right] that are not [ground]. */
    fun count(image: BufferedImage, left: Int, top: Int, right: Int, bottom: Int, ground: Color = AircastColors.Ground): Int {
        val target = ground.toArgb()
        var found = 0
        for (y in top.coerceAtLeast(0) until bottom.coerceAtMost(image.height)) {
            for (x in left.coerceAtLeast(0) until right.coerceAtMost(image.width)) {
                val pixel = image.getRGB(x, y)
                if (!(0..16 step 8).all { shift -> abs((pixel shr shift and 0xFF) - (target shr shift and 0xFF)) <= 8 }) found++
            }
        }
        return found
    }
}
