package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.Layout
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.Dp
import fr.lunacreatoris.moonie.aircast.core.ui.QuickMenuUiState
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.EditState
import fr.lunacreatoris.moonie.aircast.ui.components.FloatingPanel
import fr.lunacreatoris.moonie.aircast.ui.components.LineIcon
import fr.lunacreatoris.moonie.aircast.ui.components.MenuButton
import fr.lunacreatoris.moonie.aircast.ui.components.rememberEditState
import fr.lunacreatoris.moonie.aircast.ui.components.rememberFocusState
import fr.lunacreatoris.moonie.aircast.ui.components.tvClickable
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.FocusInks
import fr.lunacreatoris.moonie.aircast.ui.theme.Inks
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.focusFill
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/*
 * The quick menu: a floating panel (raised, rounded, the only rounded thing on the stream), centred at the bottom
 * safe margin, holding a row of square menu buttons 4 px apart: Disconnect, Restart, Nerd mode, Mute, a divider,
 * then the A/V control. Restart ends the session and starts the receiver again, for a client that is connected
 * but whose picture never came. OK on the A/V control enters edit mode (components/Edit.kt), where left and right
 * move the offset live; OK or Back leaves it. Under the row, inside the panel, the hint line says which way the
 * offset leans and how the menu closes, so no text sits on the picture itself.
 */

/** The quick menu's focusable items, left to right. */
enum class QuickMenuItem {
    Disconnect,
    Restart,
    Nerd,
    Mute,
    AvSync,
}

/** Test tags of the quick menu's parts. */
object QuickMenuTags {
    const val BAR: String = "controls-menu"
    const val HINT: String = "controls-menu-hint"
    fun item(item: QuickMenuItem): String = "controls-menu-${item.name.lowercase()}"
}

/** The focus requesters of the menu's items, so the overlay can put the focus on one when it opens. */
class QuickMenuFocus {
    private val requesters = QuickMenuItem.entries.associateWith { FocusRequester() }

    fun requester(item: QuickMenuItem): FocusRequester = requesters.getValue(item)
}

/** Path data of the quick menu's icons, from the approved mockup. */
internal object ControlsIcons {
    const val POWER = "M18.4 6.6a9 9 0 1 1-12.8 0M12 2v10"
    const val CHART = "M3 3v18h18M7 14l4-4 3 3 5-6"
    const val SPEAKER_MUTED = "M11 5L6 9H2v6h4l5 4zM23 9l-6 6M17 9l6 6"
    const val SPEAKER = "M11 5L6 9H2v6h4l5 4zM15.5 8.5a5 5 0 0 1 0 7M19 5a10 10 0 0 1 0 14"
}

/**
 * The panel: the row of buttons, and the hint line under it; the caller places it at the bottom centre. The hint
 * is never wider than the row (it wraps to a second line instead), so a long translation never widens the panel.
 */
@Composable
fun QuickMenu(
    state: QuickMenuUiState,
    focus: QuickMenuFocus,
    onDisconnect: () -> Unit,
    onRestart: () -> Unit,
    onToggleNerd: () -> Unit,
    onToggleMute: () -> Unit,
    onStepAvOffset: (up: Boolean) -> Unit,
    modifier: Modifier = Modifier,
    avEdit: EditState = rememberEditState(AV_SYNC_CORNER),
) {
    val nerdState = stringResource(if (state.nerd) R.string.aircast_on else R.string.aircast_off)
    FloatingPanel(modifier.testTag(QuickMenuTags.BAR)) {
        RowWithHint(
            row = {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.mpx)) {
                    MenuButton(
                        text = stringResource(R.string.controls_disconnect),
                        onClick = onDisconnect,
                        modifier = itemModifier(focus, QuickMenuItem.Disconnect),
                        // The danger ink of the button's own background: light red on the panel, dark red on chalk.
                        leading = { _ -> LineIcon(ControlsIcons.POWER, LocalInks.current.danger, 20.mpx) },
                    )
                    MenuButton(
                        text = stringResource(R.string.controls_restart),
                        onClick = onRestart,
                        modifier = itemModifier(focus, QuickMenuItem.Restart),
                        leading = { color -> SymbolIcon(SymbolPaths.REFRESH, color, 20.mpx) },
                    )
                    MenuButton(
                        text = stringResource(R.string.controls_nerd),
                        onClick = onToggleNerd,
                        modifier = itemModifier(focus, QuickMenuItem.Nerd).semantics { stateDescription = nerdState },
                        active = state.nerd,
                        leading = { color -> LineIcon(ControlsIcons.CHART, color, 20.mpx) },
                    )
                    MenuButton(
                        text = stringResource(if (state.muted) R.string.controls_unmute else R.string.controls_mute),
                        onClick = onToggleMute,
                        modifier = itemModifier(focus, QuickMenuItem.Mute),
                        active = state.muted,
                        leading = { color ->
                            LineIcon(if (state.muted) ControlsIcons.SPEAKER_MUTED else ControlsIcons.SPEAKER, color, 20.mpx)
                        },
                    )
                    Box(Modifier.padding(horizontal = 6.mpx).width(1.mpx).height(28.mpx).background(AircastColors.Line))
                    AvSyncControl(state, itemModifier(focus, QuickMenuItem.AvSync), avEdit, onStepAvOffset)
                }
            },
            hint = { HintLine(state.avOffsetMs) },
        )
    }
}

private fun itemModifier(focus: QuickMenuFocus, item: QuickMenuItem): Modifier =
    Modifier.focusRequester(focus.requester(item)).testTag(QuickMenuTags.item(item))

/** The gap between the row of buttons and the hint line. */
private val HintGap = 8.mpx

/** [row] at its own width, then [hint] centred under it, [HintGap] apart and at most as wide as the row. */
@Composable
private fun RowWithHint(row: @Composable () -> Unit, hint: @Composable () -> Unit) {
    Layout(contents = listOf(row, hint)) { (rowMeasurables, hintMeasurables), constraints ->
        val loose = constraints.copy(minWidth = 0, minHeight = 0)
        val rowPlaceable = rowMeasurables.single().measure(loose)
        val gap = HintGap.roundToPx()
        // Unbounded (in a scrolling parent), the hint stays unbounded: subtracting from Infinity would give a huge
        // finite height that Constraints cannot hold.
        val hintHeight = if (loose.hasBoundedHeight) {
            (loose.maxHeight - rowPlaceable.height - gap).coerceAtLeast(0)
        } else {
            Constraints.Infinity
        }
        val hintPlaceable = hintMeasurables.single().measure(Constraints(maxWidth = rowPlaceable.width, maxHeight = hintHeight))
        layout(rowPlaceable.width, rowPlaceable.height + gap + hintPlaceable.height) {
            rowPlaceable.place(0, 0)
            hintPlaceable.place((rowPlaceable.width - hintPlaceable.width) / 2, rowPlaceable.height + gap)
        }
    }
}

/** The A/V control is square, like every control: the edit scrim's hole has no rounded corner. */
val AV_SYNC_CORNER: Dp = 0.mpx

/**
 * The A/V control, a menu button in the edit-mode style of the settings' steppers: "A/V", the step marks and the
 * offset in mono, 48 px high and square. Focused, it takes the chalk fill like the other buttons; OK enters edit
 * mode, where the marks show (a 1 px outline around - and +) and left / right step the offset. Out of edit mode the
 * marks keep their room, drawn clear, so entering edit mode never moves the row. A mark at its end of the range
 * dims.
 */
@Composable
private fun AvSyncControl(state: QuickMenuUiState, modifier: Modifier, edit: EditState, onStep: (up: Boolean) -> Unit) {
    val focus = rememberFocusState()
    val focused = focus.focused.value
    val value = stringResource(R.string.controls_av_value, ControlsFormat.syncValue(state.avOffsetMs))
    Row(
        modifier
            .then(edit.modifier(onLeft = { onStep(false) }, onRight = { onStep(true) }))
            .tvClickable(focus, onClick = edit::toggle)
            .semantics { contentDescription = value }
            .height(48.mpx)
            .focusFill(focused)
            .padding(start = 18.mpx, end = 8.mpx),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(10.mpx),
    ) {
        FocusInks(focused) {
            val inks = LocalInks.current
            AircastText(
                stringResource(R.string.controls_av),
                style = AircastType.Detail,
                color = if (focused) inks.ink else inks.soft,
                maxLines = 1,
            )
            StepMark(ControlsFormat.MINUS, state.canDecreaseAvOffset, edit.editing, inks)
            AircastText(
                value,
                modifier = Modifier.width(AV_VALUE_WIDTH),
                style = AircastType.MonoSmall,
                color = inks.ink,
                textAlign = TextAlign.Center,
                maxLines = 1,
            )
            StepMark("+", state.canIncreaseAvOffset, edit.editing, inks)
        }
    }
}

/** Room for the widest offset ("-500 ms" with its minus sign: seven characters of 20 px mono, 12 px each). */
private val AV_VALUE_WIDTH: Dp = 84.mpx

/**
 * A 32 px square step mark with a 1 px outline, both in ink, shown only in edit mode; out of it, it keeps its
 * room, drawn clear. The remote steps with left / right, not by focusing it.
 */
@Composable
private fun StepMark(symbol: String, enabled: Boolean, editing: Boolean, inks: Inks) {
    val color = when {
        !editing -> Color.Transparent
        !enabled -> inks.muted.copy(alpha = 0.5f)
        else -> inks.ink
    }
    Box(Modifier.size(32.mpx).border(1.mpx, color), contentAlignment = Alignment.Center) {
        AircastText(symbol, style = AircastType.Name, color = color, maxLines = 1)
    }
}

/** The hint line ("Sound later", then how the menu works and closes), in muted detail text, centred. */
@Composable
private fun HintLine(offsetMs: Int) {
    val lean = when (ControlsFormat.lean(offsetMs)) {
        SyncLean.SoundLater -> R.string.controls_sound_later
        SyncLean.PictureLater -> R.string.controls_picture_later
        SyncLean.InSync -> R.string.controls_in_sync
    }
    AircastText(
        stringResource(R.string.controls_hint, stringResource(lean)),
        modifier = Modifier.testTag(QuickMenuTags.HINT),
        style = AircastType.Detail,
        color = LocalInks.current.muted,
        textAlign = TextAlign.Center,
        maxLines = 2,
    )
}
