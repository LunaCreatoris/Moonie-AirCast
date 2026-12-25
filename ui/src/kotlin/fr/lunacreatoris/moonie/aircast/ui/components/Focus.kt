package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsFocusedAsState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.State
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier

/** An interaction source and whether it holds the focus, for a control drawn with focusFill. */
class FocusState(val interactions: MutableInteractionSource, val focused: State<Boolean>)

@Composable
fun rememberFocusState(): FocusState {
    val interactions = remember { MutableInteractionSource() }
    return FocusState(interactions, interactions.collectIsFocusedAsState())
}

/** Clickable with OK / Enter, focusable with the D-pad, no ripple (the chalk fill is the only feedback). */
fun Modifier.tvClickable(state: FocusState, enabled: Boolean = true, onClick: () -> Unit): Modifier =
    clickable(interactionSource = state.interactions, indication = null, enabled = enabled, onClick = onClick)
