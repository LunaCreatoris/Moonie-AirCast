package fr.lunacreatoris.moonie.aircast.ui.theme

import androidx.compose.foundation.background
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.unit.Dp

/*
 * The D-pad focus of the charter: the targeted control is filled in chalk ([focusFill]) and everything written in
 * it turns to the inks readable on chalk ([FocusInks]). Controls are square; only floating panels are rounded.
 */

/** The corner radius of floating panels (the quick menu, the nerd strip). */
val FloatRadius: Dp = 12.mpx

/** The shape of floating panels. */
val FloatShape: RoundedCornerShape = RoundedCornerShape(FloatRadius)

/**
 * Paints a control's background: the chalk fill when [focused], [idle] otherwise. The fill never changes the
 * control's size, so focusing never moves the layout.
 */
fun Modifier.focusFill(focused: Boolean, idle: Color = Color.Transparent, shape: Shape = RectangleShape): Modifier =
    background(if (focused) AircastColors.Ink else idle, shape)

/** Gives [content] the inks of a chalk fill while [focused], so its text and icons stay readable on it. */
@Composable
fun FocusInks(focused: Boolean, content: @Composable () -> Unit) {
    CompositionLocalProvider(LocalInks provides if (focused) AircastInks.OnChalk else LocalInks.current, content = content)
}
