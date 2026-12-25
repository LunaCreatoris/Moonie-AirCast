package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.calculateEndPadding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.RoundRect
import androidx.compose.ui.geometry.toRect
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathFillType
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEvent
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.layout.Layout
import androidx.compose.ui.layout.LayoutCoordinates
import androidx.compose.ui.layout.Placeable
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.LayoutDirection
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import kotlin.math.roundToInt

/*
 * The edit step of the left / right selectors (cycle rows, the A/V stepper, the quick menu's A/V pill).
 * Focused, a selector lets left and right move the focus like any control. OK enters edit mode: left and
 * right then change the value, and the rest of the screen dims under a scrim, with the edited control left
 * bright in a hole and a "Press Back to quit" hint at the bottom right (above the control if it would cover it). OK or Back leaves edit mode (that
 * Back never also goes back a screen), and so does losing the focus.
 */

/** Test tags of the edit overlay's parts. */
object EditTags {
    const val SCRIM: String = "edit-scrim"
    const val HINT: String = "edit-hint"
}

/** The keys that leave edit mode besides OK: the remote's Back and a keyboard's Escape. */
private val EDIT_BACK_KEYS = setOf(Key.Back, Key.Escape)

/** Which control is being edited, if any: the [EditOverlayHost] that owns it draws the scrim around it. */
@Stable
class EditOverlayState {
    private var owner: Any? = null

    // The same coordinates object stays live as the control moves, so a write only happens when it changes.
    internal var target: LayoutCoordinates? by mutableStateOf(null)
        private set

    internal var corner: Dp by mutableStateOf(0.mpx)
        private set

    /** Whether a control is being edited, so the scrim and the hint show. */
    val active: Boolean get() = target != null

    internal fun show(owner: Any, coordinates: LayoutCoordinates, corner: Dp) {
        this.owner = owner
        this.corner = corner
        target = coordinates
    }

    internal fun hide(owner: Any) {
        if (this.owner !== owner) return
        this.owner = null
        target = null
    }
}

/** The overlay the selectors below it report their edit mode to; null outside an [EditOverlayHost]. */
val LocalEditOverlay = staticCompositionLocalOf<EditOverlayState?> { null }

@Composable
fun rememberEditOverlayState(): EditOverlayState = remember { EditOverlayState() }

/**
 * Draws [content], and over it, while one of its selectors is in edit mode, the dark scrim with a hole the
 * edited control's shape, and the hint at the bottom right, [hintPadding] from the corner, or next to the control
 * when the corner would put the hint over it (see [EditHint]).
 */
@Composable
fun EditOverlayHost(
    modifier: Modifier = Modifier,
    state: EditOverlayState = rememberEditOverlayState(),
    hintPadding: PaddingValues = PaddingValues(end = 64.mpx, bottom = 40.mpx),
    content: @Composable BoxScope.() -> Unit,
) {
    var host by remember { mutableStateOf<LayoutCoordinates?>(null) }
    Box(modifier.onGloballyPositioned { host = it }) {
        CompositionLocalProvider(LocalEditOverlay provides state) { content() }
        if (state.active) {
            Canvas(Modifier.matchParentSize().testTag(EditTags.SCRIM)) {
                val hostCoordinates = host ?: return@Canvas
                val target = state.target ?: return@Canvas
                // A control that just left the screen draws no scrim until its edit mode is cleared.
                if (!hostCoordinates.isAttached || !target.isAttached) return@Canvas
                val hole = hostCoordinates.localBoundingBoxOf(target, clipBounds = false)
                val radius = minOf(state.corner.toPx(), hole.height / 2, hole.width / 2)
                val scrim = Path().apply {
                    fillType = PathFillType.EvenOdd
                    addRect(size.toRect())
                    addRoundRect(RoundRect(hole, CornerRadius(radius)))
                }
                drawPath(scrim, AircastColors.Veil)
            }
            EditHint(state, hintPadding)
        }
    }
}

/** The room the hint keeps from the control it moves away from. */
private val HintGap = 16.mpx

/**
 * The edit hint, at the bottom end corner [padding] from the edges, unless it would cover the edited control
 * there (a long translation next to the quick menu's A/V pill): it then sits just above the control, its end
 * aligned with the control's end, or just below it when there is no room above. It is at most as wide as the
 * screen minus the padding on both sides, wrapping to two lines and ellipsized as a last resort.
 */
@Composable
private fun BoxScope.EditHint(state: EditOverlayState, padding: PaddingValues) {
    Layout(
        content = {
            AircastText(
                stringResource(R.string.aircast_edit_hint),
                modifier = Modifier.testTag(EditTags.HINT),
                style = AircastType.Detail,
                color = AircastColors.InkSoft,
                maxLines = 2,
            )
        },
        modifier = Modifier.matchParentSize(),
    ) { measurables, constraints ->
        val ltr = layoutDirection == LayoutDirection.Ltr
        val end = padding.calculateEndPadding(layoutDirection).roundToPx()
        val bottom = padding.calculateBottomPadding().roundToPx()
        val width = constraints.maxWidth
        val height = constraints.maxHeight
        val hint = measurables.single().measure(Constraints(maxWidth = (width - 2 * end).coerceAtLeast(0)))
        layout(width, height) {
            val corner = IntOffset(if (ltr) width - end - hint.width else end, height - bottom - hint.height)
            val hole = holeIn(coordinates, state.target)
            val gap = HintGap.toPx()
            val position = if (hole == null || !hintRect(corner, hint).overlaps(hole.inflate(gap))) {
                corner
            } else {
                val x = (if (ltr) hole.right.roundToInt() - hint.width else hole.left.roundToInt())
                    .coerceIn(end, (width - end - hint.width).coerceAtLeast(end))
                val above = (hole.top - gap).roundToInt() - hint.height
                val y = if (above >= 0) above else ((hole.bottom + gap).roundToInt()).coerceAtMost(height - hint.height)
                IntOffset(x, y)
            }
            hint.place(position)
        }
    }
}

/** The edited control's bounds in [host], or null while either is not laid out. */
private fun holeIn(host: LayoutCoordinates?, target: LayoutCoordinates?): Rect? {
    if (host == null || target == null || !host.isAttached || !target.isAttached) return null
    return host.localBoundingBoxOf(target, clipBounds = false)
}

private fun hintRect(position: IntOffset, hint: Placeable): Rect =
    Rect(position.x.toFloat(), position.y.toFloat(), (position.x + hint.width).toFloat(), (position.y + hint.height).toFloat())

/**
 * The edit mode of one selector. Add [modifier] before the control's clickable and call [toggle] from its
 * click (OK): [modifier] steps with left / right while editing, leaves edit mode on Back, and ends it when the
 * control loses the focus.
 */
@Stable
class EditState internal constructor(initiallyEditing: Boolean, private val overlay: EditOverlayState?, private val corner: Dp) {
    /** Whether left / right change the value right now. */
    var editing: Boolean by mutableStateOf(initiallyEditing)
        private set

    private var focused = false
    internal var coordinates: LayoutCoordinates? = null
        private set

    /** OK: enters edit mode, or leaves it. */
    fun toggle() {
        editing = !editing
    }

    /** Leaves edit mode (Back, focus lost, the control's screen closing). */
    fun stop() {
        editing = false
    }

    /** The key handling, focus watch and position report of the selector; [onLeft] and [onRight] step the value. */
    fun modifier(onLeft: () -> Unit, onRight: () -> Unit): Modifier = Modifier
        .onGloballyPositioned { layout ->
            coordinates = layout
            if (editing) overlay?.show(this, layout, corner)
        }
        .onPreviewKeyEvent { event -> handleKey(event, onLeft, onRight) }
        .onFocusChanged { state ->
            if (focused && !state.isFocused) stop()
            focused = state.isFocused
        }

    private fun handleKey(event: KeyEvent, onLeft: () -> Unit, onRight: () -> Unit): Boolean {
        if (!editing) return false
        val down = event.type == KeyEventType.KeyDown
        return when (event.key) {
            Key.DirectionLeft -> {
                if (down) onLeft()
                true
            }
            Key.DirectionRight -> {
                if (down) onRight()
                true
            }
            // Leave on the release, and swallow both halves, so the same press never also goes back a screen.
            in EDIT_BACK_KEYS -> {
                if (event.type == KeyEventType.KeyUp) stop()
                true
            }
            else -> false
        }
    }

    internal fun syncOverlay() {
        val layout = coordinates
        if (editing && layout != null) overlay?.show(this, layout, corner) else overlay?.hide(this)
    }

    internal fun detach() {
        overlay?.hide(this)
    }
}

/**
 * Remembers the edit mode of a selector whose shape has [corner] rounded corners (the scrim's hole follows
 * them). [initiallyEditing] starts it in edit mode (goldens). A Back sent through the system dispatcher rather
 * than as a key also leaves edit mode first.
 */
@Composable
fun rememberEditState(
    corner: Dp,
    initiallyEditing: Boolean = false,
    overlay: EditOverlayState? = LocalEditOverlay.current,
): EditState {
    val state = remember(overlay) { EditState(initiallyEditing, overlay, corner) }
    DisposableEffect(state, state.editing) {
        state.syncOverlay()
        onDispose { state.detach() }
    }
    BackHandler(enabled = state.editing) { state.stop() }
    return state
}
