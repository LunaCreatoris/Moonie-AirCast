package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.style.TextAlign
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.FocusInks
import fr.lunacreatoris.moonie.aircast.ui.theme.Inks
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.focusFill
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import fr.lunacreatoris.moonie.aircast.ui.theme.msp

/*
 * The six settings row shapes: link, toggle, cycle, stepper, check and info. A row is flat on the ground, 84 px high at
 * least, padded 12 x 24 px, with a 1 px line under it; focused, it is filled in chalk and its texts turn dark.
 * Chevrons and step marks are composed only in edit mode, where left and right change the value; idle, a cycle or
 * stepper value sits at the row's end, lined up with every other row's value. Texts come from the screen (string
 * resources), never from here.
 */

/** The rows' corner radius, also the edit scrim's hole: rows are square. */
private val RowCorner = 0.mpx

/** The frame and the label column shared by every row; [trailing] draws the row's end in the row's inks. */
@Composable
private fun RowFrame(
    label: String,
    hint: String?,
    modifier: Modifier,
    focused: Boolean,
    danger: Boolean = false,
    trailing: @Composable RowScope.(Inks) -> Unit,
) {
    Row(
        modifier = modifier
            .fillMaxWidth()
            .heightIn(min = 84.mpx)
            .focusFill(focused)
            .drawBehind {
                val line = 1.mpx.toPx()
                drawRect(AircastColors.Line, topLeft = Offset(0f, size.height - line), size = Size(size.width, line))
            }
            .padding(horizontal = 24.mpx, vertical = 12.mpx),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(16.mpx),
    ) {
        FocusInks(focused) {
            val inks = LocalInks.current
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.mpx)) {
                AircastText(label, style = AircastType.Name, color = if (danger) inks.danger else inks.ink)
                if (!hint.isNullOrEmpty()) AircastText(hint, style = AircastType.Detail, color = inks.muted)
            }
            trailing(inks)
        }
    }
}

/** Opens another screen: [value] (if any) at the row's end. [danger] paints the label in the danger colour. */
@Composable
fun LinkRow(
    label: String,
    hint: String?,
    value: String?,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    valueMono: Boolean = false,
    danger: Boolean = false,
) {
    val focus = rememberFocusState()
    RowFrame(
        label = label,
        hint = hint,
        modifier = modifier.tvClickable(focus, onClick = onClick),
        focused = focus.focused.value,
        danger = danger,
    ) { inks ->
        if (!value.isNullOrEmpty()) {
            AircastText(value, style = if (valueMono) AircastType.Mono else AircastType.Body, color = inks.soft, maxLines = 1)
        }
    }
}

/**
 * Runs an action in place (Check now): OK calls [onClick], nothing opens and no value shows; [hint] is where the
 * screen says how the action goes.
 */
@Composable
fun CheckRow(label: String, hint: String?, onClick: () -> Unit, modifier: Modifier = Modifier) {
    val focus = rememberFocusState()
    RowFrame(
        label = label,
        hint = hint,
        modifier = modifier.tvClickable(focus, onClick = onClick).semantics { role = Role.Button },
        focused = focus.focused.value,
    ) { }
}

/** An on / off setting, written On or Off at the row's end: OK flips it. */
@Composable
fun ToggleRow(label: String, hint: String?, on: Boolean, onToggle: () -> Unit, modifier: Modifier = Modifier) {
    val focus = rememberFocusState()
    val state = stringResource(if (on) R.string.aircast_on else R.string.aircast_off)
    RowFrame(
        label = label,
        hint = hint,
        modifier = modifier
            .tvClickable(focus, onClick = onToggle)
            .semantics {
                role = Role.Switch
                stateDescription = state
            },
        focused = focus.focused.value,
    ) { inks ->
        AircastText(state, style = AircastType.Body, color = if (on) inks.ink else inks.muted, maxLines = 1)
    }
}

/**
 * One of several values. Focused, left and right move the focus; OK enters edit mode (the chevrons show, the rest
 * of the screen dims), where left and right step through the values live; OK or Back leaves it.
 * [initiallyEditing] starts the row in edit mode (goldens).
 */
@Composable
fun CycleRow(
    label: String,
    hint: String?,
    value: String,
    onPrevious: () -> Unit,
    onNext: () -> Unit,
    modifier: Modifier = Modifier,
    initiallyEditing: Boolean = false,
) {
    val focus = rememberFocusState()
    val edit = rememberEditState(RowCorner, initiallyEditing)
    RowFrame(
        label = label,
        hint = hint,
        modifier = modifier.then(edit.modifier(onPrevious, onNext)).tvClickable(focus, onClick = edit::toggle),
        focused = focus.focused.value,
    ) { inks ->
        // Idle, the value sits at the row's end like every other row's value; the chevrons come with edit mode.
        if (edit.editing) {
            LineIcon(IconPaths.CHEVRON_LEFT, inks.ink, 20.mpx)
            AircastText(
                value,
                modifier = Modifier.widthIn(min = 150.mpx),
                style = AircastType.Body,
                color = inks.soft,
                textAlign = TextAlign.Center,
                maxLines = 1,
            )
            LineIcon(IconPaths.CHEVRON_RIGHT, inks.ink, 20.mpx)
        } else {
            AircastText(value, style = AircastType.Body, color = inks.soft, textAlign = TextAlign.End, maxLines = 1)
        }
    }
}

/**
 * A number between a minus and a plus mark (the A/V offset, the screen border). The row takes the focus as a
 * whole, like a cycle row: OK enters edit mode (the marks show), where left and right step down and up live;
 * OK or Back leaves it. [canDecrease] and [canIncrease] say whether a step is still possible; a mark at its end
 * dims. [onEditingChange] hears each entry into and exit from edit mode, the row leaving the screen included.
 */
@Composable
fun StepperRow(
    label: String,
    hint: String?,
    value: String,
    onDecrease: () -> Unit,
    onIncrease: () -> Unit,
    modifier: Modifier = Modifier,
    canDecrease: Boolean = true,
    canIncrease: Boolean = true,
    initiallyEditing: Boolean = false,
    onEditingChange: (Boolean) -> Unit = {},
) {
    val focus = rememberFocusState()
    val edit = rememberEditState(RowCorner, initiallyEditing)
    val editingListener by rememberUpdatedState(onEditingChange)
    val editing = edit.editing
    DisposableEffect(editing) {
        editingListener(editing)
        onDispose { if (editing) editingListener(false) }
    }
    RowFrame(
        label = label,
        hint = hint,
        modifier = modifier
            .then(edit.modifier(onLeft = { if (canDecrease) onDecrease() }, onRight = { if (canIncrease) onIncrease() }))
            .tvClickable(focus, onClick = edit::toggle),
        focused = focus.focused.value,
    ) { inks ->
        // Idle, the value sits at the row's end like every other row's value; the marks come with edit mode.
        if (edit.editing) {
            StepMark("\u2212", stringResource(R.string.aircast_step_down), canDecrease, inks)
            AircastText(
                value,
                modifier = Modifier.widthIn(min = 120.mpx),
                style = AircastType.Mono,
                color = inks.soft,
                textAlign = TextAlign.Center,
                maxLines = 1,
            )
            StepMark("+", stringResource(R.string.aircast_step_up), canIncrease, inks)
        } else {
            AircastText(value, style = AircastType.Mono, color = inks.soft, textAlign = TextAlign.End, maxLines = 1)
        }
    }
}

/** A 44 px square step mark with a 1 px outline, composed only in edit mode; a mark at its end dims. */
@Composable
private fun StepMark(symbol: String, description: String, enabled: Boolean, inks: Inks) {
    val color = if (enabled) inks.ink else inks.muted.copy(alpha = 0.5f)
    Box(
        Modifier
            .size(44.mpx)
            .semantics { contentDescription = description }
            .border(1.mpx, color),
        contentAlignment = Alignment.Center,
    ) {
        AircastText(symbol, style = AircastType.Name.copy(fontSize = 28.msp, lineHeight = 28.msp), color = color)
    }
}

/** A read-only value, in the monospaced font unless [valueMono] is false. */
@Composable
fun InfoRow(label: String, hint: String?, value: String, modifier: Modifier = Modifier, valueMono: Boolean = true) {
    RowFrame(label = label, hint = hint, modifier = modifier, focused = false) { inks ->
        AircastText(value, style = if (valueMono) AircastType.Mono else AircastType.Body, color = inks.soft, maxLines = 1)
    }
}
