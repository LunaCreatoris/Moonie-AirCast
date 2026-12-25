package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.graphics.vector.PathParser
import androidx.compose.ui.unit.Dp

/*
 * Filled icons vendored from Google Material Symbols (Apache License 2.0). Their path data is copied unchanged
 * from google/material-design-icons at commit 10ecc14790612ca8fd164e3f4ffe9c16fc50d5b7, in the symbols' own
 * 960 unit box whose top edge sits at y = -960. LineIcon strokes the mockups' icons; a symbol is filled, so it
 * gets its own drawing here. Kept in this folder until the components promote it.
 */

/** Path data of the vendored Material Symbols. */
internal object SymbolPaths {
    /** symbols/web/refresh/materialsymbolsrounded/refresh_24px.svg */
    const val REFRESH =
        "M480-160q-134 0-227-93t-93-227q0-134 93-227t227-93q69 0 132 28.5T720-690v-70q0-17 11.5-28.5T760-800" +
            "q17 0 28.5 11.5T800-760v200q0 17-11.5 28.5T760-520H560q-17 0-28.5-11.5T520-560q0-17 11.5-28.5T560-600" +
            "h128q-32-56-87.5-88T480-720q-100 0-170 70t-70 170q0 100 70 170t170 70q68 0 124.5-34.5T692-367" +
            "q8-14 22.5-19.5t29.5-.5q16 5 23 21t-1 30q-41 80-117 128t-169 48Z"

    /** symbols/web/pause/materialsymbolsrounded/pause_fill1_24px.svg */
    const val PAUSE =
        "M640-200q-33 0-56.5-23.5T560-280v-400q0-33 23.5-56.5T640-760q33 0 56.5 23.5T720-680v400q0 33-23.5 56.5" +
            "T640-200Zm-320 0q-33 0-56.5-23.5T240-280v-400q0-33 23.5-56.5T320-760q33 0 56.5 23.5T400-680v400" +
            "q0 33-23.5 56.5T320-200Z"

}

/** The side of a Material Symbol's box, in its own units. */
private const val SYMBOL_BOX = 960f

/** A filled Material Symbol from [pathData], [size] square, in [color]. */
@Composable
internal fun SymbolIcon(pathData: String, color: Color, size: Dp, modifier: Modifier = Modifier) {
    val path = remember(pathData) { PathParser().parsePathString(pathData).toPath() }
    Canvas(modifier.size(size)) {
        val scale = this.size.minDimension / SYMBOL_BOX
        scale(scale, pivot = Offset.Zero) {
            translate(top = SYMBOL_BOX) { drawPath(path, color) }
        }
    }
}
